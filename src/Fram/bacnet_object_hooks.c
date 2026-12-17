#include <string.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>
#include "bacnet/bacdef.h"
#include "bacnet/basic/object/device.h"
#include "fram_object_store.h"

LOG_MODULE_REGISTER(bacnet_hooks, CONFIG_FRAM_LOG_LEVEL);

/** @brief Wrap the Device_Create_Object function to handle FRAM integration
 *  @param data The create object data
 *  @return true if the object was created successfully, false otherwise
 */
bool __real_Device_Create_Object(BACNET_CREATE_OBJECT_DATA *data);
bool __real_Device_Delete_Object(BACNET_DELETE_OBJECT_DATA *data);

/* Types geres par le module FRAM (quota + sauvegarde) */
/**
 * @brief Determine if the given BACnet object type is tracked by the FRAM module
 * @param type The BACnet object type to check
 * @return true if the type is tracked, false otherwise 
 */
static bool bacnet_fram_tracks_type(BACNET_OBJECT_TYPE type)
{
    switch (type) {
    case OBJECT_BINARY_OUTPUT:
    case OBJECT_BINARY_INPUT:
    case OBJECT_ANALOG_OUTPUT:
    case OBJECT_SCHEDULE:
        return true;
    default:
        return false;
    }
}

/** @brief Sanitize initial values for object creation
 *  @param data The create object data  
 */
static void bacnet_sanitize_initial_values(BACNET_CREATE_OBJECT_DATA *data)
{
    uint8_t *p = data->application_data;
    int len = data->application_data_len;

    /* [0] property-identifier sur 1 octet : 09 <id> */
    if (len >= 5 && p[0] == 0x09U &&
        (p[1] == 77U /* OBJECT_NAME */ || p[1] == 28U /* DESCRIPTION */) &&
        p[2] == 0x19U && p[3] == 0x00U) {
        memmove(&p[2], &p[4], (size_t)(len - 4));
        data->application_data_len = len - 2;
    }
}

/** @brief Wrap the Device_Create_Object function to handle FRAM integration
 *  @param data The create object data
 *  @return true if the object was created successfully, false otherwise
 */
bool __wrap_Device_Create_Object(BACNET_CREATE_OBJECT_DATA *data)
{
    /* Type non suivi par la FRAM : on laisse la pile faire */
    if (!bacnet_fram_tracks_type(data->object_type)) {
        bacnet_sanitize_initial_values(data);
        return __real_Device_Create_Object(data);
    }

    /* Quota verifie AVANT de creer dans la pile */
    if (!bacnet_server_can_create_object(data->object_type)) {
        data->error_class = ERROR_CLASS_RESOURCES;
        data->error_code  = ERROR_CODE_NO_SPACE_FOR_OBJECT;
        return false;
    }

    /* Diagnostic : ce que le client envoie */
    LOG_INF("CreateObject recu: type=%d inst=%u initial_len=%d",
            (int)data->object_type, (unsigned int)data->object_instance,
            (int)data->application_data_len);
    if (data->application_data_len > 0) {
        LOG_HEXDUMP_INF(data->application_data,
                        MIN((size_t)data->application_data_len, 64U),
                        "valeurs initiales");
    }

    bacnet_sanitize_initial_values(data);

    /* 1. Creation par la pile */
    bool ok = __real_Device_Create_Object(data);

    /* 2. Diagnostic : erreur renvoyee par la pile */
    if (!ok) {
        LOG_WRN("CreateObject refuse par la pile: class=%d code=%d first_failed=%u",
                (int)data->error_class, (int)data->error_code,
                (unsigned int)data->first_failed_element_number);
    }

    LOG_INF("CreateObject: type=%d inst=%u ok=%d",
            (int)data->object_type, (unsigned int)data->object_instance, (int)ok);

    /* 3. Notification : type, instance creee, succes -> FRAM */
    int ret = bacnet_server_on_object_created(data->object_type,
                                              data->object_instance, ok);
    if (ok && ret < 0) {
        LOG_ERR("FRAM KO (%d) : retrait de l'objet inst=%u",
                ret, (unsigned int)data->object_instance);

        BACNET_DELETE_OBJECT_DATA del = {
            .object_type = data->object_type,
            .object_instance = data->object_instance,
        };
        (void)__real_Device_Delete_Object(&del);

        data->error_class = ERROR_CLASS_RESOURCES;
        data->error_code  = ERROR_CODE_NO_SPACE_FOR_OBJECT;
        return false;
    }
    return ok;
}

/** @brief Wrap the Device_Delete_Object function to handle FRAM integration
 *  @param data The delete object data
 *  @return true if the object was deleted successfully, false otherwise
 */
bool __wrap_Device_Delete_Object(BACNET_DELETE_OBJECT_DATA *data)
{
    bool ok = __real_Device_Delete_Object(data);

    if (ok) {
        (void)bacnet_server_unregister_object(data->object_type, data->object_instance);
    }
    return ok;
}

/**
 * @brief Restore BACnet objects from FRAM storage
 * @note This function attempts to recreate BACnet objects that were previously saved in FRAM.
 *       It logs the number of successfully restored objects and any failures encountered during the process.
 */
void bacnet_server_restore_objects(void)
{
    static const struct {
        BACNET_OBJECT_TYPE type;
        uint8_t max;
        const char *name;
    } k_types[] = {
        { OBJECT_BINARY_OUTPUT, BACNET_FRAM_MAX_BO,       "BO"  },
        { OBJECT_BINARY_INPUT,  BACNET_FRAM_MAX_BI,       "BI"  },
        { OBJECT_ANALOG_OUTPUT, BACNET_FRAM_MAX_AO,       "AO"  },
        { OBJECT_SCHEDULE,      BACNET_FRAM_MAX_CALENDAR, "SCH" },
    };
    unsigned int restored = 0U, failed = 0U;

    for (size_t t = 0U; t < ARRAY_SIZE(k_types); t++) {
        for (uint8_t slot = 0U; slot < k_types[t].max; slot++) {
            uint32_t inst = 0U;

            if (bacnet_server_get_saved_object(k_types[t].type, slot, &inst) != 0) {
                continue;
            }
            if (inst >= BACNET_MAX_INSTANCE) {
                LOG_WRN("%s slot=%u : instance %u invalide, ignoree",
                        k_types[t].name, slot, (unsigned int)inst);
                failed++;
                continue;
            }

            BACNET_CREATE_OBJECT_DATA data = { 0 };
            data.object_type = k_types[t].type;
            data.object_instance = inst;

            if (__real_Device_Create_Object(&data)) {
                (void)bacnet_server_mark_restored(k_types[t].type, slot, inst);
                LOG_INF("Restaure : %s inst=%u slot=%u",
                        k_types[t].name, (unsigned int)inst, slot);
                restored++;
            } else {
                LOG_WRN("Echec restauration %s inst=%u slot=%u (class=%d code=%d)",
                        k_types[t].name, (unsigned int)inst, slot,
                        (int)data.error_class, (int)data.error_code);
                failed++;
            }
        }
    }

    LOG_INF("Restauration objets FRAM : %u OK, %u echec(s)", restored, failed);
}
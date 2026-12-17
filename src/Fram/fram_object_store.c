#include <errno.h>
#include <string.h>

#include <zephyr/logging/log.h>

#include "fram_object_store.h"
#include "fram_driver.h"
#include "main.h"

LOG_MODULE_REGISTER(fram_object_store, CONFIG_FRAM_LOG_LEVEL);

static BACNET_OBJECT_TYPE s_ctx_object_type = OBJECT_NONE;
static create_object_function s_ctx_create_fn = NULL;
static delete_object_function s_ctx_delete_fn = NULL;

/* Suivi en RAM des slots occupes tant que fram_state_t n'a pas de champs created/instance */
static bool s_bo_used[BACNET_FRAM_MAX_BO] EXT_RAM_BSS;
static uint32_t s_bo_inst[BACNET_FRAM_MAX_BO] EXT_RAM_BSS;

static bool s_bi_used[BACNET_FRAM_MAX_BI] EXT_RAM_BSS;
static uint32_t s_bi_inst[BACNET_FRAM_MAX_BI] EXT_RAM_BSS;

static bool s_ao_used[BACNET_FRAM_MAX_AO] EXT_RAM_BSS;
static uint32_t s_ao_inst[BACNET_FRAM_MAX_AO] EXT_RAM_BSS;

static bool s_cal_used[BACNET_FRAM_MAX_CALENDAR] EXT_RAM_BSS;
static uint32_t s_cal_inst[BACNET_FRAM_MAX_CALENDAR] EXT_RAM_BSS;

/**
 * Compte le nombre d'objets utilises
 * @param used Tableau d'utilisation
 * @param max_len Longueur maximale du tableau
 * @return Nombre d'objets utilises
 */
static uint8_t bacnet_count_used(const bool *used, uint8_t max_len)
{
    uint8_t count = 0U;

    for (uint8_t i = 0U; i < max_len; i++) {
        if (used[i]) {
            count++;
        }
    }
    return count;
}

/**
 * Trouve un slot libre et compte les objets existants
 * @param type Type d'objet
 * @param out_slot Slot libre trouve
 * @param out_count Nombre d'objets existants
 * @param out_max Capacite maximale
 * @return 0 en cas de succes, -ENOSPC si plus de place, -ENOTSUP si type non supporte  
 */
static int bacnet_find_free_slot_and_count(BACNET_OBJECT_TYPE type,
                                           uint8_t *out_slot,
                                           uint8_t *out_count,
                                           uint8_t *out_max)
{
    const bool *used = NULL;
    uint8_t max_len = 0U;

    switch (type) {
    case OBJECT_BINARY_OUTPUT:
        used = s_bo_used;
        max_len = BACNET_FRAM_MAX_BO;
        break;
    case OBJECT_BINARY_INPUT:
        used = s_bi_used;
        max_len = BACNET_FRAM_MAX_BI;
        break;
    case OBJECT_ANALOG_OUTPUT:
        used = s_ao_used;
        max_len = BACNET_FRAM_MAX_AO;
        break;
    case OBJECT_SCHEDULE:
        used = s_cal_used;
        max_len = BACNET_FRAM_MAX_CALENDAR;
        break;
    default:
        *out_max = 0U;
        *out_count = 0U;
        return -ENOTSUP;
    }

    *out_max = max_len;
    *out_count = bacnet_count_used(used, max_len);

    for (uint8_t i = 0U; i < max_len; i++) {
        if (!used[i]) {
            *out_slot = i;
            return 0;
        }
    }

    return -ENOSPC;
}

/**
 * Initialise le serveur BACnet
 * @return 0 en cas de succes, -ENODEV si l'etat FRAM est indisponible
 */
int bacnet_server_init(void)
{
    const fram_state_t *st = fram_app_get_state();
    if (st == NULL) {
        LOG_ERR("Etat FRAM indisponible : verifier fram_app_init()");
        return -ENODEV;
    }

    LOG_INF("bacnet_server pret (%u octets FRAM) | objets sauvegardes : BO=%u BI=%u AO=%u SCH=%u",
            (unsigned int)sizeof(*st),
            bacnet_count_used(st->bo_used, BACNET_FRAM_MAX_BO),
            bacnet_count_used(st->bi_used, BACNET_FRAM_MAX_BI),
            bacnet_count_used(st->ao_used, BACNET_FRAM_MAX_AO),
            bacnet_count_used(st->cal_used, BACNET_FRAM_MAX_CALENDAR));

    return 0;
}

/**
 * Verifie si un objet BACnet existe
 * @param object_type Type d'objet
 * @param instance Instance de l'objet
 * @return true si l'objet existe, false sinon
 */
bool bacnet_server_object_exists(BACNET_OBJECT_TYPE object_type, uint32_t instance)
{
    if (instance >= BACNET_MAX_INSTANCE) {
        return false;
    }

    switch (object_type) {
    case OBJECT_BINARY_OUTPUT:
        for (uint8_t i = 0U; i < BACNET_FRAM_MAX_BO; i++) {
            if (s_bo_used[i] && s_bo_inst[i] == instance) {
                return true;
            }
        }
        break;
    case OBJECT_BINARY_INPUT:
        for (uint8_t i = 0U; i < BACNET_FRAM_MAX_BI; i++) {
            if (s_bi_used[i] && s_bi_inst[i] == instance) {
                return true;
            }
        }
        break;
    case OBJECT_ANALOG_OUTPUT:
        for (uint8_t i = 0U; i < BACNET_FRAM_MAX_AO; i++) {
            if (s_ao_used[i] && s_ao_inst[i] == instance) {
                return true;
            }
        }
        break;
    case OBJECT_SCHEDULE:
        for (uint8_t i = 0U; i < BACNET_FRAM_MAX_CALENDAR; i++) {
            if (s_cal_used[i] && s_cal_inst[i] == instance) {
                return true;
            }
        }
        break;
    default:
        break;
    }

    return false;
}

/**
 * Verifie si un objet BACnet peut etre cree
 * @param object_type Type d'objet
 * @return true si l'objet peut etre cree, false sinon
 */
bool bacnet_server_can_create_object(BACNET_OBJECT_TYPE object_type)
{
    uint8_t slot = 0U, count = 0U, max_cap = 0U;

    if (fram_app_get_state() == NULL) {
        return false;
    }

    return (bacnet_find_free_slot_and_count(object_type, &slot, &count, &max_cap) == 0);
}

/**
 * Recupere l'utilisation de la FRAM
 * @param out_usage Pointeur vers la structure de retour
 */
void bacnet_server_get_fram_usage(bacnet_fram_usage_t *out_usage)
{
    if (out_usage == NULL || fram_app_get_state() == NULL) {
        return;
    }

    out_usage->bo_count = bacnet_count_used(s_bo_used, BACNET_FRAM_MAX_BO);
    out_usage->bi_count = bacnet_count_used(s_bi_used, BACNET_FRAM_MAX_BI);
    out_usage->ao_count = bacnet_count_used(s_ao_used, BACNET_FRAM_MAX_AO);
    out_usage->calendar_count = bacnet_count_used(s_cal_used, BACNET_FRAM_MAX_CALENDAR);
}

/**
 * Lie le contexte de creation d'objet au serveur BACnet
 * @param object_type Type d'objet
 * @param stack_create_fn Fonction de creation d'objet
 * @param stack_delete_fn Fonction de suppression d'objet
 */
void bacnet_server_bind_create_context(BACNET_OBJECT_TYPE object_type,
                                       create_object_function stack_create_fn,
                                       delete_object_function stack_delete_fn)
{
    s_ctx_object_type = object_type;
    s_ctx_create_fn = stack_create_fn;
    s_ctx_delete_fn = stack_delete_fn;
}

/**
 * Cree un objet BACnet et le sauvegarde dans la FRAM
 * @param object_instance Instance de l'objet a creer
 * @return L'instance de l'objet cree, ou BACNET_MAX_INSTANCE en cas d'erreur   
 */
uint32_t bacnet_server_create_object_cb(uint32_t object_instance)
{
    return bacnet_server_create_object_and_save(s_ctx_object_type,
                                                object_instance,
                                                s_ctx_create_fn,
                                                s_ctx_delete_fn);
}

/**
 * Cree un objet BACnet et le sauvegarde dans la FRAM
 * @param object_type Type d'objet
 * @param requested_instance Instance de l'objet a creer (ou BACNET_MAX_INSTANCE pour auto)
 * @param stack_create_fn Fonction de creation d'objet dans la stack BACnet
 * @param stack_delete_fn Fonction de suppression d'objet dans la stack BACnet
 * @return L'instance de l'objet cree, ou BACNET_MAX_INSTANCE en cas d'erreur   
 */

uint32_t bacnet_server_create_object_and_save(BACNET_OBJECT_TYPE object_type,
                                              uint32_t requested_instance,
                                              create_object_function stack_create_fn,
                                              delete_object_function stack_delete_fn)
{
    fram_state_t *st = fram_app_get_state();
    uint8_t slot = 0U, count = 0U, max_cap = 0U;

    if (st == NULL) {
        LOG_ERR("Creation refusee : etat FRAM non initialise");
        return BACNET_MAX_INSTANCE;
    }

    int slot_ret = bacnet_find_free_slot_and_count(object_type, &slot, &count, &max_cap);
    if (slot_ret == -ENOTSUP) {
        LOG_WRN("Type d'objet %d non gere en FRAM", (int)object_type);
        return BACNET_MAX_INSTANCE;
    }
    if (slot_ret == -ENOSPC) {
        LOG_WRN("Quota FRAM atteint pour type %d (%u/%u)",
                (int)object_type, count, max_cap);
        return BACNET_MAX_INSTANCE;
    }

    if (requested_instance < BACNET_MAX_INSTANCE &&
        bacnet_server_object_exists(object_type, requested_instance)) {
        LOG_WRN("Objet type=%d instance=%u deja present",
                (int)object_type, (unsigned int)requested_instance);
        return BACNET_MAX_INSTANCE;
    }

    uint32_t created_instance = requested_instance;
    if (stack_create_fn != NULL) {
        created_instance = stack_create_fn(requested_instance);
        if (created_instance == BACNET_MAX_INSTANCE) {
            LOG_ERR("Echec creation dans la stack BACnet (type=%d, inst=%u)",
                    (int)object_type, (unsigned int)requested_instance);
            return BACNET_MAX_INSTANCE;
        }
    } else if (requested_instance >= BACNET_MAX_INSTANCE) {
        uint32_t candidate = 0U;
        while (candidate < BACNET_MAX_INSTANCE &&
               bacnet_server_object_exists(object_type, candidate)) {
            candidate++;
        }
        if (candidate >= BACNET_MAX_INSTANCE) {
            return BACNET_MAX_INSTANCE;
        }
        created_instance = candidate;
    }

    switch (object_type) {
    case OBJECT_BINARY_OUTPUT:
        s_bo_used[slot] = true;
        s_bo_inst[slot] = created_instance;
        st->bo_present_value[slot] = false;
        break;
    case OBJECT_BINARY_INPUT:
        s_bi_used[slot] = true;
        s_bi_inst[slot] = created_instance;
        st->bi_present_value[slot] = false;
        break;
    case OBJECT_ANALOG_OUTPUT:
        s_ao_used[slot] = true;
        s_ao_inst[slot] = created_instance;
        st->ao_present_value[slot] = 0.0f;
        break;
    case OBJECT_SCHEDULE:
        s_cal_used[slot] = true;
        s_cal_inst[slot] = created_instance;
        memset(&st->calendars[slot], 0, sizeof(st->calendars[slot]));
        st->calendars[slot].slot_count = 0U;
        break;
    default:
        return BACNET_MAX_INSTANCE;
    }

    int save_ret = app_fram_save_state();
    if (save_ret < 0) {
        LOG_ERR("Echec ecriture FRAM synchrone (%d) -> annulation objet inst=%u",
                save_ret, (unsigned int)created_instance);

        switch (object_type) {
        case OBJECT_BINARY_OUTPUT:
            s_bo_used[slot] = false;
            s_bo_inst[slot] = 0U;
            break;
        case OBJECT_BINARY_INPUT:
            s_bi_used[slot] = false;
            s_bi_inst[slot] = 0U;
            break;
        case OBJECT_ANALOG_OUTPUT:
            s_ao_used[slot] = false;
            s_ao_inst[slot] = 0U;
            break;
        case OBJECT_SCHEDULE:
            s_cal_used[slot] = false;
            s_cal_inst[slot] = 0U;
            memset(&st->calendars[slot], 0, sizeof(st->calendars[slot]));
            break;
        default:
            break;
        }

        if (stack_delete_fn != NULL) {
            (void)stack_delete_fn(created_instance);
        }
        return BACNET_MAX_INSTANCE;
    }

    uint8_t new_count = (uint8_t)(count + 1U);
    LOG_INF("Creation synchrone FRAM OK : type=%d inst=%u slot=%u (%u/%u)",
            (int)object_type,
            (unsigned int)created_instance,
            slot,
            new_count,
            max_cap);

    return created_instance;
}

/**
 * Synchronise l'etat FRAM et le sauvegarde
 * @return 0 en cas de succes, -ENODEV si l'etat FRAM est indisponible
 */

int bacnet_server_sync_and_save_fram(void)
{
    if (fram_app_get_state() == NULL) {
        return -ENODEV;
    }

    return app_fram_save_state();
}

/**
 * Met a jour la valeur d'un Binary Output et sauvegarde dans la FRAM
 * @param slot Slot du Binary Output
 * @param value Nouvelle valeur a ecrire
 */

int bacnet_server_set_bo_value_and_save(uint8_t slot, bool value)
{
    fram_state_t *st = fram_app_get_state();
    if (st == NULL || slot >= BACNET_FRAM_MAX_BO) {
        return -EINVAL;
    }

    st->bo_present_value[slot] = value;
    return bacnet_server_sync_and_save_fram();
}

/**
 * Met a jour la valeur d'un Binary Input et sauvegarde dans la FRAM
 * @param slot Slot du Binary Input
 * @param value Nouvelle valeur a ecrire
 */
int bacnet_server_set_bi_value_and_save(uint8_t slot, bool value)
{
    fram_state_t *st = fram_app_get_state();
    if (st == NULL || slot >= BACNET_FRAM_MAX_BI) {
        return -EINVAL;
    }

    st->bi_present_value[slot] = value;
    return bacnet_server_sync_and_save_fram();
}

/**
 * Met a jour la valeur d'un Analog Output et sauvegarde dans la FRAM
 * @param slot Slot du Analog Output
 * @param value Nouvelle valeur a ecrire    
 */
int bacnet_server_set_ao_value_and_save(uint8_t slot, float value)
{
    fram_state_t *st = fram_app_get_state();
    if (st == NULL || slot >= BACNET_FRAM_MAX_AO) {
        return -EINVAL;
    }

    st->ao_present_value[slot] = value;
    return bacnet_server_sync_and_save_fram();
}

/**
 * Met a jour un calendrier(schedule) et sauvegarde dans la FRAM
 * @param slot Slot du calendrier
 * @param calendar Nouvelle structure de calendrier a ecrire
 */
//pour ecrire aussi dans la FRAM les objets BACnet crees (slot -> instance)
static void bacnet_slot_set(fram_state_t *st, BACNET_OBJECT_TYPE type,
                            uint8_t slot, bool used, uint32_t instance)
{
    uint32_t inst = used ? instance : 0U;

    switch (type) {
    case OBJECT_BINARY_OUTPUT:
        s_bo_used[slot] = used;  s_bo_inst[slot] = inst;
        st->bo_used[slot] = used; st->bo_instance[slot] = inst;
        st->bo_present_value[slot] = false;
        break;
    case OBJECT_BINARY_INPUT:
        s_bi_used[slot] = used;  s_bi_inst[slot] = inst;
        st->bi_used[slot] = used; st->bi_instance[slot] = inst;
        st->bi_present_value[slot] = false;
        break;
    case OBJECT_ANALOG_OUTPUT:
        s_ao_used[slot] = used;  s_ao_inst[slot] = inst;
        st->ao_used[slot] = used; st->ao_instance[slot] = inst;
        st->ao_present_value[slot] = 0.0f;
        break;
    case OBJECT_SCHEDULE:
        s_cal_used[slot] = used; s_cal_inst[slot] = inst;
        st->cal_used[slot] = used; st->cal_instance[slot] = inst;
        memset(&st->calendars[slot], 0, sizeof(st->calendars[slot]));
        break;
    default:
        break;
    }
}

/**
 * Trouve le slot correspondant a une instance d'objet BACnet
 * @param type Type d'objet
 * @param instance Instance de l'objet
 * @param out_slot Slot trouve
 * @return 0 si le slot est trouve, -ENOENT si non trouve, -ENOTSUP si type non supporte
 */

static int bacnet_find_slot_by_instance(BACNET_OBJECT_TYPE type,
                                        uint32_t instance, uint8_t *out_slot)
{
    const bool *used; const uint32_t *inst; uint8_t n;

    switch (type) {
    case OBJECT_BINARY_OUTPUT: used = s_bo_used;  inst = s_bo_inst;  n = BACNET_FRAM_MAX_BO; break;
    case OBJECT_BINARY_INPUT:  used = s_bi_used;  inst = s_bi_inst;  n = BACNET_FRAM_MAX_BI; break;
    case OBJECT_ANALOG_OUTPUT: used = s_ao_used;  inst = s_ao_inst;  n = BACNET_FRAM_MAX_AO; break;
    case OBJECT_SCHEDULE:      used = s_cal_used; inst = s_cal_inst; n = BACNET_FRAM_MAX_CALENDAR; break;
    default: return -ENOTSUP;
    }
    for (uint8_t i = 0U; i < n; i++) {
        if (used[i] && inst[i] == instance) {
            *out_slot = i;
            return 0;
        }
    }
    return -ENOENT;
}

/**
 * Enregistre un objet BACnet dans la FRAM
 * @param type Type d'objet
 * @param instance Instance de l'objet
 * @return 0 en cas de succes, -ENODEV si l'etat FRAM est indisponible, -ENOSPC si plus de place, -ENOTSUP si type non supporte
 */
int bacnet_server_register_object(BACNET_OBJECT_TYPE type, uint32_t instance)
{
    fram_state_t *st = fram_app_get_state();
    uint8_t slot = 0U, count = 0U, max_cap = 0U;

    if (st == NULL) {
        return -ENODEV;
    }
    if (bacnet_server_object_exists(type, instance)) {
        return 0;
    }

    int ret = bacnet_find_free_slot_and_count(type, &slot, &count, &max_cap);
    if (ret < 0) {
        return ret;
    }

    bacnet_slot_set(st, type, slot, true, instance);

    ret = app_fram_save_state();
    if (ret < 0) {
        LOG_ERR("Echec sauvegarde FRAM (%d) : annulation type=%d inst=%u",
                ret, (int)type, (unsigned int)instance);
        bacnet_slot_set(st, type, slot, false, 0U);
        return ret;
    }

    LOG_INF("Objet enregistre : type=%d inst=%u slot=%u (%u/%u)",
            (int)type, (unsigned int)instance, slot, count + 1U, max_cap);
    return 0;
}

/**
 * Supprime un objet BACnet de la FRAM
 * @param type Type d'objet
 * @param instance Instance de l'objet
 * @return 0 en cas de succes, -ENODEV si l'etat FRAM est indisponible, -ENOENT si l'objet n'existe pas, -ENOTSUP si type non supporte
 */
int bacnet_server_unregister_object(BACNET_OBJECT_TYPE type, uint32_t instance)
{
    fram_state_t *st = fram_app_get_state();
    uint8_t slot;

    if (st == NULL) {
        return -ENODEV;
    }
    int ret = bacnet_find_slot_by_instance(type, instance, &slot);
    if (ret < 0) {
        return ret;
    }
    bacnet_slot_set(st, type, slot, false, 0U);
    return app_fram_save_state();
}

/**
 * Callback invoked when an object is created in the BACnet stack
 * @param type Type of the created object
 * @param instance Instance of the created object
 * @param success Indicates whether the creation was successful
 * @return 0 if the object was registered successfully, negative error code otherwise
 */
int bacnet_server_on_object_created(BACNET_OBJECT_TYPE type, uint32_t instance, bool success)
{
    if (!success) {
        return 0;
    }
    return bacnet_server_register_object(type, instance);
}

/* Lit un objet sauvegarde en FRAM : 0 si le slot est occupe, -ENOENT sinon */
/**
 * @brief Lit un objet sauvegarde en FRAM
 * @param type Type d'objet
 * @param slot Slot de l'objet
 * @param instance Pointeur vers l'instance de l'objet
 * @return 0 si l'objet est trouve, -ENOENT si non trouve, -ENOTSUP si type non supporte
 */
int bacnet_server_get_saved_object(BACNET_OBJECT_TYPE type, uint8_t slot, uint32_t *instance)
{
    fram_state_t *st = fram_app_get_state();

    if (st == NULL || instance == NULL) {
        return -EINVAL;
    }

    switch (type) {
    case OBJECT_BINARY_OUTPUT:
        if (slot >= BACNET_FRAM_MAX_BO) { return -EINVAL; }
        if (!st->bo_used[slot]) { return -ENOENT; }
        *instance = st->bo_instance[slot];
        return 0;
    case OBJECT_BINARY_INPUT:
        if (slot >= BACNET_FRAM_MAX_BI) { return -EINVAL; }
        if (!st->bi_used[slot]) { return -ENOENT; }
        *instance = st->bi_instance[slot];
        return 0;
    case OBJECT_ANALOG_OUTPUT:
        if (slot >= BACNET_FRAM_MAX_AO) { return -EINVAL; }
        if (!st->ao_used[slot]) { return -ENOENT; }
        *instance = st->ao_instance[slot];
        return 0;
    case OBJECT_SCHEDULE:
        if (slot >= BACNET_FRAM_MAX_CALENDAR) { return -EINVAL; }
        if (!st->cal_used[slot]) { return -ENOENT; }
        *instance = st->cal_instance[slot];
        return 0;
    default:
        return -ENOTSUP;
    }
}

/* Marque un slot comme occupe en RAM (restauration), sans ecrire en FRAM */
/**
 * @brief Marque un slot comme occupe en RAM (restauration), sans ecrire en FRAM
 * @param type Type d'objet
 * @param slot Slot de l'objet
 * @param instance Instance de l'objet
 * @return 0 si le slot est marque avec succes, -EINVAL si le slot est invalide, -ENOTSUP si type non supporte
 */
int bacnet_server_mark_restored(BACNET_OBJECT_TYPE type, uint8_t slot, uint32_t instance)
{
    switch (type) {
    case OBJECT_BINARY_OUTPUT:
        if (slot >= BACNET_FRAM_MAX_BO) { return -EINVAL; }
        s_bo_used[slot] = true;  s_bo_inst[slot] = instance;
        return 0;
    case OBJECT_BINARY_INPUT:
        if (slot >= BACNET_FRAM_MAX_BI) { return -EINVAL; }
        s_bi_used[slot] = true;  s_bi_inst[slot] = instance;
        return 0;
    case OBJECT_ANALOG_OUTPUT:
        if (slot >= BACNET_FRAM_MAX_AO) { return -EINVAL; }
        s_ao_used[slot] = true;  s_ao_inst[slot] = instance;
        return 0;
    case OBJECT_SCHEDULE:
        if (slot >= BACNET_FRAM_MAX_CALENDAR) { return -EINVAL; }
        s_cal_used[slot] = true; s_cal_inst[slot] = instance;
        return 0;
    default:
        return -ENOTSUP;
    }
}
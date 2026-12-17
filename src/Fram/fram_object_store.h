#ifndef FRAM_OBJECT_STORE_H_
#define FRAM_OBJECT_STORE_H_

#include <stdbool.h>
#include <stdint.h>

#include "bacnet/bacdef.h"
#include "bacnet/create_object.h"
#include "bacnet/delete_object.h"
#include "fram_driver.h"

/* ============================================================
 * QUOTAS MAX D'OBJETS LIES A L'ESPACE FRAM (20 PAR TYPE)
 * ============================================================ */

#define BACNET_FRAM_MAX_BO        FRAM_MAX_BO
#define BACNET_FRAM_MAX_BI        FRAM_MAX_BI
#define BACNET_FRAM_MAX_AO        FRAM_MAX_AO
#define BACNET_FRAM_MAX_CALENDAR  FRAM_CALENDAR_COUNT

/* ============================================================
 * TYPES ET STRUCTURES
 * ============================================================ */
typedef struct {
    uint8_t bo_count;
    uint8_t bi_count;
    uint8_t ao_count;
    uint8_t calendar_count;
} bacnet_fram_usage_t;

/* ============================================================
 * API SERVEUR BACNET + CREATION SYNCHRONE DANS LA FRAM
 * ============================================================ */
/**
 * @brief Initialise le serveur BACnet et la FRAM
 * @return 0 si l'initialisation a reussi, -ENODEV si la FRAM est indisponible, -ENOMEM si la memoire est insuffisante
 */
int bacnet_server_init(void);

/**
 * @brief Determine si un objet BACnet existe dans la FRAM
 * @param object_type Type d'objet
 * @param instance Instance de l'objet
 * @return true si l'objet existe, false sinon
 */
bool bacnet_server_can_create_object(BACNET_OBJECT_TYPE object_type);
bool bacnet_server_object_exists(BACNET_OBJECT_TYPE object_type, uint32_t instance);
void bacnet_server_get_fram_usage(bacnet_fram_usage_t *out_usage);

/**
 * @brief Cree un objet BACnet ET l'ecrit de maniere synchrone en FRAM.
 *        Si la FRAM est pleine ou si l'ecriture echoue, annule la creation
 *        et retourne BACNET_MAX_INSTANCE.
 */
uint32_t bacnet_server_create_object_and_save(BACNET_OBJECT_TYPE object_type,
                                              uint32_t requested_instance,
                                              create_object_function stack_create_fn,
                                              delete_object_function stack_delete_fn);

/**
 * @brief Adaptateur compatible directement avec create_object_process().
 */
void bacnet_server_bind_create_context(BACNET_OBJECT_TYPE object_type,
                                       create_object_function stack_create_fn,
                                       delete_object_function stack_delete_fn);
uint32_t bacnet_server_create_object_cb(uint32_t object_instance);

/**
 * @brief Synchronise et sauvegarde immediatement l'etat FRAM apres modification.
 */
int bacnet_server_sync_and_save_fram(void);

int bacnet_server_set_bo_value_and_save(uint8_t slot, bool value);

int bacnet_server_set_bi_value_and_save(uint8_t slot, bool value);

int bacnet_server_set_ao_value_and_save(uint8_t slot, float value);

//#----
int bacnet_server_register_object(BACNET_OBJECT_TYPE object_type, uint32_t instance);
int bacnet_server_unregister_object(BACNET_OBJECT_TYPE object_type, uint32_t instance);
int bacnet_server_on_object_created(BACNET_OBJECT_TYPE object_type,
                                    uint32_t instance, bool success);
//#------

void bacnet_server_restore_objects(void);
int bacnet_server_get_saved_object(BACNET_OBJECT_TYPE object_type, uint8_t slot, uint32_t *instance);
int bacnet_server_mark_restored(BACNET_OBJECT_TYPE object_type, uint8_t slot, uint32_t instance);

#endif /* BACNET_SERVER_H_ */
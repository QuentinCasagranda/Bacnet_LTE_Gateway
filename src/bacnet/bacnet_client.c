#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <zephyr/kernel.h>
/* BACnet Stack defines*/
#include "bacnet/bacdef.h"
/* BACnet Stack API */
#include "bacnet/apdu.h"
#include "bacnet/bacdcode.h"
#include "bacnet/bacerror.h"
#include "bacnet/bacstr.h"
#include "bacnet/bactext.h"
#include "bacnet/dcc.h"
#include "bacnet/iam.h"
#include "bacnet/npdu.h"
#include "bacnet/version.h"
#include "bacnet/whois.h"
/* basic services */
#include "bacnet/basic/binding/address.h"
#include "bacnet/basic/sys/filename.h"
#include "bacnet/basic/sys/mstimer.h"
#include "bacnet/basic/services.h"
#include "bacnet/basic/tsm/tsm.h"
#include "bacnet/datalink/datalink.h"
#include "bacnet/datalink/dlenv.h"

#include "bacnet/bacnet_discovery.h"
#include "bacnet/bacnet_client.h"

#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(bacnet_client, CONFIG_BACNETSTACK_LOG_LEVEL);

// ========== WORK AND QUEUES ==========
K_MSGQ_DEFINE(write_q, sizeof(struct write_pv_req), 8, 4);

static void write_work_fn(struct k_work *work);
static K_WORK_DEFINE(write_work, write_work_fn);

// ================================= BACNET HANDLERS =================================


// ================================= CLIENT FUNCTIONS =================================

/**
 * @brief Send a WriteProperty request on the Present_Value of a remote object.
 *
 * Must be called from the bacnet_wq thread (the BACnet stack is not
 * thread-safe): use request_write_present_value() from other threads.
 *
 * @param device Device to write to (a copy is fine: only bac_addr and max_apdu are used).
 * @param obj_id Object to write.
 * @param value Pointer to the value: float (REAL), uint32_t (ENUMERATED),
 *              BACNET_UNSIGNED_INTEGER (UNSIGNED_INT), bool (BOOLEAN) or char* (CHARACTER_STRING).
 * @param value_tag BACNET_APPLICATION_TAG_* of the value.
 * @param priority Write priority, 1..16.
 * @param array_index Array index, or BACNET_ARRAY_ALL.
 *
 * @retval >0 Invoke ID of the request.
 * @retval -EINVAL Unsupported value tag.
 * @retval -ENOMEM The request could not be sent (no invoke ID available).
 */
int write_device_object_present_value(BAC_DEV *device, BACNET_OBJECT_ID obj_id, void *value,
                                      uint8_t value_tag, uint8_t priority, uint32_t array_index)
{
    BACNET_APPLICATION_DATA_VALUE data_value = {
        .tag = value_tag,
    };

    switch (value_tag) {
    case BACNET_APPLICATION_TAG_REAL:
        data_value.type.Real = *((float *)value);
        break;

    case BACNET_APPLICATION_TAG_ENUMERATED:
        data_value.type.Enumerated = *((uint32_t *)value);
        break;

    case BACNET_APPLICATION_TAG_UNSIGNED_INT:
        data_value.type.Unsigned_Int = *((BACNET_UNSIGNED_INTEGER *)value);
        break;

    case BACNET_APPLICATION_TAG_BOOLEAN:
        data_value.type.Boolean = *((bool *)value);
        break;

    case BACNET_APPLICATION_TAG_CHARACTER_STRING:
        characterstring_init_ansi(&data_value.type.Character_String, (const char *)value);
        break;

    default:
        LOG_DBG("value tag unknown: %s", bactext_application_tag_name(value_tag));
        return -EINVAL;
    }

    uint8_t invoke_id = Send_Write_Property_Request_Address(
        &device->bac_addr, device->max_apdu, obj_id.type, obj_id.instance,
        PROP_PRESENT_VALUE, &data_value, priority, array_index);

    if (invoke_id == 0) {
        LOG_ERR("WriteProperty send failed (device %u)", device->device_id);
        return -ENOMEM;
    }

    LOG_DBG("WriteProperty sent to device %u, %s %u (invoke %u)", device->device_id,
            bactext_object_type_name(obj_id.type), obj_id.instance, invoke_id);
    return invoke_id;
}

/**
 * @brief Request an asynchronous write of a Present_Value.
 *
 * The request is queued and sent from the BACnet work queue.
 *
 * @param req Request to queue (copied).
 *
 * @retval 0 The request has been queued.
 * @retval -ENODEV The device is not in the table.
 * @retval -ENOSPC The request queue is full.
 */
int request_write_present_value(const struct write_pv_req *req)
{
    BAC_DEV dev;

    if (!device_copy_from_device_id(req->device_id, &dev)) {
        return -ENODEV;
    }

    if (k_msgq_put(&write_q, req, K_NO_WAIT) != 0) {
        return -ENOSPC;
    }

    bacnet_wq_submit(&write_work);
    return 0;
}

/**
 * @brief Work handler: send the queued WriteProperty requests.
 *
 * @param work Work item (unused).
 */
static void write_work_fn(struct k_work *work)
{
    struct write_pv_req req;

    ARG_UNUSED(work);

    while (k_msgq_get(&write_q, &req, K_NO_WAIT) == 0) {
        BAC_DEV dev;
        BACNET_UNSIGNED_INTEGER unsigned_value;
        void *value;

        /* Work on a copy: the table entry may change while we send */
        if (!device_copy_from_device_id(req.device_id, &dev)) {
            LOG_ERR("Write: device %u not found", req.device_id);
            continue;
        }

        switch (req.tag) {
        case BACNET_APPLICATION_TAG_REAL:
            value = &req.value.real;
            break;
        case BACNET_APPLICATION_TAG_ENUMERATED:
            value = &req.value.uint;
            break;
        case BACNET_APPLICATION_TAG_UNSIGNED_INT:
            unsigned_value = req.value.uint;
            value = &unsigned_value;
            break;
        case BACNET_APPLICATION_TAG_BOOLEAN:
            value = &req.value.boolean;
            break;
        default:
            LOG_DBG("Write: unsupported tag %s", bactext_application_tag_name(req.tag));
            continue;
        }

        write_device_object_present_value(&dev, req.obj_id, value, req.tag, req.priority,
                                          BACNET_ARRAY_ALL);
    }
}

/**
 * @brief Register the BACnet service handlers used for client purposes.
 *
 * Set the handler for ReadPropertyMultiple handler.
 *
 */
void client_init_handlers(void){
    apdu_set_unrecognized_service_handler_handler(handler_unrecognized_service);


    apdu_set_confirmed_handler(SERVICE_CONFIRMED_DEVICE_COMMUNICATION_CONTROL, handler_device_communication_control);
}

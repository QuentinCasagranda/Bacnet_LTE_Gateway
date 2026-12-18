#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <zephyr/kernel.h>
#include <errno.h>
#include "main.h"
/* BACnet Stack defines*/
#include "bacnet/bacdef.h"
/* BACnet Stack API */
#include "bacnet/bacdcode.h"
#include "bacnet/iam.h"
#include "bacnet/basic/binding/address.h"
#include "bacnet/basic/services.h"
#include "bacnet/basic/tsm/tsm.h"
#include "bacnet/basic/services.h"
#include "bacnet/bactext.h"
#include "bacnet/bacnet_discovery.h"

#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(bacnet_discovery, CONFIG_BACNET_DISCOVERY_LOG_LEVEL);

// ========== DEVICE AND OBJECT STORAGE ========== 
static BAC_DEV devices[MAX_DEVICES] EXT_RAM_BSS;
static BASIC_BAC_OBJ devices_objects[MAX_DEVICES][MAX_OBJECTS] EXT_RAM_BSS;
static BAC_SCHEDULE devices_schedules[MAX_DEVICES][MAX_SCHEDULES] EXT_RAM_BSS;
static K_MUTEX_DEFINE(devices_lock);
static K_MUTEX_DEFINE(devices_objects_lock);

// ========== WORK AND QUEUES ========== 
static struct k_work_delayable whois_work;
static bool whois_sent;

static struct k_work whois_manual_work;
static int64_t last_manual_whois;

K_MSGQ_DEFINE(read_q, sizeof(uint32_t), 8, 4);
static struct k_work read_work;

K_THREAD_STACK_DEFINE(bacnet_wq_stack, BACNET_WQ_STACK_SIZE);
static struct k_work_q bacnet_wq;

// ========== GLOBAL VARIABLES ========== 
static K_SEM_DEFINE(rp_done, 0, 1);
/* Protects rp_invoke, rp_result and rp_dev between the work queue thread
 * and the BACnet task thread (the ESP32-S3 is dual core). */
static K_MUTEX_DEFINE(rp_lock);

static volatile int rp_result;        /* 0 = ok, <0 = erreur */
static volatile uint32_t rp_count;    /* résultat de l'index 0 */
static volatile uint32_t s_count;    
static volatile uint32_t o_count;    
static volatile uint8_t rp_invoke;    /* invoke ID attendu */
static BAC_DEV *volatile rp_dev;

/* Static PDU buffer: only the bacnet_wq thread sends RPM requests, so it is
 * safe to share, and it keeps the work queue stack small. */
static uint8_t rpm_pdu[MAX_PDU];

static int get_schedule_of_dev_by_index(BAC_DEV *dev, uint32_t index, BAC_SCHEDULE **schedule);
static int update_schedule_object_properties(BAC_DEV *dev, uint32_t instance, BACNET_APPLICATION_DATA_VALUE *value);
static void update_device_array(uint32_t device_id, const BACNET_ADDRESS *addr, uint16_t max_apdu);
static int get_object_of_dev_by_index(BAC_DEV *dev, uint32_t index, BASIC_BAC_OBJ **object);
static int update_device_object_properties(BAC_DEV *dev, BACNET_OBJECT_ID obj_id, BACNET_APPLICATION_DATA_VALUE *value);
// ================================= BACNET HANDLERS =================================

/**
 * @brief Complete the pending ReadProperty request, if the invoke ID matches.
 *
 * Store the result and wake up the thread waiting in read_prop_sync().
 * Responses that do not belong to the pending request are ignored.
 *
 * @param invoke_id Invoke ID of the received response.
 * @param result 0 on success, a negative errno value otherwise.
 */
static void rp_complete(uint8_t invoke_id, int result)
{
    bool match;

    k_mutex_lock(&rp_lock, K_FOREVER);
    match = (rp_invoke != RP_NO_INVOKE) && (invoke_id == rp_invoke);
    if (match) {
        LOG_DBG("RP/RPM result: %i", result);
        rp_result = result;
        rp_invoke = RP_NO_INVOKE;   /* a late duplicate is now ignored */
    }
    k_mutex_unlock(&rp_lock);

    if (match) {
        k_sem_give(&rp_done);       /* always last, once everything is stored */
    }
}

/**
 * @brief Store the values of one object from a ReadPropertyMultiple-ACK.
 *
 * Walk the property list of @p rpm_data. Present_Value and Object_Name are
 * written into the matching object of the device being read (rp_dev). Other
 * properties are only logged. A property without a value is an access error:
 * its error class and code are logged.
 *
 * @param rpm_data Decoded read access data of one object (may be NULL).
 */
static void rpm_ack_handle_data(BACNET_READ_ACCESS_DATA *rpm_data)
{
    BACNET_PROPERTY_REFERENCE *listOfProperties = NULL;
    BACNET_APPLICATION_DATA_VALUE *value = NULL;
    uint32_t property_id = 0;
    bool array_value = false;
    if (rpm_data) {
        listOfProperties = rpm_data->listOfProperties;
        const BACNET_OBJECT_ID obj_id ={
            .type = rpm_data->object_type,
            .instance = rpm_data->object_instance,
        };
        
        while (listOfProperties) {
            value = listOfProperties->value;
            LOG_INF("%p", value);
            property_id = listOfProperties->propertyIdentifier;

            if (value)
            {
                if (value->next) {
                    array_value = true;
                } else {
                    array_value = false;
                }
                int rc = 0;
                while (value) {
                    switch (property_id)
                    {
                    case PROP_PRESENT_VALUE:
                        rc = update_device_object_properties(rp_dev, obj_id, value);
                        if (rc < 0){
                            LOG_ERR("Cannot update device_object: %i", rc);
                        }
                        break;

                    case PROP_OBJECT_NAME:
                        if (obj_id.type == OBJECT_SCHEDULE )
                        {
                            rc = update_schedule_object_properties(rp_dev, obj_id.instance, value);
                        }else
                        {
                            rc = update_device_object_properties(rp_dev, obj_id, value);
                        }
                        if (rc < 0){
                            LOG_ERR("Cannot update device_object: %i", rc);
                        }
                        break;
                    
                    case PROP_WEEKLY_SCHEDULE: 
                        rc = update_schedule_object_properties(rp_dev, obj_id.instance, value);
                        if (rc < 0){
                            LOG_ERR("Cannot update device_object: %i", rc);
                        }
                        break;
                    default:
                        LOG_DBG("Unsupported property %s", bactext_property_name(property_id));
                        break;
                    }
                    value = value->next;
                }
            }
            else {
                /* AccessError */
                LOG_DBG("Property_id %u",property_id);
                LOG_DBG("Object type %s", bactext_object_type_name(obj_id.type));
                LOG_DBG("Object instance %u", obj_id.instance);
                LOG_ERR("BACnet RPM ack Error: %s: %s\r\n",
                    bactext_error_class_name(
                        (int)listOfProperties->error.error_class),
                    bactext_error_code_name(
                        (int)listOfProperties->error.error_code));
            }
            listOfProperties = listOfProperties->next;
        }
    }
}

/**
 * @brief Handle a received I-Am unconfirmed request.
 *
 * Decode the I-Am, add the sender to the BACnet stack address cache and
 * to the local device table (create or refresh the entry).
 *
 * @param service_request Buffer holding the I-Am service request.
 * @param service_len Length of the service request in bytes.
 * @param src Address of the device that sent the I-Am.
 */
static void custom_handler_i_am_add(uint8_t *service_request, uint16_t service_len, BACNET_ADDRESS *src){
    
    int len = 0;
    uint32_t device_id = 0;
    unsigned max_apdu = 0;
    int segmentation = 0;
    uint16_t vendor_id = 0;

    len = bacnet_iam_request_decode(
        service_request, service_len, &device_id, &max_apdu, &segmentation,
        &vendor_id);
    LOG_DBG("Received I-Am Request");

    if (len != -1) {
        LOG_DBG("From %lu, MAC = %d.%d.%d.%d.%d.%d",(unsigned long)device_id, src->mac[0], src->mac[1], src->mac[2],src->mac[3], src->mac[4], src->mac[5]);
        address_add(device_id, max_apdu, src);
        update_device_array(device_id, src, max_apdu);
    } else {
        LOG_ERR("Unable to decode I-AM request.");
    }

    return;
}

/**
 * @brief Handle a ReadProperty-ACK for the Object_List property.
 *
 * If the invoke ID matches the pending request (rp_invoke), store the result
 * in the device being read: index 0 is the object count, indexes 1..N are
 * object identifiers. The waiting thread is then released through the
 * rp_done semaphore. The TSM invoke ID is always freed.
 *
 * @param service_request Buffer holding the ReadProperty-ACK service data.
 * @param service_len Length of the service data in bytes.
 * @param src Address of the responding device (unused).
 * @param service_data APDU header data, including the invoke ID.
 */
static void custom_handler_read_property_ack(uint8_t *service_request, uint16_t service_len, BACNET_ADDRESS *src, BACNET_CONFIRMED_SERVICE_ACK_DATA *service_data)
{
    ARG_UNUSED(src);
    BACNET_READ_PROPERTY_DATA data;
    BACNET_APPLICATION_DATA_VALUE value;
    BASIC_BAC_OBJ *obj = NULL;
    BAC_SCHEDULE *schedule = NULL;

    int len = rp_ack_decode_service_request(service_request, service_len, &data);
    k_mutex_lock(&rp_lock, K_FOREVER);
    if (service_data->invoke_id == rp_invoke) {
        int result = -EBADMSG;

        if (len > 0) {
            int vlen = bacapp_decode_known_array_property(data.application_data, data.application_data_len, &value , data.object_type, data.object_property, data.array_index);

            if (vlen > 0) {
                if (data.array_index == 0 && value.tag == BACNET_APPLICATION_TAG_UNSIGNED_INT &&
                    rp_dev != NULL) {
                    /* index 0 : nombre d'objets */
                    rp_count = value.type.Unsigned_Int;
                    result = 0;
                } else if (data.array_index >= 1 && value.tag == BACNET_APPLICATION_TAG_OBJECT_ID &&
                           rp_dev != NULL) {

                    if(value.type.Object_Id.type == OBJECT_SCHEDULE)
                    {
                        if(s_count + 1 <= MAX_SCHEDULES)
                        {
                            s_count ++;
                            LOG_DBG("schedule count: %u", s_count);
                            int rc = get_schedule_of_dev_by_index(rp_dev, s_count - 1, &schedule);
                            if (rc < 0){
                                LOG_ERR("Cannot write object info : %i", rc);
                                result = rc; 
                            }else
                            {
                                k_mutex_lock(&devices_objects_lock, K_FOREVER);
                                schedule->instance = value.type.Object_Id.instance;
                                k_mutex_unlock(&devices_objects_lock);
                                result = 0;
                            }
                        }

                    }else{
                        if (o_count + 1 <= MAX_OBJECTS)
                        {
                            o_count++;
                            int rc = get_object_of_dev_by_index(rp_dev, o_count - 1, &obj);
                            if (rc < 0){
                                LOG_ERR("Cannot write object info : %i", rc);
                                result = rc; 
                            }else{
                                k_mutex_lock(&devices_objects_lock, K_FOREVER);
                                obj->info.type = value.type.Object_Id.type;
                                obj->info.instance = value.type.Object_Id.instance;
                                k_mutex_unlock(&devices_objects_lock);
                                result = 0;
                            }
                        }
                        
                    }
                    
                }
            }
        }
        rp_complete(service_data->invoke_id, result);
    }
    k_mutex_unlock(&rp_lock);
    
    if (len > 0) {
        rp_ack_print_data(&data);
    }
    tsm_free_invoke_id(service_data->invoke_id);
}

/**
 * @brief Handle a ReadPropertyMultiple-ACK.
 *
 * Decode the ACK into a list of read access data. For each object, store the
 * values in the device table (rpm_ack_handle_data()), print them, then free
 * the decoded data. Finally, complete the pending request with 0 on success
 * or -EBADMSG if the ACK is malformed.
 *
 * @param service_request Buffer holding the RPM-ACK service data.
 * @param service_len Length of the service data in bytes.
 * @param src Address of the responding device (unused).
 * @param service_data APDU header data, including the invoke ID.
 *
 * If the decode buffer cannot be allocated, the pending request is completed
 * with -ENOMEM. The TSM invoke ID is always freed.
 */
static void custom_handler_read_property_multiple_ack(uint8_t *service_request, uint16_t service_len, BACNET_ADDRESS *src, BACNET_CONFIRMED_SERVICE_ACK_DATA *service_data)
{
    int len = 0;
    int result = -ENOMEM;
    BACNET_READ_ACCESS_DATA *rpm_data;

    (void)src;

    rpm_data = calloc(1, sizeof(BACNET_READ_ACCESS_DATA));
    if (rpm_data) {
        result = -EBADMSG;
        len = rpm_ack_decode_service_request(
            service_request, service_len, rpm_data);
        if (len > 0) {
            while (rpm_data) {
                rpm_ack_handle_data(rpm_data);
                rpm_ack_print_data(rpm_data);
                rpm_data = rpm_data_free(rpm_data);
            }
            result = 0;
        } else {
            LOG_ERR("RPM Ack Malformed! Freeing memory...");
            while (rpm_data) {
                rpm_data = rpm_data_free(rpm_data);
            }
        }
    }
    rp_complete(service_data->invoke_id, result);
    tsm_free_invoke_id(service_data->invoke_id);
}

/**
 * @brief Handle a BACnet Error response to a ReadProperty or
 *        ReadPropertyMultiple request.
 *
 * Print the error class and code, complete the pending request with
 * -EREMOTE, then free the TSM invoke ID.
 *
 * @param src Address of the responding device (unused).
 * @param invoke_id Invoke ID of the failed request.
 * @param error_class BACnet error class.
 * @param error_code BACnet error code.
 */
static void rp_error_handler(BACNET_ADDRESS *src, uint8_t invoke_id, BACNET_ERROR_CLASS error_class, BACNET_ERROR_CODE error_code)
{
    ARG_UNUSED(src);

    LOG_ERR("RP error: %s / %s (invoke %u)",
            bactext_error_class_name(error_class),
            bactext_error_code_name(error_code), invoke_id);

    rp_complete(invoke_id, -EREMOTE);   /* the device answered: not a timeout */
    tsm_free_invoke_id(invoke_id);
}

/**
 * @brief Handle a BACnet Abort response.
 *
 * Print the abort reason, complete the pending request with -ECONNABORTED,
 * then free the TSM invoke ID.
 *
 * @param src Address of the responding device (unused).
 * @param invoke_id Invoke ID of the aborted request.
 * @param abort_reason BACnet abort reason.
 * @param server True if the abort was sent by the server (unused).
 */
static void rp_abort_handler(BACNET_ADDRESS *src, uint8_t invoke_id, uint8_t abort_reason, bool server)
{
    ARG_UNUSED(src);
    ARG_UNUSED(server);

    LOG_ERR("RP abort: %s (invoke %u)",
            bactext_abort_reason_name(abort_reason), invoke_id);

    rp_complete(invoke_id, -ECONNABORTED);
    tsm_free_invoke_id(invoke_id);
}

/**
 * @brief Handle a BACnet Reject response.
 *
 * Print the reject reason, complete the pending request with -EPROTO, then
 * free the TSM invoke ID.
 *
 * @param src Address of the responding device (unused).
 * @param invoke_id Invoke ID of the rejected request.
 * @param reject_reason BACnet reject reason.
 */
static void rp_reject_handler(BACNET_ADDRESS *src, uint8_t invoke_id, uint8_t reject_reason)
{
    ARG_UNUSED(src);

    LOG_ERR("RP reject: %s (invoke %u)",
            bactext_reject_reason_name(reject_reason), invoke_id);

    rp_complete(invoke_id, -EPROTO);
    tsm_free_invoke_id(invoke_id);
}


// ================================= DISCOVERY FUNCTIONS =================================

/**
 * @brief Read one element of Object_List from a remote device (blocking).
 *
 * Send a ReadProperty request and wait for the answer (ACK, error, abort or
 * reject) for at most RP_WINDOW_MS. The result is stored in @p dev by the
 * ACK handler.
 *
 * @param dev Device to read from.
 * @param index Array index of Object_List (0 = object count, 1..N = objects).
 *
 * @retval 0 The element was read and stored.
 * @retval -ENOMEM No invoke ID available or invalid max APDU.
 * @retval -ETIMEDOUT No answer within RP_WINDOW_MS.
 * @retval -EBADMSG The answer could not be decoded.
 * @retval -EREMOTE The device answered with a BACnet Error.
 * @retval -ECONNABORTED The device answered with an Abort.
 * @retval -EPROTO The device answered with a Reject.
 */
static int read_prop_sync(BAC_DEV *dev, uint32_t index)
{
    uint8_t id;

    k_sem_reset(&rp_done);

    /* Send and store the invoke ID in one critical section, so a fast
     * response cannot be handled before rp_invoke is set. */
    k_mutex_lock(&rp_lock, K_FOREVER);
    rp_result = -ETIMEDOUT;
    rp_dev = dev;
    k_mutex_lock(&devices_lock, K_FOREVER);
    id = Send_Read_Property_Request_Address(&dev->bac_addr, dev->max_apdu,
            OBJECT_DEVICE, dev->device_id, PROP_OBJECT_LIST, index);
    k_mutex_unlock(&devices_lock);
    rp_invoke = id;                 /* id == 0 means "send failed" */
    k_mutex_unlock(&rp_lock);

    if (id == 0) {
        return -ENOMEM;
    }

    if (k_sem_take(&rp_done, K_MSEC(RP_WINDOW_MS)) != 0) {
        k_mutex_lock(&rp_lock, K_FOREVER);
        rp_invoke = RP_NO_INVOKE;   /* ignore any late response */
        k_mutex_unlock(&rp_lock);
        tsm_free_invoke_id(id);     /* no handler freed it: do it here */
        return -ETIMEDOUT;
    }

    return rp_result;
}

/**
 * @brief Read Object_Name and Present_Value of one remote object (blocking).
 *
 * Build a RPM request with two properties, send it, and wait for the
 * answer (ACK, error, abort or reject) for at most RP_WINDOW_MS.
 *
 * @param dev Device to read from.
 * @param type Object type to read.
 * @param instance Object instance to read.
 *
 * The values are stored in the device table by the RPM-ACK handler.
 *
 * @retval 0 The answer was received and decoded.
 * @retval -ENOMEM No invoke ID available or request too big.
 * @retval -ETIMEDOUT No answer within RP_WINDOW_MS.
 * @retval -EBADMSG The answer could not be decoded.
 * @retval -EREMOTE The device answered with a BACnet Error.
 * @retval -ECONNABORTED The device answered with an Abort.
 * @retval -EPROTO The device answered with a Reject.
 */
static int read_rpm_sync(BAC_DEV *dev, BACNET_OBJECT_TYPE type, uint32_t instance)
{
    uint8_t id;
    BACNET_PROPERTY_REFERENCE prop_value = {
            .next = NULL,
        };
    BACNET_PROPERTY_REFERENCE prop_name = {
        .propertyIdentifier = PROP_OBJECT_NAME,
        .propertyArrayIndex = BACNET_ARRAY_ALL,
        .next = &prop_value,
    };
    BACNET_READ_ACCESS_DATA request = {
        .object_type = type,
        .object_instance = instance,
        .listOfProperties = &prop_name,
        .next = NULL,
    };
    // revoir ça on peut pas déclarer des var dans un switch
    switch (type)
    {
    case OBJECT_SCHEDULE:
        prop_value.propertyIdentifier = PROP_WEEKLY_SCHEDULE;
        prop_value.propertyArrayIndex = BACNET_ARRAY_ALL;
        break;
    
    default:
        prop_value.propertyIdentifier = PROP_PRESENT_VALUE;
        prop_value.propertyArrayIndex = BACNET_ARRAY_ALL;
        break;
    }
    

    k_sem_reset(&rp_done);

    /* Send and store the invoke ID in one critical section, so a fast
     * response cannot be handled before rp_invoke is set. */
    k_mutex_lock(&rp_lock, K_FOREVER);
    rp_result = -ETIMEDOUT;
    k_mutex_lock(&devices_lock, K_FOREVER);
    id = Send_Read_Property_Multiple_Request_Address(
        &dev->bac_addr, dev->max_apdu, rpm_pdu, sizeof(rpm_pdu), &request);
    k_mutex_unlock(&devices_lock);
    rp_invoke = id;                 /* id == 0 means "send failed" */
    k_mutex_unlock(&rp_lock);

    if (id == 0) {
        return -ENOMEM;
    }

    if (k_sem_take(&rp_done, K_MSEC(RP_WINDOW_MS)) != 0) {
        k_mutex_lock(&rp_lock, K_FOREVER);
        rp_invoke = RP_NO_INVOKE;   /* ignore any late response */
        k_mutex_unlock(&rp_lock);
        tsm_free_invoke_id(id);
        return -ETIMEDOUT;
    }

    return rp_result;
}

/**
 * @brief Read the whole Object_List of a remote device.
 *
 * Read the object count (index 0), then each object identifier one by one.
 * Stop at the first failure.
 *
 * @param dev Device to read from.
 *
 * @retval 0 All objects were read.
 * @retval Negative error code from read_prop_sync() on the first failure.
 */
static int update_objects_of_device(BAC_DEV *dev)
{
    int ret = read_prop_sync(dev, 0);            /* nombre d'objets */
    if (ret < 0) return ret;

    k_mutex_lock(&rp_lock, K_FOREVER);
    s_count = 0;
    o_count = 0;
    uint32_t n = rp_count;
    k_mutex_unlock(&rp_lock);
    for (uint32_t i = 1; i <= n; i++) {
        ret = read_prop_sync(dev, i);
        if (ret < 0) {
            
            k_mutex_lock(&devices_lock, K_FOREVER);
            LOG_ERR("update_object : dev %u index %u err %d", dev->device_id, i, ret);
            k_mutex_unlock(&devices_lock);
            break;                               /* ne bloque pas les autres */
        }
    }
    k_mutex_lock(&rp_lock, K_FOREVER);
    k_mutex_lock(&devices_lock, K_FOREVER);
    dev->object_count = o_count;
    dev->schedule_count = s_count; 
    k_mutex_unlock(&devices_lock);
    k_mutex_unlock(&rp_lock);
    return ret;
}

/**
 * @brief Create or refresh a device entry in the device table.
 *
 * If the device already exists, update its address and max APDU, mark it
 * online and seen, and reset its miss counter. Otherwise, use the first free
 * slot. If the table is full, the device is ignored with a warning.
 *
 * @param device_id BACnet device instance.
 * @param addr Address of the device (it may have changed).
 * @param max_apdu Maximum APDU length accepted by the device.
 */
static void update_device_array(uint32_t device_id, const BACNET_ADDRESS *addr, uint16_t max_apdu)
{
    BAC_DEV *free_slot = NULL;

    k_mutex_lock(&devices_lock, K_FOREVER);

    for (int i = 0; i < MAX_DEVICES; i++) {
        BAC_DEV *d = &devices[i];

        if (d->used && d->device_id == device_id) {
            d->bac_addr = *addr;               
            d->max_apdu = max_apdu;
            d->seen = true;
            d->online = true;
            d->miss_count = 0;
            d->last_seen = k_uptime_get();
            k_mutex_unlock(&devices_lock);
            return;
        }
        if (!d->used && free_slot == NULL) {
            free_slot = d;
        }
    }

    if (free_slot != NULL) {
        memset(free_slot, 0, sizeof(*free_slot));
        free_slot->used = true;
        free_slot->online = true;
        free_slot->seen = true;
        free_slot->device_id = device_id;
        free_slot->bac_addr = *addr;
        free_slot->max_apdu = max_apdu;
        free_slot->last_seen = k_uptime_get();
    } else {
        LOG_WRN("Device table full, I-Am from %u ignored", device_id);
    }

    k_mutex_unlock(&devices_lock);
}

/**
 * @brief Get the object table that belongs to a device.
 *
 * The object table has the same index in devices_objects as the device in
 * the devices table.
 *
 * @param dev Device entry (must point inside the devices table).
 * @param object_table Set to the first element of the device's object table
 *                     (MAX_OBJECTS entries).
 */
static void get_objects_table_from_dev(BAC_DEV *dev, BASIC_BAC_OBJ **object_table)
{
    *object_table = devices_objects[(dev - devices)];
}

/**
 * @brief Find an object of a device by its type and instance.
 *
 * Search the first object_count entries of the device's object table.
 *
 * @param dev Device to search in.
 * @param obj_id Type and instance of the object to find.
 * @param object Set to the matching entry of the table (not a copy).
 *
 * @retval true The object was found.
 * @retval false The device has no such object.
 */
static bool get_object_of_dev(BAC_DEV *dev, BACNET_OBJECT_ID obj_id, BASIC_BAC_OBJ **object)
{
    BASIC_BAC_OBJ *objs = NULL;
    get_objects_table_from_dev(dev, &objs);
    uint32_t count = get_object_count(dev);
    k_mutex_lock(&devices_objects_lock, K_FOREVER);
    for (uint32_t i = 0; i < count && i < MAX_OBJECTS; i++) {
        if (objs[i].info.type == obj_id.type && objs[i].info.instance == obj_id.instance) {
            *object = &objs[i];
            k_mutex_unlock(&devices_objects_lock);
            return true;
        }
    }
    k_mutex_unlock(&devices_objects_lock);
    return false;
}

/**
 * @brief Get a pointer to an object of a device, searching by position.
 *
 * @param dev Device to read from.
 * @param index Position of the object in the device's object table
 *              (0 = first object).
 * @param object Set to the entry of the table (not a copy).
 *
 * @retval 0 The object was found.
 * @retval -EINVAL @p index is not lower than the object count.
 *
 * @note The returned pointer is not protected by devices_objects_lock once
 *       this function returns: lock it before writing through it.
 */
static int get_object_of_dev_by_index(BAC_DEV *dev, uint32_t index, BASIC_BAC_OBJ **object)
{
    BASIC_BAC_OBJ *objs = NULL;
    uint32_t object_count = get_object_count(dev);

    if ((index >= object_count || index >= MAX_OBJECTS) && object_count !=0) {
        return -EINVAL;
    }

    get_objects_table_from_dev(dev, &objs);

    k_mutex_lock(&devices_objects_lock, K_FOREVER);
    *object = &objs[index];
    k_mutex_unlock(&devices_objects_lock);
    return 0;
}

/**
 * @brief Store a property value received from a device in its object.
 *
 * The field written depends on the value tag: REAL and ENUMERATED update
 * the object value, CHARACTER_STRING updates the object name (at most 31
 * characters). Other tags are ignored.
 *
 * @param dev Device that owns the object.
 * @param obj_id Type and instance of the object to update.
 * @param value Decoded property value.
 *
 * @retval 0 The object was updated (or the tag was ignored).
 * @retval -ENOENT The device has no such object.
 */
static int update_device_object_properties(BAC_DEV *dev, BACNET_OBJECT_ID obj_id, BACNET_APPLICATION_DATA_VALUE *value)
{
    BASIC_BAC_OBJ *obj = NULL;
    if(!get_object_of_dev(dev, obj_id, &obj)){
        return -ENOENT;
    }

    k_mutex_lock(&devices_objects_lock, K_FOREVER);

    switch (value->tag)
    {
    case BACNET_APPLICATION_TAG_REAL:
        obj->value.real = value->type.Real;
        obj->value_tag = BACNET_APPLICATION_TAG_REAL;
        LOG_DBG("%s - %u value: %.2f", bactext_object_type_name(obj->info.type), obj->info.instance, (double)obj->value.real);
        break;

    case BACNET_APPLICATION_TAG_ENUMERATED:
        obj->value.uint = value->type.Enumerated;
        obj->value_tag = BACNET_APPLICATION_TAG_ENUMERATED;
        LOG_DBG("%s - %u value: %u", bactext_object_type_name(obj->info.type), obj->info.instance, obj->value.uint);
        break;

    case BACNET_APPLICATION_TAG_UNSIGNED_INT:
        obj->value.uint = (uint32_t)value->type.Unsigned_Int;
        obj->value_tag = BACNET_APPLICATION_TAG_UNSIGNED_INT;
        LOG_DBG("%s - %u value: %u", bactext_object_type_name(obj->info.type), obj->info.instance, obj->value.uint);
        break;

    case BACNET_APPLICATION_TAG_BOOLEAN:
        obj->value.uint = value->type.Boolean ? 1 : 0;
        obj->value_tag = BACNET_APPLICATION_TAG_BOOLEAN;
        break;

    case BACNET_APPLICATION_TAG_CHARACTER_STRING:
        {
        const BACNET_CHARACTER_STRING *name = &value->type.Character_String;
        size_t len = MIN(name->length, sizeof(obj->name) - 1);
    
        if (name->length >= sizeof(obj->name)) {
            LOG_WRN("Object name too long, truncated");
        }
        memcpy(obj->name, name->value, len);
        obj->name[len] = '\0';
        LOG_DBG("%s - %u name: %s", bactext_object_type_name(obj->info.type), obj->info.instance, obj->name);
        break;
        }

    default:
        LOG_DBG("value tag unsupported: %s", bactext_application_tag_name(value->tag));
        break;
    }

    k_mutex_unlock(&devices_objects_lock);
    return 0;
}

/**
 * @brief Get the schedule table that belongs to a device.
 *
 * The schedule table has the same index in devices_schedules as the device in
 * the devices table.
 *
 * @param dev Device entry (must point inside the devices table).
 * @param schedule_table Set to the first element of the device's schedule table
 *                        (MAX_SCHEDULES entries).
 */
static void get_schedules_table_from_dev(BAC_DEV *dev, BAC_SCHEDULE **schedule_table)
{
    *schedule_table = devices_schedules[(dev - devices)];
}

/**
 * @brief Find a schedule of a device by its instance.
 *
 * Search the first schedule_count entries of the device's schedule table.
 *
 * @param dev Device to search in.
 * @param instance instance of the schedule to find.
 * @param schedule Set to the matching entry of the table (not a copy).
 *
 * @retval true The schedule was found.
 * @retval false The device has no such schedule.
 * 
  * @note The returned pointer is not protected by devices_objects_lock once
 *       this function returns: lock it before writing through it. 
 */
static bool get_schedule_of_dev(BAC_DEV *dev, uint32_t instance, BAC_SCHEDULE **schedule)
{
    BAC_SCHEDULE *schedules = NULL;
    get_schedules_table_from_dev(dev, &schedules);
    uint32_t count = get_schedule_count(dev);
    k_mutex_lock(&devices_objects_lock, K_FOREVER);
    for (uint32_t i = 0; i < count && i < MAX_SCHEDULES; i++) {
        if (schedules[i].instance == instance) {
            *schedule = &schedules[i];
            k_mutex_unlock(&devices_objects_lock);
            return true;
        }
    }
    k_mutex_unlock(&devices_objects_lock);
    return false;
}

/**
 * @brief Get a pointer to a schedule of a device, searching by position.
 *
 * @param dev Device to read from.
 * @param index Position of the object in the device's object table
 *              (0 = first object).
 * @param schedule Set to the entry of the table (not a copy).
 *
 * @retval 0 The object was found.
 * @retval -EINVAL @p index is not lower than the object count.
 *
 * @note The returned pointer is not protected by devices_objects_lock once
 *       this function returns: lock it before writing through it.
 */
static int get_schedule_of_dev_by_index(BAC_DEV *dev, uint32_t index, BAC_SCHEDULE **schedule)
{
    BAC_SCHEDULE *schedules = NULL;
    uint32_t schedule_count = get_schedule_count(dev);

    if ((index >= schedule_count || index >= MAX_OBJECTS) && schedule_count !=0) {
        return -EINVAL;
    }

    get_schedules_table_from_dev(dev, &schedules);

    k_mutex_lock(&devices_objects_lock, K_FOREVER);
    *schedule = &schedules[index];
    k_mutex_unlock(&devices_objects_lock);
    return 0;
}

/**
 * @brief Store a property value received from a device in its schedule.
 *
 * The field written depends on the value tag: WEEKLY_SCHEDULE update
 * the schedule Weekly Schedule, CHARACTER_STRING updates the schedule name (at most 31
 * characters). Other tags are ignored.
 *
 * @param dev Device that owns the object.
 * @param instance Instance of the schedule to update.
 * @param value Decoded property value.
 *
 * @retval 0 The object was updated (or the tag was ignored).
 * @retval -ENOENT The device has no such object.
 */
static int update_schedule_object_properties(BAC_DEV *dev, uint32_t instance, BACNET_APPLICATION_DATA_VALUE *value)
{
    BAC_SCHEDULE *schedule = NULL;
    if(!get_schedule_of_dev(dev, instance, &schedule)){
        return -ENOENT;
    }

    k_mutex_lock(&devices_objects_lock, K_FOREVER);

    switch (value->tag)
    {
    case BACNET_APPLICATION_TAG_WEEKLY_SCHEDULE:
        for (size_t i = 0; i < 7; i++)
        {
            schedule->tv_count[i] = MIN(value->type.Weekly_Schedule.weeklySchedule[i].TV_Count, MAX_TV_PER_DAY);
            if (value->type.Weekly_Schedule.weeklySchedule[i].TV_Count > MAX_TV_PER_DAY)
            {
                schedule->truncated = true;

            }else
            {
                schedule->truncated = false;
            }
            
            for (size_t j = 0; j < schedule->tv_count[i]; j++)
            {
                schedule->tv[i][j].tag = value->type.Weekly_Schedule.weeklySchedule[i].Time_Values[j].Value.tag;
                schedule->tv[i][j].minute = value->type.Weekly_Schedule.weeklySchedule[i].Time_Values[j].Time.min;
                schedule->tv[i][j].hour = value->type.Weekly_Schedule.weeklySchedule[i].Time_Values[j].Time.hour;
                switch (schedule->tv[i][j].tag)
                {
                case BACNET_APPLICATION_TAG_ENUMERATED:
                    schedule->tv[i][j].value.uint = value->type.Weekly_Schedule.weeklySchedule[i].Time_Values[j].Value.type.Enumerated;
                    break;
                
                case BACNET_APPLICATION_TAG_REAL:
                    schedule->tv[i][j].value.real = value->type.Weekly_Schedule.weeklySchedule[i].Time_Values[j].Value.type.Real;
                    break;
                
                case BACNET_APPLICATION_TAG_SIGNED_INT:
                    schedule->tv[i][j].value.signed_int = value->type.Weekly_Schedule.weeklySchedule[i].Time_Values[j].Value.type.Signed_Int;
                    break;
                
                case BACNET_APPLICATION_TAG_UNSIGNED_INT:
                    schedule->tv[i][j].value.uint = value->type.Weekly_Schedule.weeklySchedule[i].Time_Values[j].Value.type.Unsigned_Int;
                    break;
                
                case BACNET_APPLICATION_TAG_BOOLEAN:
                    schedule->tv[i][j].value.boolean = value->type.Weekly_Schedule.weeklySchedule[i].Time_Values[j].Value.type.Boolean;
                    break; 
                
                case BACNET_APPLICATION_TAG_NULL:
                    schedule->tv[i][j].value.uint = 0;
                    break;        
                
                default:
                    LOG_DBG("unknown tag %s", bactext_application_tag_name(schedule->tv[i][j].tag));
                    break;
                }
                
            }
            
        }
        break;

    case BACNET_APPLICATION_TAG_CHARACTER_STRING:
        {
        const BACNET_CHARACTER_STRING *name = &value->type.Character_String;
        size_t len = MIN(name->length, sizeof(schedule->name) - 1);
    
        if (name->length >= sizeof(schedule->name)) {
            LOG_WRN("Schedule name too long, truncated");
        }
        memcpy(schedule->name, name->value, len);
        schedule->name[len] = '\0';
        LOG_DBG("schedule - %u name: %s",schedule->instance, schedule->name);
        break;
        }

    default:
        LOG_DBG("value tag unsupported: %s", bactext_application_tag_name(value->tag));
        break;
    }

    k_mutex_unlock(&devices_objects_lock);
    return 0;
}

/**
 * @brief Get the number of devices currently stored in the table.
 *
 * @return Number of used entries (online or offline).
 */
uint8_t get_devices_count(void){

    uint8_t count = 0;

    k_mutex_lock(&devices_lock, K_FOREVER);
    for (size_t i = 0; i < MAX_DEVICES; i++)
    {
        if(devices[i].used)
        {
            count ++;
        }
    }
    k_mutex_unlock(&devices_lock);
    return count;
}

/**
 * @brief Get the number of objects of a device.
 *
 * The value comes from index 0 of the device's Object_List, read by
 * update_objects_of_device(). It is 0 until the list has been read.
 *
 * @param dev Device entry.
 *
 * @return Number of objects of the device.
 */
uint32_t get_object_count(BAC_DEV *dev){

    uint32_t count = 0;

    k_mutex_lock(&devices_lock, K_FOREVER);
    count = dev->object_count;
    k_mutex_unlock(&devices_lock);
    return count;
}

/**
 * @brief Get the number of schedules of a device.
 *
 * The value comes from the number of schedules read from the device's Object_List, in the
 * update_objects_of_device() function. It is 0 until the list has been read.
 *
 * @param dev Device entry.
 *
 * @return Number of schedules of the device.
 */
uint32_t get_schedule_count(BAC_DEV *dev){

    uint32_t count = 0;

    k_mutex_lock(&devices_lock, K_FOREVER);
    count = dev->schedule_count;
    k_mutex_unlock(&devices_lock);
    return count;
}

/**
 * @brief Copy an object of a device, searching by its type and instance.
 *
 * Search the first object_count entries of the device's object table.
 *
 * @param dev Device to search in.
 * @param obj_id Type and instance of the object to find.
 * @param object Copy of the object entry.
 *
 * @retval true The object was copied.
 * @retval false The device has no such object.
 */
bool copy_object_of_dev(BAC_DEV *dev, BACNET_OBJECT_ID obj_id, BASIC_BAC_OBJ *object)
{
    BASIC_BAC_OBJ *objs = NULL;
    get_objects_table_from_dev(dev, &objs);

    k_mutex_lock(&devices_objects_lock, K_FOREVER);
    for (uint32_t i = 0; i < dev->object_count && i < MAX_OBJECTS; i++) {
        if (objs[i].info.type == obj_id.type && objs[i].info.instance == obj_id.instance) {
            *object = objs[i];
            k_mutex_unlock(&devices_objects_lock);
            return true;
        }
    }
    k_mutex_unlock(&devices_objects_lock);
    return false;
}

/**
 * @brief Copy an object of a device, searching by position.
 *
 * @param dev Device to read from.
 * @param index Position of the object in the device's object table
 *              (0 = first object).
 * @param object Copy of the object entry.
 *
 * @retval 0 The object was copied.
 * @retval -EINVAL @p index is not lower than the object count.
 */
int copy_object_of_dev_by_index(BAC_DEV *dev, uint32_t index, BASIC_BAC_OBJ *object)
{
    BASIC_BAC_OBJ *objs = NULL;
    k_mutex_lock(&devices_lock, K_FOREVER);
    uint32_t object_count = dev->object_count;
    k_mutex_unlock(&devices_lock);

    if (index >= object_count || index >= MAX_OBJECTS) {
        return -EINVAL;
    }

    get_objects_table_from_dev(dev, &objs);

    k_mutex_lock(&devices_objects_lock, K_FOREVER);
    *object = objs[index];
    k_mutex_unlock(&devices_objects_lock);
    return 0;
}

/**
 * @brief Copy a schedule of a device, searching by its instance.
 *
 * Search the first schedule_count entries of the device's schedule table.
 *
 * @param dev Device to search in.
 * @param instance instance of the schedule to find.
 * @param schedule Copy of the schedule entry.
 *
 * @retval true The schedule was copied.
 * @retval false The device has no such schedule.
 */
bool copy_schedule_of_dev(BAC_DEV *dev, uint32_t instance, BAC_SCHEDULE *schedule)
{
    BAC_SCHEDULE *schedules = NULL;
    get_schedules_table_from_dev(dev, &schedules);
    uint32_t count = get_schedule_count(dev);
    k_mutex_lock(&devices_objects_lock, K_FOREVER);
    for (uint32_t i = 0; i < count && i < MAX_SCHEDULES; i++) {
        if (schedules[i].instance == instance) {
            *schedule = schedules[i]; 
            k_mutex_unlock(&devices_objects_lock);
            return true;
        }
    }
    k_mutex_unlock(&devices_objects_lock);
    return false;
}

/**
 * @brief Copy a schedule of a device, searching by position.
 *
 * @param dev Device to read from.
 * @param index Position of the schedule in the device's schedule table
 *              (0 = first object).
 * @param schedule Copy of the schedule entry.
 *
 * @retval 0 The schedule was copied.
 * @retval -EINVAL @p index is not lower than the schedule count.
 */
int copy_schedule_of_dev_by_index(BAC_DEV *dev, uint32_t index, BAC_SCHEDULE *schedule)
{
    BAC_SCHEDULE *schedules = NULL;
    uint32_t count = get_schedule_count(dev);

    if (index >= count || index >= MAX_SCHEDULES) {
        return -EINVAL;
    }

    get_schedules_table_from_dev(dev, &schedules);

    k_mutex_lock(&devices_objects_lock, K_FOREVER);
    *schedule = schedules[index];
    k_mutex_unlock(&devices_objects_lock);
    return 0;
}

/**
 * @brief Look up an online device in the device table.
 *
 * @param device_id BACnet device instance to look for.
 * @param dev Pointer to the matching table entry.
 *
 * @retval 0 The device was found and is online.
 * @retval -EHOSTUNREACH The device is known but offline.
 * @retval -ENODEV The device is not in the table.
 *
 * @note The returned pointer refers to the table itself (not a copy) and is
 *       no longer protected by the mutex once this function returns.
 */
int get_device_from_device_id(uint32_t device_id, BAC_DEV **dev)
{
    int ret = -ENODEV;

    k_mutex_lock(&devices_lock, K_FOREVER);
    for (size_t i = 0; i < MAX_DEVICES; i++) {
        if (!devices[i].used || devices[i].device_id != device_id) {
            continue;
        }
        if (devices[i].online) {
            *dev = &devices[i];
            ret = 0;
        } else {
            ret = -EHOSTUNREACH;
        }
        break;
    }
    k_mutex_unlock(&devices_lock);

    return ret;
}

/**
 * @brief Register the BACnet service handlers used for discovery.
 *
 * Set the handlers for Who-Is, Who-Has, I-Am, ReadProperty (request and
 * ACK), ReadPropertyMultiple (ACK and error), and the ReadProperty error,
 * abort and reject handlers.
 */
void discovery_init_handlers(void){
    apdu_set_unconfirmed_handler(SERVICE_UNCONFIRMED_WHO_IS, handler_who_is);
    apdu_set_unconfirmed_handler(SERVICE_UNCONFIRMED_WHO_HAS, handler_who_has);
    apdu_set_unconfirmed_handler(SERVICE_UNCONFIRMED_I_AM, custom_handler_i_am_add);

    apdu_set_confirmed_handler(SERVICE_CONFIRMED_READ_PROPERTY, handler_read_property);
    apdu_set_confirmed_ack_handler(SERVICE_CONFIRMED_READ_PROPERTY, custom_handler_read_property_ack);


    apdu_set_confirmed_ack_handler(SERVICE_CONFIRMED_READ_PROP_MULTIPLE, custom_handler_read_property_multiple_ack);
    apdu_set_error_handler(SERVICE_CONFIRMED_READ_PROP_MULTIPLE, rp_error_handler);

    apdu_set_error_handler(SERVICE_CONFIRMED_READ_PROPERTY, rp_error_handler);
    apdu_set_abort_handler(rp_abort_handler);
    apdu_set_reject_handler(rp_reject_handler);
}

/**
 * @brief Request an immediate Who-Is broadcast.
 *
 * The request is rejected if the previous manual Who-Is was sent less than
 * MANUAL_WHOIS_MIN_INTERVAL_MS ago (anti-spam).
 *
 * @retval 0 The request has been submitted to the work queue.
 * @retval -EBUSY Called too soon after the previous request.
 */
int request_whois(void)
{
    int64_t now = k_uptime_get();

    if (now - last_manual_whois < MANUAL_WHOIS_MIN_INTERVAL_MS) {
        return -EBUSY;                 
    }
    last_manual_whois = now;
    k_work_submit_to_queue(&bacnet_wq, &whois_manual_work);
    return 0;
}

/**
 * @brief Request an asynchronous read of the Object_List of a device.
 *
 * Mark the read as pending, queue the device ID and submit the work item to
 * the BACnet work queue. The result is available through the device's
 * objects_read_state.
 *
 * @param device_id BACnet device instance to read.
 *
 * @retval 0 The request has been queued.
 * @retval -ENODEV The device is not in the table.
 * @retval -EHOSTUNREACH The device is offline.
 * @retval -EBUSY A read is already pending for this device.
 * @retval -ENOSPC The request queue is full.
 */
int request_read_objects(uint32_t device_id)
{
    int ret = 0;
    
    k_mutex_lock(&devices_lock, K_FOREVER);
    BAC_DEV *d = NULL ;
    ret = get_device_from_device_id(device_id , &d);
    if (ret < 0) ;
    else if (d->objects_read_state == READ_PENDING) ret = -EBUSY;
    else {
        d->objects_read_state = READ_PENDING;
        if (k_msgq_put(&read_q, &device_id, K_NO_WAIT) != 0) {
            d->objects_read_state = READ_IDLE;
            ret = -ENOSPC;
        }
    }
    k_mutex_unlock(&devices_lock);

    if (ret == 0) {
        k_work_submit_to_queue(&bacnet_wq, &read_work);
    }
    return ret;
}

/**
 * @brief Copy a device entry from the table, searching by device ID.
 *
 * @param device_id BACnet device instance to look for.
 * @param out copy of the device entry.
 *
 * @retval true The device was found and copied.
 * @retval false The device is not in the table.
 */
bool device_copy_from_device_id(uint32_t device_id, BAC_DEV *out)
{
    bool found = false;

    k_mutex_lock(&devices_lock, K_FOREVER);
    for (int i = 0; i < MAX_DEVICES; i++) {
        if (devices[i].used && devices[i].device_id == device_id) {
            *out = devices[i];   
            found = true;
            break;
        }
    }
    k_mutex_unlock(&devices_lock);

    return found;
}

/**
 * @brief Copy a device entry from the table, searching by position.
 *
 * The index counts only the used entries, not the empty slots.
 *
 * @param index Position among the used entries (0 = first used entry).
 * @param out Copy of the device entry.
 *
 * @retval true The entry was found and copied.
 * @retval false The index is out of range.
 */
bool device_copy_from_index(uint8_t index, BAC_DEV *out)
{
    bool found = false;
    uint8_t count = 0;
    k_mutex_lock(&devices_lock, K_FOREVER);
    for (int i = 0; i < MAX_DEVICES; i++) {
        if (devices[i].used && index == count) {
            *out = devices[i];   
            found = true;
            break;
        }else if (devices[i].used){
            count ++;
        }
    }
    k_mutex_unlock(&devices_lock);

    return found;
}

// ================================= WORK TASK AND QUEUE =================================

/**
 * @brief Work handler: read the Object_List of the queued devices.
 *
 * Empty the read queue and, for each device, read its Object_List, then the
 * Object_Name and Present_Value of each object (one RPM per object, stop at
 * the first failure). Then update objects_read_state (READ_DONE or
 * READ_ERROR) and read_err. After MISS_LIMIT consecutive timeouts, the
 * device is marked offline.
 *
 * @param work Work item (unused).
 */
static void update_objects_work_fn(struct k_work *work)
{
    uint32_t id;

    while (k_msgq_get(&read_q, &id, K_NO_WAIT) == 0) {
        BAC_DEV *device = NULL;
        BASIC_BAC_OBJ obj;
        BAC_SCHEDULE schedule;
        int ret = get_device_from_device_id(id, &device);
        if (ret < 0)
        {
            LOG_ERR("Cannot find device : %i", ret);
        }

        if (ret == 0) {  
            ret = update_objects_of_device(device);
            uint32_t schedule_count = get_schedule_count(device);
            uint32_t object_count = get_object_count(device);
            for (uint32_t i = 0; i < object_count && i < MAX_OBJECTS; i++) {
                copy_object_of_dev_by_index(device, i, &obj);

                int rc = read_rpm_sync(device, obj.info.type, obj.info.instance);
                if (rc < 0) {
                    LOG_ERR("RPM failed on object %u: %d", i, rc);
                    break;
                }
            }
            
            for (uint32_t i = 0; i < schedule_count && i < MAX_SCHEDULES; i++) {
                copy_schedule_of_dev_by_index(device, i, &schedule);

                int rc = read_rpm_sync(device, OBJECT_SCHEDULE, schedule.instance);
                if (rc < 0) {
                    LOG_ERR("RPM failed on object %u: %d", i, rc);
                    break;
                }
            }
        }
        
        k_mutex_lock(&devices_lock, K_FOREVER);
        if (device != NULL) {
            device->objects_read_state = (ret == 0) ? READ_DONE : READ_ERROR;
            device->read_err = ret;
            if (ret == -ETIMEDOUT && ++device->miss_count >= MISS_LIMIT) {
                device->online = false;
            }
        }
        k_mutex_unlock(&devices_lock);
    }
}

/**
 * @brief Delayable work handler: periodic Who-Is cycle.
 *
 * Step 1: clear the "seen" flags and send a Who-Is, then reschedule after
 * WHOIS_WINDOW_MS.
 * Step 2: devices that did not answer get their miss counter incremented,
 * go offline after MISS_LIMIT misses, and are purged after PURGE_AFTER_MS.
 * Then the next cycle is scheduled after WHOIS_PERIOD_MS.
 *
 * @param work Work item (unused).
 */
static void whois_work_fn(struct k_work *work)
{
    if (!whois_sent) {
        /* Étape 1 : on remet les marqueurs à zéro puis on envoie */
        k_mutex_lock(&devices_lock, K_FOREVER);
        for (int i = 0; i < MAX_DEVICES; i++) {
            devices[i].seen = false;
        }
        k_mutex_unlock(&devices_lock);

        LOG_DBG("Who-is sent");

        Send_WhoIs(-1, -1);
        whois_sent = true;
        k_work_reschedule_for_queue(&bacnet_wq, &whois_work, K_MSEC(WHOIS_WINDOW_MS));
        return;
    }
    
    /* Étape 2 : bilan après la fenêtre de réponse */
    int64_t now = k_uptime_get();

    k_mutex_lock(&devices_lock, K_FOREVER);
    for (int i = 0; i < MAX_DEVICES; i++) {
        BAC_DEV *d = &devices[i];

        if (!d->used || d->seen) {
            continue;
        }
        d->miss_count++;
        if (d->miss_count >= MISS_LIMIT && d->online) {
            d->online = false;
            LOG_WRN("Device %u offline", d->device_id);
        }
        if (!d->online && (now - d->last_seen) > PURGE_AFTER_MS) {
            d->used = false;              
        }
    }
    k_mutex_unlock(&devices_lock);

    whois_sent = false;
    k_work_reschedule_for_queue(&bacnet_wq, &whois_work, K_MSEC(WHOIS_PERIOD_MS - WHOIS_WINDOW_MS));
}

/**
 * @brief Work handler: send a manual Who-Is broadcast.
 *
 * @param work Work item (unused).
 */
static void whois_manual_work_fn(struct k_work *work)
{
    ARG_UNUSED(work);
    k_work_reschedule_for_queue(&bacnet_wq, &whois_work, K_NO_WAIT);
    LOG_DBG("Manual Who-Is sent");
}

/**
 * @brief Start the BACnet work queue and initialise the work items.
 *
 * Create the dedicated work queue thread (bacnet_wq) and initialise the
 * read, manual Who-Is and periodic Who-Is work items. The first periodic
 * Who-Is cycle is scheduled immediately.
 */
void bacnet_workqueue_init(void)
{
    const struct k_work_queue_config cfg = {
        .name = "bacnet_wq",
        .no_yield = false,
    };

    k_work_queue_init(&bacnet_wq);
    k_work_queue_start(&bacnet_wq, bacnet_wq_stack,
                       K_THREAD_STACK_SIZEOF(bacnet_wq_stack),
                       BACNET_WQ_PRIORITY, &cfg);

    k_work_init(&read_work, update_objects_work_fn);
    k_work_init(&whois_manual_work, whois_manual_work_fn);
    k_work_init_delayable(&whois_work, whois_work_fn);
    k_work_schedule_for_queue(&bacnet_wq, &whois_work, K_NO_WAIT);
}

/**
 * @brief Submit a work item to the BACnet work queue.
 *
 * Lets other modules (e.g. bacnet_client) run BACnet requests from the
 * bacnet_wq thread, the only thread that uses the BACnet stack.
 *
 * @param work Work item to submit.
 *
 * @return Result of k_work_submit_to_queue().
 */
int bacnet_wq_submit(struct k_work *work)
{
    return k_work_submit_to_queue(&bacnet_wq, work);
}

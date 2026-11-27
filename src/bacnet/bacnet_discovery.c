#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <zephyr/kernel.h>
#include <errno.h>
/* BACnet Stack defines*/
#include "bacnet/bacdef.h"
/* BACnet Stack API */
#include "bacnet/bacdcode.h"
#include "bacnet/iam.h"
#include "bacnet/basic/binding/address.h"
#include "bacnet/basic/services.h"
#include "bacnet/basic/tsm/tsm.h"
#include "bacnet/basic/services.h"

#include "bacnet/bacnet_discovery.h"

#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(bacnet_discovery);

// ========== DEVICE STORAGE ========== 
static BAC_DEV devices[MAX_DEVICES];
static K_MUTEX_DEFINE(devices_lock);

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
static volatile int rp_result;        /* 0 = ok, <0 = erreur */
static volatile uint32_t rp_count;    /* résultat de l'index 0 */
static volatile uint8_t rp_invoke;    /* invoke ID attendu */
static BAC_DEV *volatile rp_dev;


static void update_device_array(uint32_t device_id, const BACNET_ADDRESS *addr, uint16_t max_apdu);

// ================================= BACNET HANDLERS =================================

/** Custom handler for I-Am responses.
 * Will add the responder to our cache, or update its binding.
 * @ingroup DMDDB
 * @param service_request [in] The received message to be handled.
 * @param service_len [in] Length of the service_request message.
 * @param src [in] The BACNET_ADDRESS of the message's source.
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
    LOG_INF("Received I-Am Request");

    if (len != -1) {
        LOG_INF("From %lu, MAC = %d.%d.%d.%d.%d.%d",(unsigned long)device_id, src->mac[0], src->mac[1], src->mac[2],src->mac[3], src->mac[4], src->mac[5]);
        address_add(device_id, max_apdu, src);
        update_device_array(device_id, src, max_apdu);
    } else {
        LOG_ERR("Unable to decode I-AM request.");
    }

    return;
}

/** Handler for a ReadProperty ACK.
 * @ingroup DSRP
 * Doesn't actually do anything, except, for debugging, to
 * print out the ACK message.
 *
 * @param service_request [in] The contents of the service request.
 * @param service_len [in] The length of the service_request.
 * @param src [in] BACNET_ADDRESS of the source of the message
 * @param service_data [in] The BACNET_CONFIRMED_SERVICE_DATA information
 *                          decoded from the APDU header of this message.
 */
static void custom_handler_read_property_ack(uint8_t *service_request, uint16_t service_len, BACNET_ADDRESS *src, BACNET_CONFIRMED_SERVICE_ACK_DATA *service_data)
{
    ARG_UNUSED(src);
    BACNET_READ_PROPERTY_DATA data;
    BACNET_APPLICATION_DATA_VALUE value;

    int len = rp_ack_decode_service_request(service_request, service_len, &data);

    if (service_data->invoke_id == rp_invoke) {
        int result = -EBADMSG;

        if (len > 0) {
            int vlen = bacapp_decode_known_array_property(data.application_data, data.application_data_len, &value , data.object_type, data.object_property, data.array_index);

            if (vlen > 0) {
                if (data.array_index == 0 && value.tag == BACNET_APPLICATION_TAG_UNSIGNED_INT) {
                    /* index 0 : nombre d'objets */
                    rp_count = value.type.Unsigned_Int;
                    rp_dev->object_count = value.type.Unsigned_Int;
                    result = 0;
                } else if (data.array_index >= 1 && value.tag == BACNET_APPLICATION_TAG_OBJECT_ID &&
                           rp_dev != NULL && data.array_index <= MAX_OBJECTS) {
                    /* index 1..N : un objet de la liste */
                    rp_dev->objects[data.array_index - 1].type =
                        value.type.Object_Id.type;
                    rp_dev->objects[data.array_index - 1].instance =
                        value.type.Object_Id.instance;
                    result = 0;
                }
            }
        }
        rp_result = result;
        k_sem_give(&rp_done);   /* en dernier, une fois tout stocké */
    }

    if (len > 0) {
        rp_ack_print_data(&data);
    }
    tsm_free_invoke_id(service_data->invoke_id);
}

static void rp_error_handler(BACNET_ADDRESS *src, uint8_t invoke_id, BACNET_ERROR_CLASS error_class, BACNET_ERROR_CODE error_code)
{
    ARG_UNUSED(src);
    printk("RP error: class %d code %d (invoke %u)\n", error_class, error_code, invoke_id);
    tsm_free_invoke_id(invoke_id);
}

static void rp_abort_handler(BACNET_ADDRESS *src, uint8_t invoke_id, uint8_t abort_reason, bool server)
{
    ARG_UNUSED(src);
    ARG_UNUSED(server);
    printk("RP abort: reason %u (invoke %u)\n", abort_reason, invoke_id);
    tsm_free_invoke_id(invoke_id);
}

static void rp_reject_handler(BACNET_ADDRESS *src, uint8_t invoke_id, uint8_t reject_reason)
{
    ARG_UNUSED(src);
    printk("RP reject: reason %u (invoke %u)\n", reject_reason, invoke_id);
    tsm_free_invoke_id(invoke_id);
}


// ================================= DISCOVERY FUNCTIONS =================================

static int get_device_from_device_id(uint32_t device_id, BAC_DEV **dev)
{
    int ret = -ENODEV;

    k_mutex_lock(&devices_lock, K_FOREVER);
    for (size_t i = 0; i < MAX_DEVICES; i++) {
        if (!devices[i].used || devices[i].device_id != device_id) {
            continue;
        }
        if (devices[i].online) {
            *dev = &devices[i];      /* copie sous verrou */
            ret = 0;
        } else {
            ret = -EHOSTUNREACH;
        }
        break;
    }
    k_mutex_unlock(&devices_lock);

    return ret;
}

static int read_prop_sync(BAC_DEV *dev, uint32_t index)
{
    k_sem_reset(&rp_done);
    rp_result = -ETIMEDOUT;
    
    k_mutex_lock(&devices_lock, K_FOREVER);
    rp_dev = dev;
    uint8_t id = Send_Read_Property_Request_Address(&dev->bac_addr,
            dev->max_apdu, OBJECT_DEVICE, dev->device_id,
            PROP_OBJECT_LIST, index);
    k_mutex_unlock(&devices_lock);
    if (id == 0) {
        return -ENOMEM;           /* pas de TSM dispo ou max_apdu invalide */
    }
    rp_invoke = id;

    if (k_sem_take(&rp_done, K_MSEC(RP_WINDOW_MS)) != 0) {
        tsm_free_invoke_id(id);   /* libère la transaction */
        return -ETIMEDOUT;
    }
    return rp_result;
}

static int update_objects_of_device(BAC_DEV *dev)
{
    int ret = read_prop_sync(dev, 0);            /* nombre d'objets */
    if (ret < 0) return ret;

    uint32_t n = rp_count;
    for (uint32_t i = 1; i <= n; i++) {
        ret = read_prop_sync(dev, i);
        if (ret < 0) {
            
            k_mutex_lock(&devices_lock, K_FOREVER);
            LOG_ERR("dev %u idx %u err %d", dev->device_id, i, ret);
            k_mutex_unlock(&devices_lock);
            break;                               /* ne bloque pas les autres */
        }
    }
    return ret;
}

static void update_device_array(uint32_t device_id, const BACNET_ADDRESS *addr, uint16_t max_apdu)
{
    BAC_DEV *free_slot = NULL;

    k_mutex_lock(&devices_lock, K_FOREVER);

    for (int i = 0; i < MAX_DEVICES; i++) {
        BAC_DEV *d = &devices[i];

        if (d->used && d->device_id == device_id) {
            d->bac_addr = *addr;               /* l'IP peut avoir changé */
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

void discovery_init_handlers(void){
    apdu_set_unconfirmed_handler(SERVICE_UNCONFIRMED_WHO_IS, handler_who_is);
    apdu_set_unconfirmed_handler(SERVICE_UNCONFIRMED_WHO_HAS, handler_who_has);
    apdu_set_unconfirmed_handler(SERVICE_UNCONFIRMED_I_AM, custom_handler_i_am_add);

    apdu_set_confirmed_handler(SERVICE_CONFIRMED_READ_PROPERTY, handler_read_property);
    apdu_set_confirmed_ack_handler(SERVICE_CONFIRMED_READ_PROPERTY, custom_handler_read_property_ack);

    apdu_set_error_handler(SERVICE_CONFIRMED_READ_PROPERTY, rp_error_handler);
    apdu_set_abort_handler(rp_abort_handler);
    apdu_set_reject_handler(rp_reject_handler);

    apdu_set_confirmed_handler(SERVICE_CONFIRMED_READ_PROP_MULTIPLE, handler_read_property_multiple);
}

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

int request_whois(void)
{
    int64_t now = k_uptime_get();

    if (now - last_manual_whois < MANUAL_WHOIS_MIN_INTERVAL_MS) {
        return -EBUSY;                 /* anti-spam */
    }
    last_manual_whois = now;
    k_work_submit_to_queue(&bacnet_wq, &whois_manual_work);
    return 0;
}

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

static void update_objects_work_fn(struct k_work *work)
{
    uint32_t id;

    while (k_msgq_get(&read_q, &id, K_NO_WAIT) == 0) {
        BAC_DEV *dev; 
        int ret = get_device_from_device_id(id, &dev);
        if (ret < 0)
        {
            LOG_ERR("Cannot find device : %i", ret);
        }

        if (ret == 0) {  
            ret = update_objects_of_device(dev);  
        }
        
        k_mutex_lock(&devices_lock, K_FOREVER);
        if (dev != NULL) {
            dev->objects_read_state = (ret == 0) ? READ_DONE : READ_ERROR;
            dev->read_err = ret;
            if (ret == -ETIMEDOUT && ++dev->miss_count >= MISS_LIMIT) {
                dev->online = false;
            }
        }
        k_mutex_unlock(&devices_lock);
    }
}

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

static void whois_manual_work_fn(struct k_work *work)
{
    ARG_UNUSED(work);
    Send_WhoIs(-1, -1);
    LOG_INF("Manual Who-Is sent");
}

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
}

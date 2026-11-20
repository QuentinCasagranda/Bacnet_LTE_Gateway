#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <zephyr/kernel.h>
/* BACnet Stack defines*/
#include "bacnet/bacdef.h"
/* BACnet Stack API */
#include "bacnet/bacdcode.h"
#include "bacnet/iam.h"
#include "bacnet/basic/binding/address.h"
#include "bacnet/basic/services.h"
#include "bacnet/basic/tsm/tsm.h"
#include "bacnet_discovery.h"
#include "bacnet/basic/services.h"

#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(bacnet_discovery, LOG_LEVEL_DBG);


/** Custom handler for I-Am responses.
 * Will add the responder to our cache, or update its binding.
 * @ingroup DMDDB
 * @param service_request [in] The received message to be handled.
 * @param service_len [in] Length of the service_request message.
 * @param src [in] The BACNET_ADDRESS of the message's source.
 */
void custom_handler_i_am_add(uint8_t *service_request, uint16_t service_len, BACNET_ADDRESS *src){
    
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
        unsigned count = address_count();
        LOG_INF("%u address stored", count);
        
    } else {
        fprintf(stderr, ", but unable to decode it.\n");
    }

    return;

}

void send_nolimit_whois(void){
    Send_WhoIs(-1,-1);
}

unsigned get_devices_count(void){
    return address_count();
}

int get_network_devices(unsigned int index, DISC_DEV *device){

    if (address_get_by_index(index, &device->device_id, &device->max_apdu, &device->bac_addr))
    {
        return 0;
    }else{
        return -ENXIO;
    }
}

void discovery_init_handlers(void){
    apdu_set_unconfirmed_handler(SERVICE_UNCONFIRMED_WHO_IS, handler_who_is);
    apdu_set_unconfirmed_handler(SERVICE_UNCONFIRMED_WHO_HAS, handler_who_has);
    apdu_set_unconfirmed_handler(SERVICE_UNCONFIRMED_I_AM, custom_handler_i_am_add);
}
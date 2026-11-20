#ifndef _BACNET_DISCOVERY_H_
#define _BACNET_DISCOVERY_H_
/* BACnet Stack defines*/
#include "bacnet/bacdef.h"

typedef struct bacnet_discovered_device
{
    uint32_t device_id;
    unsigned max_apdu;
    BACNET_ADDRESS bac_addr;
    
}DISC_DEV;

void custom_handler_i_am_add(uint8_t *service_request, uint16_t service_len, BACNET_ADDRESS *src);
void discovery_init_handlers(void);
unsigned get_devices_count(void);
int get_network_devices(unsigned int index, DISC_DEV *device);
void send_nolimit_whois(void);
#endif
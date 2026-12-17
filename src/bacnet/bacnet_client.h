#ifndef _BACNET_CLIENT_H_
#define _BACNET_CLIENT_H_

#include <stdbool.h>
#include <stdint.h>
/* BACnet Stack defines*/
#include "bacnet/bacdef.h"
#include "bacnet/bacnet_discovery.h"

/** Lowest WriteProperty priority (used when none is given). */
#define WRITE_PV_DEFAULT_PRIORITY 16

/** WriteProperty request on a Present_Value, queued for the BACnet work queue. */
struct write_pv_req {
    uint32_t device_id;
    BACNET_OBJECT_ID obj_id;
    uint8_t tag;              /* BACNET_APPLICATION_TAG_REAL / ENUMERATED / UNSIGNED_INT / BOOLEAN */
    union {
        float real;
        uint32_t uint;        /* ENUMERATED and UNSIGNED_INT */
        bool boolean;
    } value;
    uint8_t priority;         /* 1..16 */
};

int write_device_object_present_value(BAC_DEV *device, BACNET_OBJECT_ID obj_id, void *value,
                                      uint8_t value_tag, uint8_t priority, uint32_t array_index);

int request_write_present_value(const struct write_pv_req *req);

void client_init_handlers(void);
#endif

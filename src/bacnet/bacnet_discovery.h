#ifndef _BACNET_DISCOVERY_H_
#define _BACNET_DISCOVERY_H_
#include <zephyr/kernel.h>
/* BACnet Stack defines*/
#include "bacnet/bacdef.h"

#define MAX_OBJECTS     64
#define MAX_SCHEDULES   10
#define MAX_TV_PER_DAY  8
#define MAX_DEVICES     10
#define OBJ_NAME_LEN    32

#define RP_NO_INVOKE 0

#define BACNET_WQ_STACK_SIZE 12288
#define BACNET_WQ_PRIORITY   5

#define RP_WINDOW_MS 3000

#define WHOIS_PERIOD_MS   (10 * 60 * 1000)
#define WHOIS_WINDOW_MS    5000   /* délai laissé aux I-Am */
#define MANUAL_WHOIS_MIN_INTERVAL_MS 10000
#define MISS_LIMIT             2  /* cycles ratés avant offline */
#define PURGE_AFTER_MS    (60 * 60 * 1000)

BUILD_ASSERT(WHOIS_PERIOD_MS > WHOIS_WINDOW_MS,
             "WHOIS_PERIOD_MS must be greater than WHOIS_WINDOW_MS");

enum read_state { READ_IDLE, READ_PENDING, READ_DONE, READ_ERROR };

typedef struct {
    uint8_t hour, minute;
    uint8_t tag;
    union { 
        float real; 
        uint32_t uint; 
        bool boolean; 
        int32_t signed_int;
    } value;
} SCHED_TV;                    

typedef struct {
    uint32_t instance;
    char name[OBJ_NAME_LEN];
    uint8_t tv_count[7];
    SCHED_TV tv[7][MAX_TV_PER_DAY];
    bool truncated;
} BAC_SCHEDULE;  // ~750 octets


typedef struct bacnet_object {
    BACNET_OBJECT_ID info;
    char name[OBJ_NAME_LEN];      
    union {
        float real;               /* analog objects */
        uint32_t uint;            /* binary / multi-state (enumerated) */
    } value;
    uint8_t value_tag;            /* BACNET_APPLICATION_TAG_* of value,
                                   * BACNET_APPLICATION_TAG_NULL = no value yet */
} BASIC_BAC_OBJ;

typedef struct bacnet_device
{
    uint32_t device_id;
    unsigned max_apdu;
    bool seen;            /* a répondu pendant le cycle en cours */
    uint8_t miss_count;   /* cycles consécutifs sans I-Am */
    BACNET_ADDRESS bac_addr;
    uint32_t object_count;
    uint32_t schedule_count;
    int64_t last_seen;
    bool online;
    bool used;
    enum read_state objects_read_state;
    int read_err;
}BAC_DEV;


void discovery_init_handlers(void);

int get_objects_from_device(BAC_DEV *dev);

int copy_object_of_dev_by_index(BAC_DEV *dev, uint32_t index, BASIC_BAC_OBJ *object);

int copy_schedule_of_dev_by_index(BAC_DEV *dev, uint32_t index, BAC_SCHEDULE *schedule);

bool copy_object_of_dev(BAC_DEV *dev, BACNET_OBJECT_ID obj_id, BASIC_BAC_OBJ *object);

bool copy_schedule_of_dev(BAC_DEV *dev, uint32_t instance, BAC_SCHEDULE *schedule);

int request_read_objects(uint32_t device_id);

bool device_copy_from_device_id(uint32_t device_id, BAC_DEV *out);

int get_device_from_device_id(uint32_t device_id, BAC_DEV **dev);

bool device_copy_from_index(uint8_t index, BAC_DEV *out);

uint8_t get_devices_count(void);

uint32_t get_object_count(BAC_DEV *dev);

uint32_t get_schedule_count(BAC_DEV *dev);

int request_whois(void);

void bacnet_workqueue_init(void);

int bacnet_wq_submit(struct k_work *work);
#endif
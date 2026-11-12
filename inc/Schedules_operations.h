#ifndef _SCHEDULES_OPERATIONS_H_
#define _SCHEDULES_OPERATIONS_H_

#include "bacnet/basic/object/schedule.h"
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>


int schedule_add_weekly_event(BACNET_TIME start_time, BACNET_TIME end_time, BACNET_PRIMITIVE_DATA_VALUE data_value, unsigned weekday, uint32_t sched_inst);
int Schedule_link_to_object_property(uint32_t schedule_instance, uint32_t object_instance, BACNET_OBJECT_TYPE object_type, BACNET_PROPERTY_ID property_id);

#endif
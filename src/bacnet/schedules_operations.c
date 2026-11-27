#include <zephyr/kernel.h>
#include <stdint.h>
#include <stdlib.h>
#include <errno.h>
#include <stdbool.h>
#include "bacnet/basic/object/schedule.h"

#include "bacnet/schedules_operations.h"

static int Schedule_Weekly_Schedule_add(uint32_t object_instance, unsigned array_index, const BACNET_TIME_VALUE* entries);

/**
 * @brief Add an object property reference to a Schedule.
 *
 * Registers an object property that will be controlled by the specified
 * Schedule. The Schedule's Present_Value will be written to the property
 * during schedule evaluation.
 *
 * @param schedule_instance BACnet Schedule instance.
 * @param object_instance Instance of the controlled object.
 * @param object_type Type of the controlled object.
 * @param property_id Property controlled by the Schedule.
 *
 * @retval 0 The property was successfully linked.
 * @retval -EOVERFLOW No additional property references can be added.
 */
int Schedule_link_to_object_property(uint32_t schedule_instance, uint32_t object_instance, BACNET_OBJECT_TYPE object_type, BACNET_PROPERTY_ID property_id){
    
    const BACNET_DEVICE_OBJECT_PROPERTY_REFERENCE object ={
        .arrayIndex = BACNET_ARRAY_ALL,

        .objectIdentifier.type = object_type,
        .objectIdentifier.instance = object_instance,

        .propertyIdentifier = property_id,
    };


    if (!Schedule_List_Of_Object_Property_References_Add(schedule_instance, &object)){
        return -EOVERFLOW;
    }

    return 0;
}

/**
 * @brief Add a BACnet time-value transition to a Schedule.
 *
 * Adds a BACNET_TIME_VALUE entry to one of the daily schedules contained
 * in the Weekly_Schedule of the specified Schedule object.
 *
 * @param object_instance Schedule object instance.
 * @param array_index Weekly_Schedule array index (1..7).
 * @param entry Time-value transition to add.
 *
 * @retval 0 Transition successfully added.
 * @retval -EOVERFLOW No more entries can be added to the selected day.
 */
int Schedule_Weekly_Schedule_add(uint32_t object_instance, unsigned array_index, const BACNET_TIME_VALUE* entry){

    size_t entry_count;
    entry_count = Schedule_Weekly_Schedule_Time_Value_Count(object_instance, array_index);
    
    if (!Schedule_Weekly_Schedule_Time_Value_Set(object_instance, array_index, entry_count, entry)){
        return -EOVERFLOW;
    }

    return 0;
}

/**
 * @brief Add a time-based event to a Schedule.
 *
 * The event is defined by a start time, an end time and a value. When the
 * event becomes active, the Schedule's Present_Value is set to
 * @p data_value. At the end of the event the Schedule's Present_Value 
 * is set to its default value. The event is evaluated on the specified weekday.
 *
 * @param start_time Time at which the event becomes active.
 * @param end_time Time at which the event ends.
 * @param data_value Value associated with the event.
 * @param weekday Target weekday.
 * @param schedule_instance BACnet Schedule instance.
 *
 * @retval 0 Event successfully added.
 * @retval -EOVERFLOW No more schedule entries can be allocated.
 */
int schedule_add_weekly_event(BACNET_TIME start_time, BACNET_TIME end_time, BACNET_PRIMITIVE_DATA_VALUE data_value, unsigned weekday, uint32_t schedule_instance){

    int ret;

    BACNET_TIME_VALUE start_TV = {
        .Time = start_time,
        .Value = data_value,
    };
    BACNET_TIME_VALUE end_TV = {
        .Time = end_time,
        .Value.tag = BACNET_APPLICATION_TAG_NULL,

    };

    ret = Schedule_Weekly_Schedule_add(schedule_instance, weekday, &start_TV);
    if (ret < 0 ){
        return ret;
    }

    ret = Schedule_Weekly_Schedule_add(schedule_instance, weekday, &end_TV);
    if (ret < 0 ){
        return ret;
    }

    return 0;
}



#ifndef _ANALOG_OUTPUT_H_
#define _ANALOG_OUTPUT_H_

#include <zephyr/drivers/pwm.h>

struct analog_output_api {
    int (*update)(const struct device *dev);
    uint32_t (*get_bacid)(const struct device *dev);

};

struct analog_output_config {
    struct pwm_dt_spec output;
    uint32_t bacnet_inst;
    uint32_t id;
};

#endif
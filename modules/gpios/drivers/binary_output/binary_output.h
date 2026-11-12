#ifndef _BINARY_OUTPUT_H_
#define _BINARY_OUTPUT_H_

#include <zephyr/drivers/gpio.h>

struct binary_output_api {
    int (*update)(const struct device *dev);
    uint32_t (*get_bacid)(const struct device *dev);
};

struct binary_output_config {
    struct gpio_dt_spec output;
    uint32_t bacnet_inst;
    uint32_t id;
};

#endif
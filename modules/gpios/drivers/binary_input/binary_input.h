#ifndef _BINARY_INPUT_H_
#define _BINARY_INPUT_H_

#include <zephyr/drivers/gpio.h>

struct binary_input_api {
    int (*update)(const struct device *dev);
    uint32_t (*get_bacid)(const struct device *dev);

};

struct binary_input_config {
    struct gpio_dt_spec input;
    uint32_t bacnet_inst;
    uint32_t id;
};

#endif
// Compatible = custom,binaryOutput
#define DT_DRV_COMPAT custom_binary_input

#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>
#include "bacnet/basic/object/bi.h"

#include "binary_input.h"

LOG_MODULE_REGISTER(binary_input);

static int binary_input_init (const struct device *dev);
static uint32_t binary_input_get_object_instance(const struct device *dev);
static int binary_input_state_update(const struct device *dev);

/**
 * @brief Initialise the gpio.
 *
 * Set the gpio as an INPUT and create a BACnet object corresponding
 * to the gpio function.
 *
 * @param dev Pointer to a devicetree device node.
 *
 * @retval 0 The gpio has been correctly initialised.
 * @retval -ENODEV The gpio is not ready or can't be configured as INPUT.
 */
static int binary_input_init(const struct device *dev){

    int ret;

    const struct binary_input_config *cfg = (const struct binary_input_config *)dev->config ;

    const struct gpio_dt_spec *input = &cfg->input;

    LOG_INF("Initializing binary input (name: %s, instance ID: %u)\r\n", dev->name, cfg->id);

    if (!gpio_is_ready_dt(input))
    {
        LOG_ERR("GPIO is not ready\r\n");
        return -ENODEV;
    }
    
    ret = gpio_pin_configure_dt(input, GPIO_INPUT);
    if (ret < 0)
    {
        LOG_ERR("Cannot configure GPIO as input\r\n");
        return -ENODEV;
    }

    Binary_Input_Create(cfg->bacnet_inst);     
    
    return 0;
}

/**
 * @brief return the BACnet object linked to the gpio.
 *
 *
 * @param dev Pointer to a devicetree device node.
 *
 * @return the instance of the BACnet object.
 */
static uint32_t binary_input_get_object_instance(const struct device *dev){

    uint32_t ret;

    const struct binary_input_config *cfg = (const struct binary_input_config *)dev->config ;

    ret = cfg->bacnet_inst;

    return ret;
}

/**
 * @brief Update BACnet object from the gpio state.
 *
 * Read the value of the gpio to update the BACnet object PV.
 *
 * @param dev Pointer to a devicetree device node.
 *
 * @retval 0 The BACnetobject PV has been successfully updated.
 * @retval -1 Failed to update the BACnet object PV.
 * @retval Returns from gpio_pin_get_dt() :
 * @retval 1 If pin logical value is 1 / active.
 * @retval 0 If pin logical value is 0 / inactive.
 * @retval -EIO I/O error when accessing an external GPIO chip.
 * @retval -EWOULDBLOCK if operation would block.
 */
static int binary_input_state_update(const struct device *dev){

    int value;

    const struct binary_input_config *cfg = (const struct binary_input_config *)dev->config ;
    const struct gpio_dt_spec *input = &cfg->input;


    value = gpio_pin_get_dt(input);
    if (value < 0){
        LOG_ERR("Error (%d): failed to get the state of pin %d \r\n", value, input->pin);
        return value;
    }

    if(!Binary_Input_Present_Value_Set(cfg->bacnet_inst, value == 0 ? BINARY_INACTIVE : BINARY_ACTIVE))
    {
        LOG_ERR("Error: failed to update the present value of %s \r\n", Binary_Input_Name_ASCII(cfg->bacnet_inst));
        return -1;
    }

    return 0;

}


static struct binary_input_api binary_input_api_funcs = {
    .update = binary_input_state_update,
    .get_bacid = binary_input_get_object_instance,
};

#define BINARY_INPUT_DEFINE(inst)                                                                                                                                  \
                                                                                                                                                                    \
                                                                                                                                                                    \
    static const struct binary_input_config binary_input_config_##inst = {                                                                                        \
        .input = GPIO_DT_SPEC_GET (DT_PHANDLE(DT_INST(inst, custom_binary_input), pin), gpios),                                                                   \
        .bacnet_inst = (const uint32_t)DT_PROP(DT_INST(inst, custom_binary_input), bacnet_instance),                                                               \
        .id = inst,                                                                                                                                                 \
    };                                                                                                                                                              \
                                                                                                                                                                    \
    DEVICE_DT_INST_DEFINE(inst, binary_input_init, NULL, NULL, &binary_input_config_##inst, POST_KERNEL, CONFIG_GPIO_INIT_PRIORITY, &binary_input_api_funcs);    \

DT_INST_FOREACH_STATUS_OKAY(BINARY_INPUT_DEFINE);
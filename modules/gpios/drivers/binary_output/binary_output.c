// Compatible = custom,binaryOutput
#define DT_DRV_COMPAT custom_binary_output

#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>
#include "bacnet/basic/object/bo.h"

#include "binary_output.h"

LOG_MODULE_REGISTER(binary_output);

static int binary_output_init (const struct device *dev);
static uint32_t binary_output_get_object_instance(const struct device *dev);
static int binary_output_state_update(const struct device *dev);

/**
 * @brief Initialise the gpio.
 *
 * Set the gpio as an OUTPUT and create a BACnet object corresponding
 * to the gpio function.
 *
 * @param dev Pointer to a devicetree device node.
 *
 * @retval 0 The gpio has been correctly initialised.
 * @retval -ENODEV The gpio is not ready or can't be configured as OUTPUT.
 */
static int binary_output_init(const struct device *dev){

    int ret;

    const struct binary_output_config *cfg = (const struct binary_output_config *)dev->config ;

    const struct gpio_dt_spec *output = &cfg->output;

    LOG_INF("Initializing binary output (name: %s, instance ID: %u)\r\n", dev->name, cfg->id);

    if (!gpio_is_ready_dt(output))
    {
        LOG_ERR("GPIO is not ready\r\n");
        return -ENODEV;
    }
    
    ret = gpio_pin_configure_dt(output, GPIO_OUTPUT);
    if (ret < 0)
    {
        LOG_ERR("Could not configure GPIO as output\r\n");
        return -ENODEV;
    }

    Binary_Output_Create(cfg->bacnet_inst);     
    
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
static uint32_t binary_output_get_object_instance(const struct device *dev){

    uint32_t ret;

    const struct binary_output_config *cfg = (const struct binary_output_config *)dev->config ;

    ret = cfg->bacnet_inst;

    return ret;
}

/**
 * @brief Update the gpio state from the linked BACnet object.
 *
 * Read the value of the BACnet object to update the gpio state.
 *
 * @param dev Pointer to a devicetree device node.
 *
 * @retval 0 The gpio has been successfully updated.
 * @retval -EINVAL Failed to update the BACnet object PV is null.
 */
static int binary_output_state_update(const struct device *dev){

    int ret;

    const struct binary_output_config *cfg = (const struct binary_output_config *)dev->config ;
    const struct gpio_dt_spec *output = &cfg->output;
    const BACNET_BINARY_PV value = Binary_Output_Present_Value(cfg->bacnet_inst);
    if (value == BINARY_NULL)
    {
        LOG_ERR("Error (%d): failed to update the state of pin %d (BV equal to NULL) \r\n", -EINVAL, output->pin);
        return -EINVAL;
    }
    

    ret = gpio_pin_set_dt(output, (int)value);
    if (ret < 0)
    {
        LOG_ERR("Error (%d): failed to set the pin %d to %s\r\n", ret, output->pin, value == 0 ? "LOW":"HIGH");
        return ret;
    }

    return 0;

}


static struct binary_output_api binary_output_api_funcs = {
    .update = binary_output_state_update,
    .get_bacid = binary_output_get_object_instance,
};

#define BINARY_OUTPUT_DEFINE(inst)                                                                                                                                  \
                                                                                                                                                                    \
                                                                                                                                                                    \
    static const struct binary_output_config binary_output_config_##inst = {                                                                                        \
        .output = GPIO_DT_SPEC_GET (DT_PHANDLE(DT_INST(inst, custom_binary_output), pin), gpios),                                                                   \
        .bacnet_inst = (const uint32_t)DT_PROP(DT_INST(inst, custom_binary_output), bacnet_instance),                                                               \
        .id = inst,                                                                                                                                                 \
    };                                                                                                                                                              \
                                                                                                                                                                    \
    DEVICE_DT_INST_DEFINE(inst, binary_output_init, NULL, NULL, &binary_output_config_##inst, POST_KERNEL, CONFIG_GPIO_INIT_PRIORITY, &binary_output_api_funcs);    \

DT_INST_FOREACH_STATUS_OKAY(BINARY_OUTPUT_DEFINE);
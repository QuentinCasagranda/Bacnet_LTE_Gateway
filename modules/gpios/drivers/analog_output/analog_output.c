// Compatible = custom,binaryOutput
#define DT_DRV_COMPAT custom_analog_output

#include <zephyr/kernel.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/logging/log.h>
#include "bacnet/basic/object/ao.h"

#include "analog_output.h"

LOG_MODULE_REGISTER(analog_output);

static int analog_output_init (const struct device *dev);
static uint32_t analog_output_get_object_instance(const struct device *dev);
static int analog_output_value_update(const struct device *dev);

/**
 * @brief Initialise the gpio.
 *
 * Create a BACnet object corresponding to the gpio function.
 *
 * @param dev Pointer to a devicetree device node.
 *
 * @retval 0 The gpio has been correctly initialised.
 * @retval -ENODEV The gpio is not ready.
 */
static int analog_output_init(const struct device *dev){

    const struct analog_output_config *cfg = (const struct analog_output_config *)dev->config ;

    const struct pwm_dt_spec *output = &cfg->output;

    LOG_INF("Initializing binary output (name: %s, instance ID: %u)\r\n", dev->name, cfg->id);

    if (!pwm_is_ready_dt(output))
    {
        LOG_ERR("PWM device is not ready\r\n");
        return -ENODEV;
    }

    Analog_Output_Create(cfg->bacnet_inst);     
    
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
static uint32_t analog_output_get_object_instance(const struct device *dev){

    uint32_t ret;

    const struct analog_output_config *cfg = (const struct analog_output_config *)dev->config ;

    ret = cfg->bacnet_inst;

    return ret;
}


/**
 * @brief Update the gpio state from the linked BACnet object.
 *
 * Read the value of the BACnet object to update the gpio state.
 * It works on a percentage so if the value is bigger than 100 
 * it will be seen as 100. And the BACnet object PV will be set to 100.
 *
 * @param dev Pointer to a devicetree device node.
 *
 * @retval 0 The gpio has been successfully updated.
 * @retval a value from pwm_set_dt().
 */
static int analog_output_value_update(const struct device *dev){

    int ret;

    const struct analog_output_config *cfg = (const struct analog_output_config *)dev->config ;
    const struct pwm_dt_spec *output = &cfg->output;
    uint32_t value = (uint32_t)Analog_Output_Present_Value(cfg->bacnet_inst);
    if (value > 100)
    {
        value = 100;
        if(!Analog_Output_Present_Value_Set(cfg->bacnet_inst, 100, 16)){
            LOG_ERR("Error: failed to update the present value of %s \r\n", Analog_Output_Name_ASCII(cfg->bacnet_inst));
        }
    }
    

    ret = pwm_set_dt(output, output->period, output->period * (value/(float)100));
    if (ret < 0)
    {
        LOG_ERR("Error (%d): failed to set the pwm of %s to %d percent\r\n", ret, dev->name, value);
        return ret;
    }

    return 0;

}


static struct analog_output_api analog_output_api_funcs = {
    .update = analog_output_value_update,
    .get_bacid = analog_output_get_object_instance,
};

#define ANALOG_OUTPUT_DEFINE(inst)                                                                                                                                  \
                                                                                                                                                                    \
                                                                                                                                                                    \
    static const struct analog_output_config analog_output_config_##inst = {                                                                                        \
        .output = PWM_DT_SPEC_GET(DT_INST(inst, custom_analog_output)),                                                                                             \
        .bacnet_inst = (const uint32_t)DT_PROP(DT_INST(inst, custom_analog_output), bacnet_instance),                                                               \
        .id = inst,                                                                                                                                                 \
    };                                                                                                                                                              \
                                                                                                                                                                    \
    DEVICE_DT_INST_DEFINE(inst, analog_output_init, NULL, NULL, &analog_output_config_##inst, POST_KERNEL, CONFIG_PWM_INIT_PRIORITY, &analog_output_api_funcs);    \

DT_INST_FOREACH_STATUS_OKAY(ANALOG_OUTPUT_DEFINE);
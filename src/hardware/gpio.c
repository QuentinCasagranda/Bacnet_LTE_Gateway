#include <stdio.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/drivers/gpio.h>
#include "hardware/gpios.h"
#ifdef CONFIG_CUSTOM_ANALOG_OUTPUT
#include "analog_output.h"
#endif
#ifdef CONFIG_CUSTOM_BINARY_OUTPUT
#include "binary_output.h"
#endif
#ifdef CONFIG_CUSTOM_BINARY_INPUT
#include "binary_input.h"
#endif


#ifdef CONFIG_CUSTOM_BINARY_OUTPUT
const struct device *bo_0 = DEVICE_DT_GET(LED_RED_NODE);
const struct binary_output_api *bo_0_api = NULL;
#endif

#ifdef CONFIG_CUSTOM_BINARY_OUTPUT
const struct device *btn_0 = DEVICE_DT_GET(BTN_0_NODE);
const struct binary_output_api *btn_0_api = NULL;
#endif

#ifdef CONFIG_CUSTOM_ANALOG_OUTPUT
const struct device *ao_0 = DEVICE_DT_GET(LED_BLUE_NODE);
const struct device *ao_1 = DEVICE_DT_GET(LED_YELLOW_NODE);
const struct analog_output_api *ao_0_api = NULL;
const struct analog_output_api *ao_1_api = NULL;
#endif

/**
 * @brief Initialise the gpios from the .
 *
 * Read the value of the BACnet object to update the gpio state.
 *
 * @param dev Pointer to a devicetree device node.
 *
 * @retval 0 The gpio has been successfully updated.
 * @retval -EINVAL Failed to update the BACnet object PV is null.
 */
int gpio_init(void)
{   
    #ifdef CONFIG_CUSTOM_BINARY_OUTPUT
    if (!device_is_ready(bo_0))
    {
        printk("error");
    }
    bo_0_api = (const struct binary_output_api *)bo_0->api;
    #endif

    #ifdef CONFIG_CUSTOM_BINARY_OUTPUT
    if (!device_is_ready(btn_0))
    {
        printk("error");
    }
    btn_0_api = (const struct binary_output_api *)btn_0->api;
    #endif

    #ifdef CONFIG_CUSTOM_ANALOG_OUTPUT
    if (!device_is_ready(ao_0))
    {
        printk("error");
    }
    if (!device_is_ready(ao_1))
    {
        printk("error");
    }
    ao_0_api = (const struct analog_output_api *)ao_0->api;
    ao_1_api = (const struct analog_output_api *)ao_1->api;
    #endif
    
    return 0;
}

SYS_INIT(gpio_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
#ifndef _GPIOS_H_
#define _GPIOS_H_

#define MAX_BINDINGS 32

// Alias defines
#define LED_RED_NODE DT_ALIAS(led_red)
#define LED_BLUE_NODE DT_ALIAS(led_blue)
#define LED_YELLOW_NODE DT_ALIAS(led_yellow)
#define BTN_0_NODE DT_ALIAS(button_0)


//
#ifdef CONFIG_CUSTOM_BINARY_OUTPUT
extern const struct device *bo_0;
extern const struct binary_output_api *bo_0_api;
#endif

#ifdef CONFIG_CUSTOM_ANALOG_OUTPUT
extern const struct device *ao_0;
extern const struct device *ao_1;
extern const struct analog_output_api *ao_0_api;
extern const struct analog_output_api *ao_1_api;
#endif

#ifdef CONFIG_CUSTOM_BINARY_INPUT
extern const struct device *btn_0;
extern const struct binary_output_api *btn_0_api;
#endif


#endif
#include <zephyr/kernel.h>
#include "app/thread.h"
#include "network/wifi.h"
#include "network/modem.h"
#include "hardware/gpios.h"
#include "network/http_server.h"
#include "bacnet/bacnet_client.h"
#include "bacnet/bacnet_discovery.h"
#ifdef CONFIG_CUSTOM_ANALOG_OUTPUT
#include "analog_output.h"
#endif
#ifdef CONFIG_CUSTOM_BINARY_OUTPUT
#include "binary_output.h"
#endif
#ifdef CONFIG_CUSTOM_BINARY_INPUT
#include "binary_input.h"
#endif


#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(threads, LOG_LEVEL_DBG);

// Threads creation
K_THREAD_DEFINE(wifi_thread, WIFI_STACK_SIZE, wifi_task, NULL, NULL, NULL, 8, 0, 0);
// K_THREAD_DEFINE(modem_thread, MODEM_STACK_SIZE, modem_task, NULL, NULL, NULL, 8, 0, 0);
K_THREAD_DEFINE(bacnet_server_thread, BACNET_SERVER_STACK_SIZE, bacnet_server_thread_fn, NULL, NULL, NULL, 8, 0, 0);
K_THREAD_DEFINE(bacnet_device_thread, BACNET_DEVICE_STACK_SIZE, bacnet_device_thread_fn, NULL, NULL, NULL, 8, 0, 0);
K_THREAD_DEFINE(http_thread, HTTP_STACK_SIZE, http_server_task, NULL, NULL, NULL, 8, 0, 0);


void bacnet_server_thread_fn (void *p1, void *p2, void *p3){
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);
    
    int ret;

    while (true){
       k_msleep(500);
       #ifdef CONFIG_CUSTOM_BINARY_OUTPUT
       ret = bo_0_api->update(bo_0);
       if (ret > 0)
       {
            printk("error");
       }
       #endif
       #ifdef CONFIG_CUSTOM_BINARY_OUTPUT
       ret = btn_0_api->update(btn_0);
       if (ret > 0)
       {
            printk("error");
       }
       #endif
       #ifdef CONFIG_CUSTOM_ANALOG_OUTPUT
       ret = ao_0_api->update(ao_0);
       if (ret > 0)
       {
            printk("error");
       }
       ret = ao_1_api->update(ao_1);
       if (ret > 0)
       {
            printk("error");
       }
       #endif
    }
}

void bacnet_device_thread_fn (void *p1, void *p2, void *p3){
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    discovery_init_handlers();
    client_init_handlers();
    while (!wifi_connected) k_sleep(K_SECONDS(1));
    k_sleep(K_SECONDS(3));
    bacnet_workqueue_init();

    while (true){
        k_sleep(K_FOREVER);
    }
}


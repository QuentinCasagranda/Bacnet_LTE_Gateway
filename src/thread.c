#include <zephyr/kernel.h>
#include "thread.h"
#include "wifi.h"
#include "gpios.h"
#ifdef CONFIG_CUSTOM_ANALOG_OUTPUT
#include "analog_output.h"
#endif
#ifdef CONFIG_CUSTOM_BINARY_OUTPUT
#include "binary_output.h"
#endif
#ifdef CONFIG_CUSTOM_BINARY_INPUT
#include "binary_input.h"
#endif

// Threads creation
K_THREAD_DEFINE(wifi_thread, WIFI_STACK_SIZE, wifi_thread_fn, NULL, NULL, NULL, 8, 0, 0);
K_THREAD_DEFINE(bacnet_thread, BACNET_STACK_SIZE, bacnet_thread_fn, NULL, NULL, NULL, 8, 0, 0);


// Threads functions
static void wifi_thread_fn (void *p1, void *p2, void *p3){
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    wifi_cb_iface_init();
    k_sleep(K_SECONDS(5));
    
    while (true){
        if (!connected_to_wifi){

            wifi_connect();
            while (trying_to_connect_to_wifi) k_msleep(500);

        }else{ k_msleep(10000); }
    }
    
    

}


static void bacnet_thread_fn (void *p1, void *p2, void *p3){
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

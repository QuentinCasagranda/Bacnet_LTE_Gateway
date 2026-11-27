#include <zephyr/kernel.h>
#include "app/thread.h"
#include "network/wifi.h"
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
K_THREAD_DEFINE(wifi_thread, WIFI_STACK_SIZE, wifi_thread_fn, NULL, NULL, NULL, 8, 0, 0);
// K_THREAD_DEFINE(bacnet_server_thread, BACNET_SERVER_STACK_SIZE, bacnet_server_thread_fn, NULL, NULL, NULL, 8, 0, 0);
K_THREAD_DEFINE(bacnet_device_thread, BACNET_DEVICE_STACK_SIZE, bacnet_device_thread_fn, NULL, NULL, NULL, 8, 0, 0);
K_THREAD_DEFINE(http_thread, HTTP_STACK_SIZE, http_thread_fn, NULL, NULL, NULL, 8, 0, 0);


// Threads functions
void wifi_thread_fn (void *p1, void *p2, void *p3){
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
    while (!connected_to_wifi) k_sleep(K_SECONDS(1));
    k_sleep(K_SECONDS(3));
    bacnet_workqueue_init();

    while (true){
        k_sleep(K_FOREVER);
    }
}

void http_thread_fn (void *p1, void *p2, void *p3){
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);
    bool server_status = 0, old_server_status = 0; // 1 = server running, 0 = server stopped
    int ret;
 
    while (true){
        k_sleep(K_SECONDS(1));
        //   Check network status
        if (connected_to_wifi)
        {
            server_status = 1;
        }else
        {
            server_status = 0;
        }
        
        // Start or Stop the http server folowing the network status
        if (server_status != old_server_status)
        {
            old_server_status = server_status;
            if(!server_status)
            {
                ret = web_server_stop();
                LOG_INF("Web server stoped, error %d", ret);
                if (ret < 0){
                    LOG_ERR("Failed to stop web server, error %d", ret);
                }
            }else
            {
                ret = web_server_start();
                LOG_INF("Web server started, error %d", ret);
                if (ret < 0){
                    LOG_ERR("Failed to start web server, error %d", ret);
                }
            }   
        }

    }
}
#include <zephyr/kernel.h>
#include "app/thread.h"
#include "network/wifi.h"
#include "network/modem.h"
#include "network/http_server.h"
#include "network/ethernet.h"
#include "bacnet/bacnet_server.h"
#include "bacnet/bacnet_client.h"
#include "bacnet/bacnet_discovery.h"
#include "rtc/rtc_driver.h"


#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(threads, CONFIG_THREAD_LOG_LEVEL);

/* Le reseau est disponible des que le Wi-Fi OU l'Ethernet est connecte */
static inline bool network_available(void){
    return wifi_connected || ethernet_connected;
}

// Threads creation
K_THREAD_DEFINE(wifi_thread, WIFI_STACK_SIZE, wifi_task, NULL, NULL, NULL, 8, 0, 0);
K_THREAD_DEFINE(ethernet_thread, ETHERNET_STACK_SIZE, ethernet_task, NULL, NULL, NULL, 8, 0, 0);
K_THREAD_DEFINE(modem_thread, MODEM_STACK_SIZE, modem_task, NULL, NULL, NULL, 8, 0, 0);
K_THREAD_DEFINE(bacnet_server_thread, BACNET_SERVER_STACK_SIZE, bacnet_server_task, NULL, NULL, NULL, 8, 0, 0);
K_THREAD_DEFINE(bacnet_device_thread, BACNET_DEVICE_STACK_SIZE, bacnet_device_thread_fn, NULL, NULL, NULL, 8, 0, 0);
K_THREAD_DEFINE(http_thread, HTTP_STACK_SIZE, http_server_task, NULL, NULL, NULL, 8, 0, 0);
K_THREAD_DEFINE(rtc_sync_thread, RTC_SYNC_STACK_SIZE, rtc_sync_task, NULL, NULL, NULL, 10, 0, 0);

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


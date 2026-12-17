#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/logging/log.h>
#include "modem.h"
#include "link_ppp.h"

LOG_MODULE_REGISTER(PPP_LINK, LOG_LEVEL_INF);

static struct net_if *ppp_iface;
static struct net_mgmt_event_callback ppp_event_cb;
K_SEM_DEFINE(ppp_ip_sem, 0, 1);

/* PPP network events */
static void ppp_event_handler(struct net_mgmt_event_callback *cb,
                              uint64_t event,
                              struct net_if *iface)
{
    if (iface != ppp_iface) {
        return;
    }

    switch (event) {

    case NET_EVENT_IF_UP:
        LOG_INF("PPP interface is UP");
        break;

    case NET_EVENT_IF_DOWN:
        LOG_WRN("PPP interface is DOWN");
        break;

    default:
        break;
    }
}

// Function to wait for ip
void ppp_link_wait_for_ip(void)
{
    k_sem_take(&ppp_ip_sem, K_FOREVER);
}

/* Initialize PPP interface and event monitoring */
int ppp_link_init(void)
{
    ppp_iface = net_if_get_first_by_type(&NET_L2_GET_NAME(PPP));

    if (ppp_iface == NULL) {
        LOG_ERR("PPP interface not found");
        return -ENODEV;
    }

    LOG_INF("PPP interface found (index: %d)",
            net_if_get_by_iface(ppp_iface));

    net_mgmt_init_event_callback(
        &ppp_event_cb,
        ppp_event_handler,
        NET_EVENT_IF_UP |
        NET_EVENT_IF_DOWN
    );

    net_mgmt_add_event_callback(&ppp_event_cb);

    return 0;
}

/* Print assigned IPv4 address */
void ppp_link_print_ip(void)
{
    struct net_in_addr *addr;
    char ip[NET_IPV4_ADDR_LEN];

    if (ppp_iface == NULL) {
        LOG_ERR("PPP interface unavailable");
        return;
    }

   addr = net_if_ipv4_get_global_addr(
    ppp_iface,
    NET_ADDR_PREFERRED
   );

   if (addr == NULL) {
       LOG_WRN("No preferred IPv4 address on PPP yet");
    return;
}

   net_addr_ntop(AF_INET, addr, ip, sizeof(ip));


    LOG_INF("PPP IPv4 address: %s", ip);
}

/* Start PPP interface */
int ppp_link_start(void)
{
    int ret;

    if (ppp_iface == NULL) {
        LOG_ERR("PPP interface not initialized");
        return -ENODEV;
    }

    ret = net_if_up(ppp_iface);

    if (ret == -EALREADY) {
        LOG_WRN("PPP interface already up");
        return 0;
    }

    if (ret < 0) {
        LOG_ERR("Failed to start PPP (%d)", ret);
        return ret;
    }

    LOG_INF("PPP interface started");

    return 0;
}

/* Stop PPP interface */
int ppp_link_stop(void)
{
    int ret;

    if (ppp_iface == NULL) {
        LOG_ERR("PPP interface not initialized");
        return -ENODEV;
    }

    ret = net_if_down(ppp_iface);

    if (ret < 0) {
        LOG_ERR("Failed to stop PPP (%d)", ret);
        return ret;
    }

    LOG_INF("PPP interface stopped");

    return 0;
}


// task cauldron just to check if ppp function work
void ppp_task(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
    int ret;

    modem_init();
    k_sleep(K_SECONDS(1));

    modem_sim_state();
    modem_set_apn(1, "iot.1nce.net");

    // Initialize PPP interface
    ret = ppp_link_init();

    if (ret < 0)
    {
        LOG_ERR("PPP initialization failed");
        return;
    }

    ret = modem_start_ppp();
    if (ret <= 0) {
        LOG_ERR("Failed to switch modem to PPP data mode");
        return;
    }

    ret = ppp_link_start();
    if (ret < 0) {
        return;
    }

    k_sleep(K_SECONDS(35));
    ppp_link_print_ip();
    k_sem_give(&ppp_ip_sem);

    k_sleep(K_SECONDS(5));
    //ppp_link_stop();
    k_sleep(K_SECONDS(10));
    //modem_sim_state();
    while (1)
	{
        k_sleep(K_SECONDS(5));
    }
}

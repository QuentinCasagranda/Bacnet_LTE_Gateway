#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/dhcpv4.h>
#include <zephyr/sys/util.h>
#include "network/ethernet.h"

LOG_MODULE_REGISTER(ETHERNET, CONFIG_ETHERNET_LOG_LEVEL);

#define ETH_DHCP_TIMEOUT K_SECONDS(30)

static struct net_if *eth_iface;

/* Un callback par couche : interface (L2) et IPv4 */
static struct net_mgmt_event_callback if_cb;
static struct net_mgmt_event_callback ipv4_cb;

static K_SEM_DEFINE(dhcp_sem, 0, 1);

static bool initialized;

volatile bool ethernet_connected = false;

static void ethernet_event_handler(struct net_mgmt_event_callback *cb,
                                   uint64_t mgmt_event,
                                   struct net_if *iface)
{
    /* Ces evenements concernent toutes les interfaces (Wi-Fi inclus) :
     * on ignore ceux qui ne viennent pas du W5500. */
    if (iface != eth_iface) {
        return;
    }

    switch (mgmt_event) {
    case NET_EVENT_IF_UP:
        LOG_INF("Ethernet interface up");
        if (!ethernet_connected) {
            net_dhcpv4_start(iface);
        }
        break;

    case NET_EVENT_IF_DOWN:
        LOG_WRN("Ethernet interface down");
        ethernet_connected = false;
        break;

    case NET_EVENT_IPV4_DHCP_BOUND: {
        char buf[NET_IPV4_ADDR_LEN];
        struct in_addr *addr =
            net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED);

        if (addr) {
            net_addr_ntop(AF_INET, addr, buf, sizeof(buf));
            LOG_INF("DHCP lease obtained, local IP: %s", buf);
        }
        ethernet_connected = true;
        k_sem_give(&dhcp_sem);
        break;
    }

    case NET_EVENT_IPV4_ADDR_DEL:
        LOG_WRN("IPv4 address removed");
        ethernet_connected = false;
        break;

    default:
        break;
    }
}

static int ethernet_init(void)
{
    if (initialized) {
        return 0;
    }

    const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(w5500));

    if (!device_is_ready(dev)) {
        LOG_ERR("W5500 device not ready");
        return -ENODEV;
    }

    eth_iface = net_if_lookup_by_dev(dev);
    if (!eth_iface) {
        LOG_ERR("No network interface bound to the W5500");
        return -ENODEV;
    }

    net_mgmt_init_event_callback(&if_cb, ethernet_event_handler,
                                 NET_EVENT_IF_UP | NET_EVENT_IF_DOWN);
    net_mgmt_add_event_callback(&if_cb);

    net_mgmt_init_event_callback(&ipv4_cb, ethernet_event_handler,
                                 NET_EVENT_IPV4_DHCP_BOUND |
                                 NET_EVENT_IPV4_ADDR_DEL);
    net_mgmt_add_event_callback(&ipv4_cb);

    initialized = true;
    return 0;
}

int ethernet_connection(void)
{
    int ret = ethernet_init();

    if (ret) {
        return ret;
    }

    ethernet_connected = false;
    k_sem_reset(&dhcp_sem);

    /* Adresse deja attribuee avant l'enregistrement des callbacks */
    if (net_if_ipv4_get_global_addr(eth_iface, NET_ADDR_PREFERRED)) {
        ethernet_connected = true;
        return 0;
    }

    if (!net_if_is_up(eth_iface)) {
        net_if_up(eth_iface);
    }

    net_dhcpv4_start(eth_iface);

    LOG_INF("Waiting for DHCP lease...");
    if (k_sem_take(&dhcp_sem, ETH_DHCP_TIMEOUT) != 0) {
        LOG_ERR("DHCP timeout (cable plugged? DHCP server reachable?)");
        return -ETIMEDOUT;
    }

    return 0;
}

int ethernet_disconnection(void)
{
    if (!eth_iface) {
        return -ENODEV;
    }

    net_dhcpv4_stop(eth_iface);

    int ret = net_if_down(eth_iface);

    ethernet_connected = false;

    if (ret) {
        LOG_ERR("Ethernet disconnection failed: %d", ret);
        return ret;
    }

    LOG_INF("Ethernet disconnected");
    return 0;
}

int ethernet_send_udp(const char *ip, uint16_t port, const void *data, size_t len)
{
    if (!ethernet_connected || !eth_iface) {
        return -ENETDOWN;
    }

    struct in_addr *local =
        net_if_ipv4_get_global_addr(eth_iface, NET_ADDR_PREFERRED);

    if (!local) {
        return -ENETDOWN;
    }

    /* Lie le socket a l'IP Ethernet pour sortir par le W5500 */
    struct sockaddr_in src = {
        .sin_family = AF_INET,
        .sin_port = 0,
    };
    src.sin_addr = *local;

    struct sockaddr_in dst = {
        .sin_family = AF_INET,
        .sin_port = htons(port),
    };

    if (zsock_inet_pton(AF_INET, ip, &dst.sin_addr) != 1) {
        LOG_ERR("Invalid target IP: %s", ip);
        return -EINVAL;
    }

    int sock = zsock_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);

    if (sock < 0) {
        int err = errno;

        LOG_ERR("UDP socket creation failed (%d)", err);
        return -err;
    }

    if (zsock_bind(sock, (struct sockaddr *)&src, sizeof(src)) < 0) {
        int err = errno;

        LOG_ERR("UDP bind failed (%d)", err);
        zsock_close(sock);
        return -err;
    }

    int sent = zsock_sendto(sock, data, len, 0,
                            (struct sockaddr *)&dst, sizeof(dst));
    /* errno a lire AVANT zsock_close() */
    int err = errno;

    zsock_close(sock);

    if (sent < 0) {
        LOG_ERR("UDP send failed (%d)", err);
        return -err;
    }

    LOG_INF("UDP frame sent to %s:%d (%d bytes)", ip, port, sent);
    return sent;
}

/* Tache de supervision : active l'Ethernet, puis ne logue
 * qu'aux changements d'etat du lien */
void ethernet_task(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    enum eth_state {
        ETH_ST_UNKNOWN,
        ETH_ST_NO_LINK,
        ETH_ST_WAIT_DHCP,
        ETH_ST_CONNECTED,
    };
    enum eth_state last = ETH_ST_UNKNOWN;

    /* Une seule tentative suffit : si le cable est absent ou le DHCP lent,
     * le handler relance le DHCP tout seul a chaque IF_UP. */
    int ret = ethernet_connection();

    if (ret == -ENODEV) {
        LOG_ERR("W5500 not available, Ethernet task stopped");
        return;
    }

    while (1) {
        enum eth_state state;

        if (ethernet_connected) {
            state = ETH_ST_CONNECTED;
        } else if (!net_if_is_up(eth_iface)) {
            state = ETH_ST_NO_LINK;
        } else {
            state = ETH_ST_WAIT_DHCP;
        }

        /* Log uniquement lors d'un changement d'etat */
        if (state != last) {
            switch (state) {
            case ETH_ST_NO_LINK:
                LOG_WRN("Ethernet: no link (cable unplugged?)");
                break;
            case ETH_ST_WAIT_DHCP:
                LOG_WRN("Ethernet: link up, waiting for DHCP lease...");
                break;
            case ETH_ST_CONNECTED:
                LOG_INF("Ethernet: connected");
                break;
            default:
                break;
            }
            last = state;
        }

        k_sleep(K_SECONDS(1));
    }
}
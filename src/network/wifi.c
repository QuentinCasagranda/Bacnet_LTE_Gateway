#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/wifi_mgmt.h>
#include "network/wifi.h"
#include "zephyr/net/wifi.h"
#include <string.h>
#include <zephyr/sys/slist.h>
#include <zephyr/net/dhcpv4_server.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_if.h>

#define WIFI_CONNECT_TIMEOUT 20
#define WIFI_MAX_RETRY_DELAY 60

LOG_MODULE_REGISTER(WIFI);

#define MACSTR "%02X:%02X:%02X:%02X:%02X:%02X"

#define NET_EVENT_WIFI_MASK \
    (NET_EVENT_WIFI_CONNECT_RESULT | \
     NET_EVENT_WIFI_DISCONNECT_RESULT | \
     NET_EVENT_WIFI_SCAN_RESULT)

// Definition of wifi network struct
struct wifi_network {
    sys_snode_t node;

    char ssid[33];
    int rssi;
    int channel;
    int security;
};

// Global variables
static struct net_if *sta_iface;
static struct wifi_connect_req_params sta_config;
static struct net_mgmt_event_callback cb;
static sys_slist_t wifi_list;
bool wifi_connected = false;

// Semaphore definition
K_SEM_DEFINE(wifi_res_sem, 0, 1);

/* Check necessary definitions */

BUILD_ASSERT(sizeof(CONFIG_WIFI_SAMPLE_SSID) > 1,
	     "CONFIG_WIFI_SAMPLE_SSID is empty. Please set it in conf file.");

static int wifi_scan_list_add(const struct wifi_scan_result *scan_res)
{
    struct wifi_network *network;

    // Allocate memory for the new network
    network = k_malloc(sizeof(struct wifi_network));

    if (network == NULL)
    {
        LOG_ERR("Unable to allocate memory for WiFi network");
        return -ENOMEM;
    }

    // Copy SSID
    size_t ssid_len = scan_res->ssid_length;

    if (ssid_len >= sizeof(network->ssid))
    {
        ssid_len = sizeof(network->ssid) - 1;
    }

    memcpy(network->ssid, scan_res->ssid, ssid_len);
    network->ssid[ssid_len] = '\0';

    // Copy network information
    network->rssi = scan_res->rssi;
    network->channel = scan_res->channel;
    network->security = scan_res->security;

    // Add network to the list
    sys_slist_append(&wifi_list, &network->node);

    LOG_INF("Network added: %s | RSSI: %d",
            network->ssid,
            network->rssi);

    return 0;
}

static void wifi_event_handler(struct net_mgmt_event_callback *cb, uint64_t mgmt_event,
			       struct net_if *iface)
{
    // Different wifi event
    switch (mgmt_event)
    {
        case NET_EVENT_WIFI_CONNECT_RESULT:
            // Get the status result of the wifi connection
            const struct wifi_status *status_res = (const struct wifi_status *) cb -> info ;

            // Check the status of the wifi connection
            if (status_res->conn_status == WIFI_STATUS_CONN_SUCCESS)
            {
                // Connected
                LOG_INF("Connected to %s", CONFIG_WIFI_SAMPLE_SSID);
                wifi_connected = true;
            }
            else
            {
                // Connection failed
                LOG_ERR("FAILED for the following reason : %s",wifi_conn_status_txt(status_res->conn_status));
                wifi_connected = false;
            }

            // Give semaphore
            k_sem_give(&wifi_res_sem);

            break;

        case NET_EVENT_WIFI_DISCONNECT_RESULT:
            LOG_INF("Disconnected from %s", CONFIG_WIFI_SAMPLE_SSID);
            wifi_connected = false;

            // Give semaphore
            k_sem_give(&wifi_res_sem);
            break;

        case NET_EVENT_WIFI_SCAN_RESULT:
            const struct wifi_scan_result *scan_res = (const struct wifi_scan_result *)cb->info;
            wifi_scan_list_add(scan_res);
            break;

        default:
            break;
	}
}

// Connect to wifi
int wifi_connect(void)
{
    if (!sta_iface)
    {
        LOG_ERR("STA interface not initialized");
        return -EIO;
    }

    LOG_INF("Connecting to SSID: %s", CONFIG_WIFI_SAMPLE_SSID);

    return net_mgmt(NET_REQUEST_WIFI_CONNECT,
                    sta_iface,
                    &sta_config,
                    sizeof(sta_config));
}

// Wifi initialization function
int wifi_init(const uint8_t *ssid, const uint8_t *psk)
{
    // Set the wifi connection to false
    wifi_connected = false;

    // Init the wifi scan list
    sys_slist_init(&wifi_list);

    // Get STA interface
    sta_iface = net_if_get_wifi_sta();

    if (!sta_iface)
    {
        LOG_ERR("STA interface not initialized");
        return -EIO;
    }

    // Initialize callback
    net_mgmt_init_event_callback(&cb,
                                 wifi_event_handler,
                                 NET_EVENT_WIFI_MASK);

    net_mgmt_add_event_callback(&cb);

    // Configure WiFi
    sta_config.ssid = ssid;
    sta_config.ssid_length = strlen((const char *)ssid);

    sta_config.psk = psk;
    sta_config.psk_length = strlen((const char *)psk);

    sta_config.security = WIFI_SECURITY_TYPE_PSK;
    sta_config.channel = WIFI_CHANNEL_ANY;
    sta_config.band = WIFI_FREQ_BAND_2_4_GHZ;

    LOG_INF("WiFi initialized");

    return 0;
}

// Is wifi connected ?
bool wifi_connection_status(void)
{
    return wifi_connected;
}

// Wifi disconnection function
int wifi_disconnection(void)
{
    // Request the disconnection
    int ret = net_mgmt(NET_REQUEST_WIFI_DISCONNECT,
                   sta_iface,
                   NULL,
                   0);

    // Ensure wifi is successfully disconnected
    if (ret)
	{
        // Log error
	    LOG_ERR("WiFi disconnection failed: %d", ret);
    }
    else
	{
        // Wifi disconnect
        wifi_connected = false;
        LOG_INF("WiFi disconnected");
    }
    return ret;
}

// Create a hotspot wifi on esp32
int wifi_hotspot_enable(void)
{
    // Access point definition
    static const uint8_t ap_ssid[] = "Gateway_IoT_HotSpot";
    static const uint8_t ap_psk[] = "esp32s3esp32s3";

    // Hotspot setting struct
    struct wifi_connect_req_params ap_config = {0};

    // Struct definition
    ap_config.ssid = ap_ssid;
    ap_config.ssid_length = sizeof(ap_ssid) - 1;

    // Password configuration
    ap_config.psk = ap_psk;
    ap_config.psk_length = sizeof(ap_psk) - 1;

    // Channel and band configuration
    ap_config.band = WIFI_FREQ_BAND_2_4_GHZ;
    ap_config.channel = 6;

	// Get STA interface in AP-STA mode
    sta_iface = net_if_get_wifi_sta();

    // Wifi security
    ap_config.security = WIFI_SECURITY_TYPE_PSK;

    int ret = net_mgmt(NET_REQUEST_WIFI_AP_ENABLE,
                       sta_iface,
                       &ap_config,
                       sizeof(ap_config));

    // Result verification
    if (ret) {
        LOG_ERR("Hotspot activation failed: %d", ret);
        return ret;
    }

    LOG_INF("Access point enabled");
    return 0;
}

// Function to disable hotspot wifi
int wifi_hotspot_disable(void)
{
    // Request to remove the access point
    int ret = net_mgmt(NET_REQUEST_WIFI_AP_DISABLE,
                   sta_iface,
                   NULL,
                   0);

    if (ret)
	{
        // Log error
	    LOG_ERR("Hotspot disable failed: %d", ret);
    }
    else
	{
        // Log the result
        LOG_INF("Hotspot disabled");
    }

    // Return the request result
    return ret;
}

// function to set the power mode 0 for power saving mode and 1 to normal power mode
int wifi_set_power_mode(bool i_power_mode)
{
    // Private params declaration
    struct wifi_ps_params ps_params = {0};

    // Check if the normal power mode is requested
    if (i_power_mode)
    {
        // Disable power saving mode
        ps_params.enabled = WIFI_PS_DISABLED;
    }
    else
    {
        // Enable power saving mode
        ps_params.enabled = WIFI_PS_ENABLED;
    }

    // Request to change Wi-Fi power mode
    int ret = net_mgmt(NET_REQUEST_WIFI_PS,
                       sta_iface,
                       &ps_params,
                       sizeof(ps_params));

    if (ret)
    {
        // Log error
        LOG_ERR("Can't change current mode: %d", ret);
    }
    else
    {
        // Log the result
        LOG_INF("Wi-Fi power mode successfully changed to: %s",
                i_power_mode ? "NORMAL" : "POWER SAVING");
    }

    // Return the request result
    return ret;
}

// Function to start Wi-Fi scan
int wifi_scan_start(void)
{
    // Check if Wi-Fi interface is initialized
    if (!sta_iface)
    {
        LOG_ERR("Wi-Fi interface not initialized");
        return -EIO;
    }

    // Clear previous scan results
    wifi_scan_list_clear();

    // Request Wi-Fi scan
    int ret = net_mgmt(NET_REQUEST_WIFI_SCAN,
                       sta_iface,
                       NULL,
                       0);

    if (ret)
    {
        // Log error
        LOG_ERR("Wi-Fi scan failed: %d", ret);
    }
    else
    {
        // Log the result
        LOG_INF("Wi-Fi scan started");
    }

    // Return the request result
    return ret;
}

// Function to print the Wi-Fi IP address
int wifi_print_ip(void)
{
    // Check if the Wi-Fi interface is initialized
    if (!sta_iface)
    {
        LOG_ERR("Wi-Fi interface not initialized");
        return -EIO;
    }

    // Get IPv4 configuration
    struct net_if_ipv4 *ipv4 = sta_iface->config.ip.ipv4;

    // Check if an IP address is assigned
    if (!ipv4 || !ipv4->unicast[0].ipv4.address.in_addr.s_addr)
    {
        LOG_WRN("No IPv4 address assigned");
        return -ENOENT;
    }

    // Private buffer declaration
    char ip_addr[NET_IPV4_ADDR_LEN];

    // Convert IP address to string
    net_addr_ntop(AF_INET,
                  &ipv4->unicast[0].ipv4.address.in_addr,
                  ip_addr,
                  sizeof(ip_addr));

    // Log the result
    LOG_INF("Wi-Fi IP address: %s", ip_addr);

    // Return success
    return 0;
}

// Function to print all Wi-Fi networks
void wifi_scan_list_print(void)
{
    struct wifi_network *network;
    sys_snode_t *node;

    // Browse the Wi-Fi list
    SYS_SLIST_FOR_EACH_NODE(&wifi_list, node)
    {
        // Get the Wi-Fi network structure
        network = CONTAINER_OF(node, struct wifi_network, node);

        // Print network information
        LOG_INF("SSID: %s | RSSI: %d | Channel: %d",
                network->ssid,
                network->rssi,
                network->channel);
    }
}

// Function to clear all Wi-Fi networks
void wifi_scan_list_clear(void)
{
    struct wifi_network *network;
    sys_snode_t *node;

    // Remove all networks from the list
    while ((node = sys_slist_get(&wifi_list)) != NULL)
    {
        // Get the Wi-Fi network structure
        network = CONTAINER_OF(node, struct wifi_network, node);

        // Free allocated memory
        k_free(network);
    }

    LOG_INF("Wi-Fi list cleared");
}

// Start dhcp server for esp32
int wifi_dhcp_start(void)
{
    LOG_INF("Starting DHCP server...");
    LOG_INF("AP interface: %p", sta_iface);
    // Check Wi-Fi interface
    if (sta_iface == NULL)
    {
        LOG_ERR("Wi-Fi interface not initialized");
        return -EINVAL;
    }

    // Define ESP32 IP address
    struct net_in_addr ip_addr;
    net_addr_pton(NET_AF_INET, "192.168.4.1", &ip_addr);

    // Define network mask
    struct net_in_addr netmask;
    net_addr_pton(NET_AF_INET, "255.255.255.0", &netmask);

    // Define first IP address distributed by DHCP
    struct net_in_addr dhcp_start_addr;
    net_addr_pton(NET_AF_INET, "192.168.4.2", &dhcp_start_addr);

    // Add static IP address to Wi-Fi interface
    struct net_if_addr *addr = net_if_ipv4_addr_add(
        sta_iface, &ip_addr, NET_ADDR_MANUAL, 0);

    if (addr == NULL)
    {
        LOG_ERR("Failed to configure Wi-Fi IP address");
        return -EINVAL;
    }

    // Configure network mask
    if (!net_if_ipv4_set_netmask_by_addr(sta_iface, &ip_addr, &netmask))
    {
        LOG_ERR("Failed to configure network mask");
        return -EINVAL;
    }

    // Start DHCP server
    int ret = net_dhcpv4_server_start(sta_iface, &dhcp_start_addr);
    LOG_INF("DHCP start return: %d", ret);
    if (ret)
    {
        LOG_ERR("DHCP server start failed: %d", ret);
    }
    else
    {
        LOG_INF("DHCP server started");
    }

    // Return result
    return ret;
}

// task wifi just to check if wifi function work
void wifi_task(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	int retry_count = 0;
    int ret = 0;
    int retry_delay = 0;

    // Initialize WiFi
    ret = wifi_init(CONFIG_WIFI_SAMPLE_SSID, CONFIG_WIFI_SAMPLE_PSK);

    if (ret)
    {
        LOG_ERR("WiFi initialization failed");
    }

    /*wifi_scan_start();
    k_sleep(K_SECONDS(10));
    wifi_scan_list_print();
    k_sleep(K_SECONDS(10));
    wifi_scan_list_clear();*/
    ret = wifi_hotspot_enable();
    if (ret == 0) {
	    wifi_dhcp_start();
    }

    while (1)
    {
        // Clear previous semaphore signal
        k_sem_reset(&wifi_res_sem);

        // Start connection
        ret = wifi_connect();

        if (ret == 0)
        {
            // Wait for connection result
            ret = k_sem_take(&wifi_res_sem, K_SECONDS(WIFI_CONNECT_TIMEOUT));

            if (ret == 0 && wifi_connected)
            {
                LOG_INF("WiFi connected!");

                // Reset retry counter
                retry_count = 0;

                // Wait for disconnection
                k_sem_take(&wifi_res_sem, K_FOREVER);

                LOG_WRN("WiFi connection lost");

                retry_delay = 1;
                k_sleep(K_SECONDS(retry_delay));
            }
        }
        else
        {
            LOG_ERR("Connection request failed: %d", ret);
        }

        // If still connected, start a new cycle only after disconnection
        if (wifi_connected)
        {
            continue;
        }

        // Calculate retry delay
        retry_delay = 1 << retry_count;

        if (retry_delay > WIFI_MAX_RETRY_DELAY)
        {
            retry_delay = WIFI_MAX_RETRY_DELAY;
        }

        // Increase retry counter
        if (retry_count < 6)
        {
            retry_count++;
        }

        LOG_INF("Next attempt in %d seconds", retry_delay);

        k_sleep(K_SECONDS(retry_delay));
    }
}

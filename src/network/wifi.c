#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/wifi_mgmt.h>
#include "network/wifi.h"
#include "zephyr/net/wifi.h"
#include "zephyr/sys/util_macro.h"

#define WIFI_CONNECT_TIMEOUT 20
#define WIFI_MAX_RETRY_DELAY 60

LOG_MODULE_REGISTER(WIFI);

#define MACSTR "%02X:%02X:%02X:%02X:%02X:%02X"

#define NET_EVENT_WIFI_MASK \
    (NET_EVENT_WIFI_CONNECT_RESULT | \
     NET_EVENT_WIFI_DISCONNECT_RESULT | \
     NET_EVENT_WIFI_SCAN_RESULT)


static struct net_if *sta_iface;

static struct wifi_connect_req_params sta_config;

static struct net_mgmt_event_callback cb;

K_SEM_DEFINE(wifi_res_sem, 0, 1);
bool wifi_connected = false;

/* Check necessary definitions */

BUILD_ASSERT(sizeof(CONFIG_WIFI_SAMPLE_SSID) > 1,
	     "CONFIG_WIFI_SAMPLE_SSID is empty. Please set it in conf file.");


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
            const struct wifi_scan_result *scan_res = (const struct wifi_scan_result *) cb -> info ;

            LOG_INF("ssid : %s | rssi : %i | band : %i | security : %s", scan_res->ssid, scan_res->rssi, scan_res->band, wifi_security_txt(scan_res->security));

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
int wifi_init(void)
{
    wifi_connected = false;

    // Initialize callback
    net_mgmt_init_event_callback(&cb,
                                 wifi_event_handler,
                                 NET_EVENT_WIFI_MASK);

    net_mgmt_add_event_callback(&cb);

    // Get STA interface
    sta_iface = net_if_get_wifi_sta();

    if (!sta_iface)
    {
        LOG_ERR("STA interface not initialized");
        return -EIO;
    }

    // Configure WiFi
    sta_config.ssid = (const uint8_t *)CONFIG_WIFI_SAMPLE_SSID;
    sta_config.ssid_length = sizeof(CONFIG_WIFI_SAMPLE_SSID) - 1;

    sta_config.psk = (const uint8_t *)CONFIG_WIFI_SAMPLE_PSK;
    sta_config.psk_length = sizeof(CONFIG_WIFI_SAMPLE_PSK) - 1;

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
    int ret = net_mgmt(NET_REQUEST_WIFI_DISCONNECT,
                   sta_iface,
                   NULL,
                   0);

    if (ret) {
        LOG_ERR("WiFi disconnection failed: %d", ret);
        return ret;
    }

	wifi_connected = false;
    LOG_INF("WiFi disconnected");

    return 0;
}

// Create a hotspot wifi on esp32
int wifi_hotspot_enable(void)
{
    // Access point definition
    static const uint8_t ap_ssid[] = "Gateway_IoT_BANKSSSSSS";
    static const uint8_t ap_psk[] = "mathistropfor";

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
    ap_config.channel = WIFI_CHANNEL_ANY;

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

    LOG_INF("Hotspot activation requested");

    return 0;
}

// Function to disable hotspot wifi
int wifi_hotspot_disable(void)
{
    int ret = net_mgmt(NET_REQUEST_WIFI_AP_DISABLE,
                   sta_iface,
                   NULL,
                   0);

    if (ret) {
        LOG_ERR("Hotspot disable failed: %d", ret);
        return ret;
    }

    LOG_INF("Hotspot disabled");

    return 0;
}


// function to set the power mode 0 for power saving mode and 1 to normal power mode
int wifi_set_power_mode(bool i_power_mode)
{
    // private params declaration
    struct wifi_ps_params ps_params = {0};

    // Check if the normal power mode is requested
    if (i_power_mode)
	{
	    // set the parameter to power saving disable
        ps_params.enabled = WIFI_PS_DISABLED;
    }

    else
	{
	    // set the parameter to power saving enable
        ps_params.enabled = WIFI_PS_ENABLED;
    }

    int ret = net_mgmt(NET_REQUEST_WIFI_PS,
                       sta_iface,
                       &ps_params,
                       sizeof(ps_params));

    if (ret) {
        LOG_ERR("Can't change current mode: %d", ret);
        return ret;
    }

    LOG_INF("Wi-Fi power mode successfully changed to: %s",
            i_power_mode ? "NORMAL" : "POWER SAVING");

    return 0;
}

// Print ip adress
int wifi_print_ip(void)
{
    if (!sta_iface)
    {
        LOG_ERR("Wi-Fi interface not initialized");
        return -EIO;
    }

    struct net_if_ipv4 *ipv4 = sta_iface->config.ip.ipv4;

    if (!ipv4 || !ipv4->unicast[0].ipv4.address.in_addr.s_addr)
    {
        LOG_WRN("No IPv4 address assigned");
        return -ENOENT;
    }

    char ip_addr[NET_IPV4_ADDR_LEN];

    net_addr_ntop(AF_INET,
                  &ipv4->unicast[0].ipv4.address.in_addr,
                  ip_addr,
                  sizeof(ip_addr));

    LOG_INF("Wi-Fi IP address: %s", ip_addr);

    return 0;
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
    ret = wifi_init();

    if (ret)
    {
        LOG_ERR("WiFi initialization failed");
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

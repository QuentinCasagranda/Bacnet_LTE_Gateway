#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/wifi_mgmt.h>

#include "network/wifi.h"
 
 
LOG_MODULE_REGISTER(wifi);
 
#define MACSTR "%02X:%02X:%02X:%02X:%02X:%02X"
 
#define NET_EVENT_WIFI_MASK (NET_EVENT_WIFI_CONNECT_RESULT | NET_EVENT_WIFI_DISCONNECT_RESULT | NET_EVENT_WIFI_SCAN_RESULT)
 
 

static struct net_if *sta_iface;
 
static struct wifi_connect_req_params sta_config;
 
static struct net_mgmt_event_callback wifi_cb;

bool connected_to_wifi = false;
bool trying_to_connect_to_wifi = false;
static uint8_t connection_retry = 0;
 
/* Check necessary definitions */
 
BUILD_ASSERT(sizeof(CONFIG_WIFI_SAMPLE_SSID) > 1,
         "CONFIG_WIFI_SAMPLE_SSID is empty. Please set it in conf file.");
 
 
static void wifi_event_handler(struct net_mgmt_event_callback *cb, uint64_t mgmt_event,
                   struct net_if *iface)
{
    switch (mgmt_event) {
		case NET_EVENT_WIFI_CONNECT_RESULT: 
		const struct wifi_status *status = (const struct wifi_status *)cb->info;
		if (status->conn_status == 0){
			LOG_INF("Connected to %s", CONFIG_WIFI_SAMPLE_SSID);
			connected_to_wifi = true;
			connection_retry = 0;
		}else{
			LOG_ERR("Error connecting to to %s :", CONFIG_WIFI_SAMPLE_SSID);
			LOG_ERR("%s", wifi_conn_status_txt(status->conn_status));
			if (connection_retry < 6)
			{
				connection_retry++;
			}
		}
		trying_to_connect_to_wifi = false;
	
		break;
		
		case NET_EVENT_WIFI_DISCONNECT_RESULT: 
			LOG_INF("Disconnected from %s", CONFIG_WIFI_SAMPLE_SSID);
			connected_to_wifi = false;
			break;
		
		case NET_EVENT_WIFI_SCAN_RESULT: 
		const struct wifi_scan_result *scan_res = (const struct wifi_scan_result *) cb -> info ;
	
			LOG_INF("ssid : %s | rssi : %i | band : %i | security : %s", scan_res->ssid, scan_res->rssi, scan_res->band, wifi_security_txt(scan_res->security));
			
			break;
		
		
		default:
			break;
	}
}
 
static int connect_to_wifi(void)
{
    if (!sta_iface) {
        LOG_INF("STA: interface no initialized");
        return -EIO;
    }
 
    sta_config.ssid = (const uint8_t *)CONFIG_WIFI_SAMPLE_SSID;
    sta_config.ssid_length = sizeof(CONFIG_WIFI_SAMPLE_SSID) - 1;
    sta_config.psk = (const uint8_t *)CONFIG_WIFI_SAMPLE_PSK;
    sta_config.psk_length = sizeof(CONFIG_WIFI_SAMPLE_PSK) - 1;
    sta_config.security = WIFI_SECURITY_TYPE_PSK;
    sta_config.channel = WIFI_CHANNEL_ANY;
    sta_config.band = WIFI_FREQ_BAND_2_4_GHZ;
 
 
    int ret = net_mgmt(NET_REQUEST_WIFI_CONNECT, sta_iface, &sta_config,
               sizeof(struct wifi_connect_req_params));
    if (ret) {
        LOG_ERR("Unable to Connect to (%s)", CONFIG_WIFI_SAMPLE_SSID);
    }
 
    return ret;
}
 
void wifi_cb_iface_init(void){
	net_mgmt_init_event_callback(&wifi_cb, wifi_event_handler, NET_EVENT_WIFI_MASK);
    net_mgmt_add_event_callback(&wifi_cb);
 
    /* Get STA interface in AP-STA mode. */
    sta_iface = net_if_get_wifi_sta();
}


int wifi_connect(void)
{
	int ret = -1;

 	if (connection_retry > 0)
	{	
		LOG_INF("Wait for [%is]",  10*connection_retry);
		k_msleep(10000 * connection_retry);
		LOG_INF("Connection retry number %i", connection_retry);
		LOG_INF("Connecting to SSID: %s\n", sta_config.ssid);
	}

	ret = connect_to_wifi();
	trying_to_connect_to_wifi = true;
	
    return ret;
}
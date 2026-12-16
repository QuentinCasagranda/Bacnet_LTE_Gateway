#ifndef WIFI_H
#define WIFI_H

#include "zephyr/net/wifi.h"

/**
 * @brief Init the wifi interface
 *
 * Configures the ESP32 Wi-Fi interface in Station (STA) mode
 *
 * @return 0 on success, negative error code otherwise.
 */
int wifi_init(const uint8_t *ssid, const uint8_t *psk);

/**
 * @brief Disconnect the ESP32 from the current Wi-Fi network.
 *
 * Requests disconnection from the currently connected access point.
 *
 * @return 0 on success, negative error code otherwise.
 */
int wifi_disconnection(void);

/**
 * @brief Enable the ESP32 Wi-Fi access point.
 *
 * Configures the ESP32 in Access Point (AP) mode, allowing
 * external devices to connect to the Gateway IoT.
 *
 * @return 0 on success, negative error code otherwise.
 */
int wifi_hotspot_enable(void);

/**
 * @brief Disable the ESP32 Wi-Fi access point.
 *
 * Stops the currently active Wi-Fi hotspot and prevents
 * new devices from connecting.
 *
 * @return 0 on success, negative error code otherwise.
 */
int wifi_hotspot_disable(void);

/**
 * @brief Configure the Wi-Fi power management mode.
 *
 * Enables or disables Wi-Fi Power Save mode to reduce
 * radio power consumption.
 *
 * @param i_power_mode Power mode selection:
 *                     - false: Power Save enabled.
 *                     - true:  Normal power mode.
 *
 * @return 0 on success, negative error code otherwise.
 */
int wifi_set_power_mode(bool i_power_mode);

/**
 * @brief Start a Wi-Fi connection to the configured network.
 *
 * Sends a connection request using the SSID and password
 * configured during Wi-Fi initialization.
 *
 * @return 0 if the connection request is successfully sent,
 *         negative error code otherwise.
 */
int wifi_connect(void);

/**
 * @brief Check the current Wi-Fi connection status.
 *
 * @return true if Wi-Fi is connected, false otherwise.
 */
bool wifi_connection_status(void);

/**
 * @brief Start a Wi-Fi network scan.
 *
 * @return 0 on success, negative error code otherwise.
 */
int wifi_scan_start(void);

/**
 * @brief Print the current Wi-Fi IPv4 address.
 *
 * @return 0 on success, negative error code otherwise.
 */
int wifi_print_ip(void);

/**
 * @brief Print all networks stored in the Wi-Fi scan list.
 *
 * Displays the SSID, RSSI, channel and security of each detected network.
 */
void wifi_scan_list_print(void);


/**
 * @brief Clear the Wi-Fi scan list.
 *
 * Removes all networks from the list and frees their allocated memory.
 */
void wifi_scan_list_clear(void);

/**
 * @brief Start DHCP server for the Wi-Fi hotspot
 *
 * Configures a static IPv4 address on the AP interface
 * and starts the DHCPv4 server.
 *
 * @return 0 on success, negative error code otherwise
 */
int wifi_dhcp_start(void);

void wifi_task(void *p1, void *p2, void *p3);
#endif

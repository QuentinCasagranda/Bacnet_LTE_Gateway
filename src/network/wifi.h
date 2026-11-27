#ifndef _WIFI_H_
#define _WIFI_H_

extern bool connected_to_wifi;
extern bool trying_to_connect_to_wifi;

int wifi_connect(void);
void wifi_cb_iface_init(void);

#endif
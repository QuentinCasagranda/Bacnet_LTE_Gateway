#ifndef ETHERNET_H
#define ETHERNET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

extern volatile bool ethernet_connected;

/* Active l'interface W5500 et attend un bail DHCP (timeout 30 s). */
int ethernet_connection(void);

/* Arrete le DHCP et coupe l'interface Ethernet. */
int ethernet_disconnection(void);

/* Envoie un datagramme UDP, force par l'interface Ethernet. */
int ethernet_send_udp(const char *ip, uint16_t port, const void *data, size_t len);

/* Supervision task: brings Ethernet up, then logs link state changes. */
void ethernet_task(void *p1, void *p2, void *p3);

#endif
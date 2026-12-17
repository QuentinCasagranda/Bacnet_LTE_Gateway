#ifndef _MAIN_H_
#define _MAIN_H_

#define EXT_RAM_BSS __attribute__((section(".ext_ram.bss")))/** Demande une remise a l'heure de l'horloge BACnet depuis la RTC. */
void app_request_bacnet_clock_resync(void);

#endif
#ifndef _THREAD_H_
#define _THREAD_H_

// Stack size defines
#define BACNET_SERVER_STACK_SIZE 1024
#define BACNET_DEVICE_STACK_SIZE 10240
#define WIFI_STACK_SIZE   1536
#define MODEM_STACK_SIZE  4096
#define HTTP_STACK_SIZE   2048
#define ETHERNET_STACK_SIZE 2048

void wifi_thread_fn (void *p1, void *p2, void *p3);
void bacnet_server_thread_fn (void *p1, void *p2, void *p3);
void bacnet_device_thread_fn (void *p1, void *p2, void *p3);
void http_thread_fn(void *p1, void *p2, void *p3);
#endif
#ifndef _THREAD_H_
#define _THREAD_H_

// Stack size defines
#define BACNET_STACK_SIZE 1024
#define WIFI_STACK_SIZE   1024
#define HTTP_STACK_SIZE   10240

//Thread functions
static void wifi_thread_fn (void *p1, void *p2, void *p3);
static void bacnet_thread_fn (void *p1, void *p2, void *p3);
static void http_thread_fn (void *p1, void *p2, void *p3);


#endif
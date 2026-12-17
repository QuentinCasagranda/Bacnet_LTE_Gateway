#ifndef LINK_PPP_H_
#define LINK_PPP_H_

/**
 * @brief Initialize the PPP network interface.
 *
 * Finds the PPP interface in Zephyr and registers callbacks
 * to monitor network events such as interface up, down and IPv4 assignment.
 *
 * @return 0 if initialization succeeds, negative error code otherwise.
 */
int ppp_link_init(void);

/**
 * @brief Start the PPP network interface.
 *
 * Activates the PPP interface in Zephyr and starts the PPP communication
 * over the modem UART.
 *
 * @return 0 if the interface starts successfully, negative error code otherwise.
 */
int ppp_link_start(void);

/**
 * @brief Stop the PPP network interface.
 *
 * Deactivates the PPP interface and stops the network communication.
 *
 * @return 0 if the interface stops successfully, negative error code otherwise.
 */
int ppp_link_stop(void);

/**
 * @brief Print the IPv4 address assigned to the PPP interface.
 *
 * Retrieves the preferred IPv4 address from the PPP interface
 * and displays it in the logs.
 *
 * No address is printed if the interface has not received an IPv4 address yet.
 */
void ppp_link_print_ip(void);


// To wait for the ip
extern struct k_sem ppp_ip_sem;
void ppp_link_wait_for_ip(void);

void ppp_task(void *p1, void *p2, void *p3);

#endif /* LINK_PPP_H */

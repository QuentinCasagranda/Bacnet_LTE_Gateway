#ifndef MODEM_H
#define MODEM_H
#include <stddef.h>

void modem_task(void *p1, void *p2, void *p3);

/**
 * @brief Init the 4G modem by initializing the UART communication.
 *
 * Checks that the UART device is ready, then configures it
 * (115200 baud, 8 data bits, no parity, 1 stop bit, no flow control).
 *
 * @return 0 on success, negative error code otherwise.
 */
int modem_init(void);

/**
 * @brief Send an AT command to the modem.
 *
 * Sends the command character by character on the UART, then a
 * carriage return ('\r'). It does not wait for the answer: use
 * modem_read_response() to read it.
 *
 * @param command AT command to send, null-terminated, without '\r'
 *                (example: "AT+CPIN?").
 */
void modem_send_at(const char *command);

/**
 * @brief Read the answer of the modem.
 *
 * Reads characters from the UART until the buffer is full or until
 * nothing is received for about 2 seconds. The answer is always
 * null-terminated.
 *
 * @param response Buffer where the answer is stored.
 * @param size     Size of the buffer in bytes.
 *
 * @return Number of characters received (0 if the modem did not answer).
 */
int modem_read_response(char *response, size_t size);

/**
 * @brief Check the state of the SIM card.
 *
 * Sends AT+CPIN? and prints in the logs if the SIM is missing,
 * ready, or asking for a PIN code.
 */
void modem_sim_state(void);

/**
 * @brief Set the APN of a data profile (PDP context).
 *
 * Sends AT+CGDCONT=<cid>,"IP","<apn>". This only stores the profile
 * in the modem, it does not open the data connection.
 *
 * @param cid Profile number (1 for our use).
 * @param apn Access point name (for 1NCE: "iot.1nce.net").
 */
void modem_set_apn(int cid, const char *apn);

/**
 * @brief Read the 4G registration status of the modem.
 *
 * Sends AT+CEREG? and extracts the status from the answer
 * "+CEREG: <n>,<stat>".
 *
 * @return Registration status:
 *         0 not searching, 1 registered (home), 2 searching,
 *         3 denied, 4 unknown, 5 registered (roaming),
 *         -1 if the answer could not be read.
 */
int modem_get_registration(void);

/**
 * @brief Wait until the modem is registered on the network.
 *
 * Calls modem_get_registration() in a loop, with a 2 second pause
 * between two tries. Stops as soon as the modem is registered
 * (status 1 or 5) or if the network denies the registration (status 3).
 *
 * @param max_tries Maximum number of tries before giving up.
 *
 * @return 0 if registered, -1 if denied or if the timeout is reached.
 */
int modem_wait_registered(int max_tries);

/**
 * @brief Get the IP address given by the network.
 *
 * Sends AT+CGPADDR=1 and copies the address found between the quotes
 * (example: "10.12.34.56"). The data session must be active first.
 *
 * @param ip   Buffer where the IP address is stored.
 * @param size Size of the buffer (16 bytes are enough for an IPv4 address).
 *
 * @return 0 if an address was found, -1 otherwise.
 */
int modem_get_ip(char *ip, size_t size);

/**
 * @brief Switch the modem to data mode (PPP).
 *
 * Sends ATD*99***1# and checks that the modem answers CONNECT.
 * After CONNECT, the modem no longer understands AT commands until
 * the session is closed ("+++" then "ATH") or the modem is reset.
 *
 * @return 1 if ppp start successfully, 0 otherwise.
 */
int modem_start_ppp(void);

void modem_set_no_auth(int cid);
#endif

#include "network/modem.h"
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/logging/log.h>

#define MODEM_UART_NODE DT_NODELABEL(uart1)

LOG_MODULE_REGISTER(MODEM, LOG_LEVEL_INF);

static const struct device *modem_uart = DEVICE_DT_GET(MODEM_UART_NODE);

// Init the UART communication with modem
int modem_init(void)
{
    // Private variable declaration
    int ret;

    //Verify the UART device initialized
    if (!device_is_ready(modem_uart))
	{
	    // UART failed
        LOG_INF("UART device %s is not ready\n", modem_uart->name);
    }
    else
	{
	    // UART ready
        LOG_INF("UART device %s is ready\n", modem_uart->name);
    }

    // UART config
    const struct uart_config uart_cfg = {
        .baudrate = 115200,
        .parity = UART_CFG_PARITY_NONE,
        .stop_bits = UART_CFG_STOP_BITS_1,
        .data_bits = UART_CFG_DATA_BITS_8,
        .flow_ctrl = UART_CFG_FLOW_CTRL_NONE,
    };

    // Set the UART config and check if it's successfully set
    ret = uart_configure(modem_uart, &uart_cfg);

    //Check is the config is set
    if (ret != 0)
	{
        // Config not set
        LOG_ERR("Failed to configure UART (err: %d)\n", ret);
    }
    else
	{
	    // UART ready
        LOG_INF("UART successfully configure");
    }
    return ret;
}

void modem_send_at(const char *command)
{
    // Loop on the command to sens
    for (int i = 0; command[i] != '\0'; i++)
	{
        // Send character on UART
        uart_poll_out(modem_uart, command[i]);
    }

    // Send carriage return
    uart_poll_out(modem_uart, '\r');
}

int modem_read_response(char *response, size_t size)
{
    // Private variable(s) declaration
    unsigned char c;
    int ret;
    int i = 0;
    int timeout = 0;

    // Loop on respond table and timeout
    while (i < size - 1 && timeout < 200)
	{
	    // Get the uart data
        ret = uart_poll_in(modem_uart, &c);

        // Data receive
        if (ret == 0)
        {
            // Fill the table
            response[i] = c;

            // Increment the table
            i++;
            timeout = 0;
        }
        else
        {
            // Increase the timeout if no characters receive
            k_msleep(10);
            timeout++;
        }
    }

    // End the character chain
    response[i] = '\0';

    // Return number of characters received
    return i;
}

static void modem_flush(void)
{
	// Private variable declaration
    unsigned char c;

    // Read uart until it's empty
    while (uart_poll_in(modem_uart, &c) == 0)
    {
        // Do nothing
    }
}

void modem_sim_state(void)
{
    // Private(s) variables declaration
	char response[128] = {0};
	int len = 0 ;

	// Empty the UART
    modem_flush();

    // Send the command to see if the sim is there
    modem_send_at("AT+CPIN?");
    k_msleep(500);

// Get the repsonse
len = modem_read_response(response, sizeof(response));

    // If a message is received
    if (len > 0)
	{
        // Check if the sim is insert
        if (strstr(response, "+CME ERROR: 10") != NULL)
        {
            // Print error
            LOG_ERR("SIM non-insérée");
	    }

	    // Check if the sim is insert
        else if (strstr(response, "+CPIN: READY") != NULL)
        {
            //Print error
            LOG_INF("SIM prete aucun code PIN demandé");
        }

        // Check if the sim require a code pin
        else if (strstr(response, "+CPIN: SIM PIN") != NULL)
        {
            // Print error
            LOG_WRN("SIM prete mais code PIN demandé");
        }
        LOG_INF("Reponse modem: %s", response);
	}
    else
    {
        // Print error
        LOG_ERR("No message received");
    }
}

void modem_set_apn(int cid, const char *apn)
{
    // Private(s) variables declaration
    char command[96] = {0};
    char response[128] = {0};
    int len = 0;

    snprintf(command, sizeof(command), "AT+CGDCONT=%d,\"IP\",\"%s\"", cid, apn);

    // Empty the UART
    modem_flush();

    // Send the command to set the APN
    modem_send_at(command);
    k_msleep(200);

    // Get the response
    len = modem_read_response(response, sizeof(response));

    // If a message is received
    if (len > 0)
    {
        // Check if the modem refused the command
        if (strstr(response, "ERROR") != NULL)
        {
            // Print error
            LOG_ERR("APN not set: %s", response);
        }

        // Check if the modem accepted the command
        else if (strstr(response, "OK") != NULL)
        {
            // Print info
            LOG_INF("APN '%s' set on cid %d", apn, cid);
        }

        // Unknown response
        else
        {
            // Print warning
            LOG_WRN("Unexpected response: %s", response);
        }
    }
    else
    {
        // Print error
        LOG_ERR("No message received");
    }
}

int modem_get_registration(void)
{
    // Private(s) variables declaration
	char response[128] = {0};
	int status = 0;
	char *p;

	// Empty the UART
    modem_flush();

	// Send the command to see if modem got 4G
    modem_send_at("AT+CEREG?");
    k_msleep(200);

    // Get the repsonse
    modem_read_response(response, sizeof(response));

    p = strstr(response, "+CEREG:");

    if (p != NULL)
    {
        // Find the comma, the status is the character right after it
        p = strchr(p, ',');
        if (p != NULL)
        {
            // '5' - '0' = 5 (character converted to number)
            status = p[1] - '0';
        }
    }

    LOG_INF("Registration status: %d", status);
    return status;
}

// Wait until the modem is registered (home or roaming)
int modem_wait_registered(int max_tries)
{
    // Private(s) variables declaration
    int status;
    int ret = -1;
    int tries = 0;
    bool done = false;

    while (!done && tries < max_tries)
    {
        status = modem_get_registration();

        if (status == 1 || status == 5)
        {
            // Registered (5 = roaming, normal with 1NCE)
            ret = 0;
            done = true;
        }
        else if (status == 3)
        {
            // Registration denied, no need to wait
            LOG_ERR("Registration denied, check the SIM in the 1NCE portal");
            done = true;
        }
        else
        {
            // 0, 2, 4 or read error: wait and try again
            tries++;
            k_sleep(K_SECONDS(2));
        }
    }

    return ret;
}

// Get the IP address of the modem
int modem_get_ip(char *ip, size_t size)
{
    // Private(s) variables declaration
    char response[128] = {0};
    char *start;
    char *end;
    int ret = -1;

    // Active data session
    modem_send_at("AT+CGACT=1");
    k_msleep(500);

    // Empty the UART
    modem_flush();

    // Ask the IP address of the profile 1
    modem_send_at("AT+CGPADDR=1");
    k_msleep(3000);

    // Get the response
    modem_read_response(response, sizeof(response));

    // Find the first quote (start of the IP)
    start = strchr(response, '"');

    if (start != NULL)
    {
        // Move just after the quote
        start++;

        // Find the second quote (end of the IP)
        end = strchr(start, '"');

        if (end != NULL)
        {
            // Put an end of string instead of the second quote
            *end = '\0';

            // Copy the IP in the buffer given by the caller
            snprintf(ip, size, "%s", start);

            LOG_INF("IP address: %s", ip);
            ret = 0;
        }
    }

    if (ret != 0)
    {
        LOG_ERR("No IP address found: %s", response);
    }

    return ret;
}

// Ask the modem to not require authentication for the profile
void modem_set_no_auth(int cid)
{
    // Private(s) variables declaration
    char command[32] = {0};
    char response[128] = {0};
    int len = 0;

    // Build the command, example: AT+CGAUTH=1,0
    snprintf(command, sizeof(command), "AT+CGAUTH=%d,0", cid);

    // Empty the UART
    modem_flush();

    // Send the command
    modem_send_at(command);
    k_msleep(500);

    // Get the response
    len = modem_read_response(response, sizeof(response));

    if (len > 0 && strstr(response, "OK") != NULL)
    {
        LOG_INF("Authentication disabled on cid %d", cid);
    }
    else
    {
        LOG_ERR("AT+CGAUTH failed: %s", response);
    }
}


// Ask the modem to switch to data mode (PPP)
int modem_start_ppp(void)
{
    // Private(s) variables declaration
    char response[128] = {0};
    int len = 0;
    int ret;

    // Empty the UART
    modem_flush();

    // Dial the data profile 1
    modem_send_at("ATD*99***1#");
    k_msleep(3000);

    // Get the response
    len = modem_read_response(response, sizeof(response));

    if (len > 0)
    {
        if (strstr(response, "CONNECT") != NULL)
        {
            // The modem is now in data mode
            LOG_INF("PPP: modem in data mode (CONNECT)");
            ret = 1;
        }
        else if (strstr(response, "NO CARRIER") != NULL ||
                 strstr(response, "ERROR") != NULL)
        {
            LOG_ERR("PPP refused: %s", response);
            ret = 0;
        }
        else
        {
            LOG_WRN("Unexpected response: %s", response);
            ret = 0;
        }
    }
    else
    {
        LOG_ERR("No message received");
        ret = 0;
    }
    return ret;
}

// task cauldron just to check if modem 4G function work
void modem_task(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);
    char ip[16];

    modem_init();
    k_sleep(K_SECONDS(1));

    modem_sim_state();
    modem_set_apn(1, "iot.1nce.net");
    modem_set_no_auth(1);

    modem_send_at("AT+CFUN=0");   // radio off
    k_msleep(2000);
    modem_send_at("AT+CFUN=1");   // radio on, re-attach with the new settings

    modem_get_ip(ip, sizeof(ip));

    if (modem_wait_registered(3) == 0) {
        LOG_INF("Registered on the network");
    } else {
        LOG_ERR("Failed to register on the network");
        return;
    }

    LOG_INF("Modem ready for PPP");

    while (1) {
        k_sleep(K_SECONDS(5));
    }
}

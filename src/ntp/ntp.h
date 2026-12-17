#ifndef _NTP_H_
#define _NTP_H_

#define NTP_SERVER "pool.ntp.org"
#define NTP_TIMEOUT_MS 5000U

int ntp_get_time(const char *server, uint32_t timeout_ms, struct sntp_time* ts);

#endif
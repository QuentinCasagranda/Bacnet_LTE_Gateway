#include "rtc_driver.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/net/sntp.h>
#include <zephyr/logging/log.h>
#include "ntp/ntp.h"

LOG_MODULE_REGISTER(rtc_driver, CONFIG_RTC_LOG_LEVEL);

#define RTC_FRANCE_UTC_OFFSET_SEC ((time_t)RTC_FRANCE_UTC_OFFSET_HOURS * 3600)

static const struct device *g_rtc_dev;
static rtc_driver_sync_cb_t g_sync_cb;

void rtc_driver_set_sync_callback(rtc_driver_sync_cb_t cb)
{
	g_sync_cb = cb;
}

bool rtc_time_is_valid(const struct rtc_time *t)
{
    int year = t->tm_year + 1900;

    return (year >= RTC_MIN_VALID_YEAR) && (year <= RTC_MAX_VALID_YEAR) &&
           (t->tm_mon >= 0) && (t->tm_mon <= 11) &&
           (t->tm_mday >= 1) && (t->tm_mday <= 31) &&
           (t->tm_hour >= 0) && (t->tm_hour <= 23) &&
           (t->tm_min >= 0) && (t->tm_min <= 59) &&
           (t->tm_sec >= 0) && (t->tm_sec <= 59);
}

static void tm_to_rtc_time(const struct tm *src_tm, struct rtc_time *out_rtc)
{
	memset(out_rtc, 0, sizeof(*out_rtc));
	out_rtc->tm_sec = src_tm->tm_sec;
	out_rtc->tm_min = src_tm->tm_min;
	out_rtc->tm_hour = src_tm->tm_hour;
	out_rtc->tm_mday = src_tm->tm_mday;
	out_rtc->tm_mon = src_tm->tm_mon;
	out_rtc->tm_year = src_tm->tm_year;
	out_rtc->tm_wday = src_tm->tm_wday;
	out_rtc->tm_yday = src_tm->tm_yday;
	out_rtc->tm_isdst = -1;
}

int rtc_driver_init(void)
{
#if DT_NODE_HAS_STATUS(DT_ALIAS(rtc0), okay)
	g_rtc_dev = DEVICE_DT_GET(DT_ALIAS(rtc0));
#else
	g_rtc_dev = NULL;
	LOG_ERR("Alias rtc0 absent ou desactive dans le DeviceTree");
	return -ENODEV;
#endif

	if (g_rtc_dev == NULL || !device_is_ready(g_rtc_dev)) {
		LOG_ERR("Peripherique RTC non pret");
		return -ENODEV;
	}

	LOG_INF("Module RTC initialise avec succes");
	return 0;
}

bool rtc_driver_is_ready(void)
{
	return (g_rtc_dev != NULL) && device_is_ready(g_rtc_dev);
}

int rtc_driver_apply_timestamp(time_t unix_sec)
{
	struct tm date_utc;
	struct tm date_local;
	struct rtc_time rtc_local;
	time_t local_sec = unix_sec + RTC_FRANCE_UTC_OFFSET_SEC;

	if (gmtime_r(&unix_sec, &date_utc) == NULL || gmtime_r(&local_sec, &date_local) == NULL) {
		LOG_ERR("Erreur lors de la conversion du timestamp UNIX");
		return -EINVAL;
	}

	tm_to_rtc_time(&date_local, &rtc_local);

	LOG_INF("Date UTC : %02d/%02d/%04d | Heure UTC : %02d:%02d:%02d | Heure locale (offset %+dh) : %02d:%02d:%02d",
		date_utc.tm_mday,
		date_utc.tm_mon + 1,
		date_utc.tm_year + 1900,
		date_utc.tm_hour,
		date_utc.tm_min,
		date_utc.tm_sec,
		RTC_FRANCE_UTC_OFFSET_HOURS,
		date_local.tm_hour,
		date_local.tm_min,
		date_local.tm_sec);

	if (!rtc_driver_is_ready()) {
		LOG_ERR("RTC non prete pour l'ecriture de l'heure");
		return -ENODEV;
	}

	int err = rtc_set_time(g_rtc_dev, &rtc_local);
	if (err == 0) {
		LOG_INF("Heure locale envoyee a la puce RTC avec succes");
		if (g_sync_cb != NULL) {
			g_sync_cb();
		}
	} else {
		LOG_ERR("Echec rtc_set_time (erreur %d)", err);
	}

	return err;
}

int rtc_driver_sync_ntp(const char *server, uint32_t timeout_ms)
{
	struct sntp_time ts = {0};
	int ret = ntp_get_time(server, timeout_ms, &ts);
	if (ret < 0){
		LOG_ERR("Error syncronising rtc with ntp");
		return ret;
	}
	LOG_INF("Heure NTP recuperee ! Timestamp UNIX : %llu s", (unsigned long long)ts.seconds);
	return rtc_driver_apply_timestamp((time_t)ts.seconds);
}

int rtc_driver_read_and_log(struct rtc_time *out_time)
{
	struct rtc_time now = {0};
	int ret;

	if (!rtc_driver_is_ready()) {
		LOG_ERR("Peripherique RTC non pret pour la lecture");
		return -ENODEV;
	}

	ret = rtc_get_time(g_rtc_dev, &now);
	if (ret < 0) {
		LOG_ERR("Echec rtc_get_time (err %d)", ret);
		return ret;
	}

	LOG_INF("RTC DS3231 relue : %02d/%02d/%04d %02d:%02d:%02d (jour semaine=%d)",
		now.tm_mday,
		now.tm_mon + 1,
		now.tm_year + 1900,
		now.tm_hour,
		now.tm_min,
		now.tm_sec,
		now.tm_wday);

	if (out_time != NULL) {
		*out_time = now;
	}

	return 0;
}

void rtc_sync_task(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    while(true) {
        if (rtc_driver_is_ready() && rtc_driver_sync_ntp(NULL, 0) == 0) {
            k_sleep(K_HOURS(6));
        } else {
            k_sleep(K_SECONDS(20));
        }
    }
}
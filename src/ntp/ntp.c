
#include <zephyr/net/sntp.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "ntp/ntp.h"


LOG_MODULE_REGISTER(ntp_module, CONFIG_NTP_LOG_LEVEL);

int ntp_get_time(const char *server, uint32_t timeout_ms, struct sntp_time* ts){
    
	const char *target_server = (server != NULL) ? server : NTP_SERVER;
	uint32_t target_timeout = (timeout_ms > 0U) ? timeout_ms : NTP_TIMEOUT_MS;

	LOG_DBG("Interrogation du serveur NTP (%s)...", target_server);
	int ret = sntp_simple(target_server, target_timeout, ts);
	if (ret < 0) {
		LOG_ERR("Erreur requete NTP : %d", ret);
		return ret;
	}
    return 0;
}


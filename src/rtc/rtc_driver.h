#ifndef RTC_DRIVER_H
#define RTC_DRIVER_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include <zephyr/device.h>
#include <zephyr/drivers/rtc.h>

#ifdef __cplusplus
extern "C" {
#endif

/* +1 = heure d'hiver (CET), +2 = heure d'été (CEST) */
#ifndef RTC_FRANCE_UTC_OFFSET_HOURS
#define RTC_FRANCE_UTC_OFFSET_HOURS 1
#endif

#define RTC_MIN_VALID_YEAR 2024
#define RTC_MAX_VALID_YEAR 2099


/**
 * @brief Initialise l'accès au périphérique RTC (alias Devicetree rtc0).
 *
 * @return 0 si le périphérique RTC est prêt, -ENODEV sinon.
 */
int rtc_driver_init(void);

/**
 * @brief Indique si le périphérique RTC est prêt à l'emploi.
 */
bool rtc_driver_is_ready(void);

/**
 * @brief Vérifie que l'heure rtc passé en paramètre est cohérente
 * 
 * @param rtc_time Structure qui contient les informations de la rtc
 * 
 * @retval true si l'heure est cohérente
 * @retval true si l'heure n'est pas cohérente
 */
bool rtc_time_is_valid(const struct rtc_time *t);

/**
 * @brief Convertit un timestamp UNIX (secondes UTC) en heure locale France,
 *        affiche les logs et met à jour la puce RTC si elle est prête.
 *
 * @param unix_sec Timestamp UNIX UTC retourné par SNTP.
 * @return 0 en cas de succès, ou un code d'erreur négatif.
 */
int rtc_driver_apply_timestamp(time_t unix_sec);

/**
 * @brief Interroge un serveur SNTP (réseau déjà connecté par le module Wi-Fi de l'équipe)
 *        et met à jour l'heure de la puce RTC.
 *
 * @param server Nom d'hôte ou IP du serveur NTP (NULL pour utiliser RTC_SNTP_SERVER).
 * @param timeout_ms Timeout en millisecondes (0 pour utiliser RTC_SNTP_TIMEOUT_MS).
 * @return 0 en cas de succès, ou un code d'erreur négatif.
 */
int rtc_driver_sync_ntp(const char *server, uint32_t timeout_ms);

/**
 * @brief Lit l'heure courante depuis la puce RTC et l'affiche dans les logs.
 *
 * @param out_time Pointeur optionnel recevant la structure rtc_time lue.
 * @return 0 en cas de succès, ou un code d'erreur négatif.
 */
int rtc_driver_read_and_log(struct rtc_time *out_time);

/** Callback appele apres chaque mise a l'heure reussie de la puce RTC. */
typedef void (*rtc_driver_sync_cb_t)(void);

/**
 * @brief Enregistre un callback appele apres chaque rtc_set_time() reussi.
 * @param cb Callback (NULL pour le desactiver). Il peut etre appele depuis
 *           n'importe quel thread : il doit rester court et sans blocage.
 */
void rtc_driver_set_sync_callback(rtc_driver_sync_cb_t cb);


void rtc_sync_task(void *p1, void *p2, void *p3);

#ifdef __cplusplus
}
#endif

#endif /* RTC_DRIVER_H */
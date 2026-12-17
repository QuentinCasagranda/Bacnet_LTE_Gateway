#include <errno.h>
#include <stddef.h>
#include <string.h>

#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/util.h>
#include <zephyr/logging/log.h>

#include "fram_driver.h"
#include "main.h"

/* ============================================================
 * CONFIGURATION DU MODULE
 * ============================================================ */

LOG_MODULE_REGISTER(fram_driver, CONFIG_FRAM_LOG_LEVEL);

#define FRAM_MAX_READ_CHUNK 32U

static const struct device *s_fram_bus;
static const struct spi_config *s_fram_cfg;
static fram_state_t g_fram_state EXT_RAM_BSS;

/* ============================================================
 * VERIFICATION DES PARAMETRES
 * ============================================================ */
/**
 * Verifie les parametres d'entree pour les operations FRAM.
 * @param bus Pointeur vers le device SPI de la FRAM.
 * @param cfg Pointeur vers la configuration SPI.
 * @param addr Adresse dans la FRAM.
 * @param len Longueur des donnees.
 * @return 0 en cas de succes, un code d'erreur negatif en cas d'echec.
 */
static int fram_check_params(const struct device *bus,
                             const struct spi_config *cfg,
                             uint16_t addr,
                             size_t len)
{
    if (bus == NULL || cfg == NULL || len == 0U) {
        return -EINVAL;
    }

    if (!device_is_ready(bus)) {
        LOG_ERR("Controleur SPI non pret");
        return -ENODEV;
    }

    /*
     * La FRAM MB85RS256A contient 32768 octets.
     * Derniere adresse valide : 0x7FFF.
     */
    if ((size_t)addr >= FRAM_CAPACITY ||
        len > (FRAM_CAPACITY - (size_t)addr)) {
        LOG_ERR("Acces FRAM hors limites : addr=0x%04X len=%u",
                addr, (unsigned int)len);
        return -EINVAL;
    }
    
    return 0;
}

/* ============================================================
 * ECRITURE SPI FRAM
 * ============================================================ */
/**
 * Ecrit des octets dans la FRAM via SPI.
 * @param bus Pointeur vers le device SPI de la FRAM.
 * @param cfg Pointeur vers la configuration SPI.
 * @param addr Adresse dans la FRAM où écrire.
 * @param data Pointeur vers le buffer d'envoi.
 * @param len Longueur des données à écrire.
 * @return 0 en cas de succes, un code d'erreur negatif en cas d'echec.
 */
int fram_write_addr(const struct device *bus,
                    const struct spi_config *cfg,
                    uint16_t addr,
                    const uint8_t *data,
                    size_t len)
{
    int ret;

    if (data == NULL) {
        return -EINVAL;
    }

    ret = fram_check_params(bus, cfg, addr, len);
    if (ret < 0) {
        return ret;
    }

    /* 1. WRITE ENABLE (WREN) */
    uint8_t wren_cmd = FRAM_CMD_WREN;

    struct spi_buf wren_buf = {
        .buf = &wren_cmd,
        .len = sizeof(wren_cmd),
    };

    struct spi_buf_set wren_set = {
        .buffers = &wren_buf,
        .count = 1,
    };

    ret = spi_write(bus, cfg, &wren_set);
    if (ret < 0) {
        LOG_ERR("Erreur WREN : %d", ret);
        return ret;
    }

    /* 2. COMMANDE WRITE + ADRESSE 16 BITS */
    uint8_t cmd_addr[3] = {
        FRAM_CMD_WRITE,
        (uint8_t)((addr >> 8) & 0xFFU),
        (uint8_t)(addr & 0xFFU),
    };

    struct spi_buf tx_bufs[2] = {
        {
            .buf = cmd_addr,
            .len = sizeof(cmd_addr),
        },
        {
            .buf = (void *)data,
            .len = len,
        },
    };

    struct spi_buf_set tx_set = {
        .buffers = tx_bufs,
        .count = ARRAY_SIZE(tx_bufs),
    };

    ret = spi_write(bus, cfg, &tx_set);
    if (ret < 0) {
        LOG_ERR("Erreur WRITE adresse 0x%04X : %d", addr, ret);
        return ret;
    }

    LOG_INF("FRAM WRITE OK : adresse=0x%04X, taille=%u",
            addr, (unsigned int)len);

    return 0;
}

/* ============================================================
 * LECTURE SPI FRAM
 * ============================================================ */
/**
 * Lit des octets depuis la FRAM via SPI.
 * @param bus Pointeur vers le device SPI de la FRAM.
 * @param cfg Pointeur vers la configuration SPI.
 * @param addr Adresse dans la FRAM à lire.
 * @param data Pointeur vers le buffer de reception.
 * @param len Longueur des données à lire.
 * @return 0 en cas de succes, un code d'erreur negatif en cas d'echec.
 */
int fram_read_addr(const struct device *bus,
                   const struct spi_config *cfg,
                   uint16_t addr,
                   uint8_t *data,
                   size_t len)
{
    int ret;

    if (data == NULL) {
        return -EINVAL;
    }

    ret = fram_check_params(bus, cfg, addr, len);
    if (ret < 0) {
        return ret;
    }

    size_t offset = 0U;

    while (offset < len) {
        size_t chunk = MIN(len - offset, FRAM_MAX_READ_CHUNK);
        uint16_t current_addr = (uint16_t)(addr + offset);

        uint8_t cmd_addr[3] = {
            FRAM_CMD_READ,
            (uint8_t)((current_addr >> 8) & 0xFFU),
            (uint8_t)(current_addr & 0xFFU),
        };

        uint8_t dummy[FRAM_MAX_READ_CHUNK] = {0};

        struct spi_buf tx_bufs[2] = {
            {
                .buf = cmd_addr,
                .len = sizeof(cmd_addr),
            },
            {
                .buf = dummy,
                .len = chunk,
            },
        };

        struct spi_buf_set tx_set = {
            .buffers = tx_bufs,
            .count = ARRAY_SIZE(tx_bufs),
        };

        uint8_t discard[3];

        struct spi_buf rx_bufs[2] = {
            {
                .buf = discard,
                .len = sizeof(discard),
            },
            {
                .buf = data + offset,
                .len = chunk,
            },
        };

        struct spi_buf_set rx_set = {
            .buffers = rx_bufs,
            .count = ARRAY_SIZE(rx_bufs),
        };

        ret = spi_transceive(bus, cfg, &tx_set, &rx_set);
        if (ret < 0) {
            LOG_ERR("Erreur READ adresse 0x%04X : %d",
                    current_addr, ret);
            return ret;
        }

        offset += chunk;
    }

    LOG_INF("FRAM READ OK : adresse=0x%04X, taille=%u",
            addr, (unsigned int)len);

    return 0;
}

/* ============================================================
 * CALCUL CRC16 ET VALEURS PAR DEFAUT
 * ============================================================ */
/**
 * Calcule le CRC16 CCITT-FALSE de l'état global BACnet.
 * @param state Pointeur vers l'état global BACnet.
 * @return Valeur CRC16 calculée.
 */
static uint16_t fram_compute_state_crc16(const fram_state_t *state)
{
    const uint8_t *start = (const uint8_t *)&state->version;
    size_t len = sizeof(*state) - offsetof(fram_state_t, version);

    return crc16_ccitt(0xFFFFU, start, len);
}

/**
 * Initialise l'état global BACnet avec des valeurs par défaut.
 * @param out_state Pointeur vers l'état global BACnet à initialiser.
 */
void fram_state_set_defaults(fram_state_t *out_state)
{
    if (out_state == NULL) {
        return;
    }

    memset(out_state, 0, sizeof(*out_state));
    out_state->magic = FRAM_STATE_MAGIC;
    out_state->version = FRAM_STATE_VERSION;
    out_state->ao_present_value[0] = 0.0f;
    out_state->crc16 = fram_compute_state_crc16(out_state);
}

/* ============================================================
 * SAUVEGARDE / CHARGEMENT DE L'ETAT GLOBAL BACNET
 * ============================================================ */
/**
 * Sauvegarde l'etat global BACnet dans la FRAM.
 * @param bus Pointeur vers le device SPI de la FRAM.
 * @param cfg Pointeur vers la configuration SPI.
 * @param addr Adresse dans la FRAM où sauvegarder l'état.
 * @param state Pointeur vers l'état global BACnet à sauvegarder.
 * @return 0 en cas de succes, un code d'erreur negatif en cas d'echec.
 */
int fram_state_save_all(const struct device *bus,
                        const struct spi_config *cfg,
                        uint16_t addr,
                        fram_state_t *state)
{
    if (state == NULL) {
        return -EINVAL;
    }

    for (size_t c = 0U; c < FRAM_CALENDAR_COUNT; c++) {
        if (state->calendars[c].slot_count > FRAM_MAX_CAL_SLOTS) {
            LOG_ERR("Nombre de creneaux calendrier %u invalide : %u",
                    (unsigned int)c, state->calendars[c].slot_count);
            return -EINVAL;
        }
    }

    state->magic = FRAM_STATE_MAGIC;
    state->version = FRAM_STATE_VERSION;
    state->crc16 = fram_compute_state_crc16(state);

    LOG_INF("Sauvegarde etat FRAM : taille=%u octets, adresse=0x%04X, CRC16=0x%04X",
            (unsigned int)sizeof(*state), addr, state->crc16);

    return fram_write_addr(bus, cfg, addr, (const uint8_t *)state, sizeof(*state));
}

/**
 * Charge l'etat global BACnet depuis la FRAM.
 * @param bus Pointeur vers le device SPI de la FRAM.
 * @param cfg Pointeur vers la configuration SPI.
 * @param addr Adresse dans la FRAM où charger l'état.
 * @param out_state Pointeur vers l'état global BACnet à remplir.
 * @return 0 en cas de succes, un code d'erreur negatif en cas d'echec. 
 */

int fram_state_load_all(const struct device *bus,
                        const struct spi_config *cfg,
                        uint16_t addr,
                        fram_state_t *out_state)
{
    if (out_state == NULL) {
        return -EINVAL;
    }

    fram_state_t candidate;
    memset(&candidate, 0, sizeof(candidate));

    int ret = fram_read_addr(bus, cfg, addr, (uint8_t *)&candidate, sizeof(candidate));
    if (ret < 0) {
        fram_state_set_defaults(out_state);
        return ret;
    }

    if (candidate.magic != FRAM_STATE_MAGIC) {
        LOG_WRN("Magic FRAM invalide : 0x%08X (attendu 0x%08X)",
                candidate.magic, FRAM_STATE_MAGIC);
        fram_state_set_defaults(out_state);
        return -EILSEQ;
    }

    if (candidate.version != FRAM_STATE_VERSION) {
        LOG_WRN("Version structure FRAM invalide : %u (attendu %u)",
                candidate.version, FRAM_STATE_VERSION);
        fram_state_set_defaults(out_state);
        return -EPROTONOSUPPORT;
    }

    uint16_t expected_crc = fram_compute_state_crc16(&candidate);
    if (candidate.crc16 != expected_crc) {
        LOG_ERR("CRC16 FRAM invalide : lu=0x%04X, attendu=0x%04X",
                candidate.crc16, expected_crc);
        fram_state_set_defaults(out_state);
        return -EBADMSG;
    }

    for (size_t c = 0U; c < FRAM_CALENDAR_COUNT; c++) {
        if (candidate.calendars[c].slot_count > FRAM_MAX_CAL_SLOTS) {
            LOG_ERR("Slot_count calendrier %u corrompu : %u",
                    (unsigned int)c, candidate.calendars[c].slot_count);
            fram_state_set_defaults(out_state);
            return -EBADMSG;
        }
    }

    *out_state = candidate;

    LOG_INF("Restauration etat FRAM OK : taille=%u octets, CRC16=0x%04X",
            (unsigned int)sizeof(*out_state), out_state->crc16);

    return 0;
}

/* ============================================================
 * API APPLICATIVE POUR LE PROJET D'EQUIPE
 * ============================================================ */

 /**
  * Initialise le module FRAM et restaure l'etat global BACnet depuis la FRAM.
  * Si la FRAM est vide ou corrompue, l'etat global est initialise avec des valeurs par defaut et sauvegarde dans la FRAM.
  * @param bus Pointeur vers le device SPI de la FRAM.
  * @param cfg Pointeur vers la configuration SPI.
  * @return 0 en cas de succes, un code d'erreur negatif en cas d'echec.    
  */
int fram_app_init(const struct device *bus, const struct spi_config *cfg)
{
    if (bus == NULL || cfg == NULL) {
        return -EINVAL;
    }

    if (!device_is_ready(bus)) {
        LOG_ERR("Controleur SPI non pret");
        return -ENODEV;
    }

    if (cfg->cs.cs_is_gpio && !gpio_is_ready_dt(&cfg->cs.gpio)) {
        LOG_ERR("Broche CS non prete");
        return -ENODEV;
    }

    s_fram_bus = bus;
    s_fram_cfg = cfg;

    int ret = fram_state_load_all(s_fram_bus, s_fram_cfg,
                                  FRAM_STATE_BASE_ADDR, &g_fram_state);
    if (ret == 0) {
        LOG_INF("Etat global BACnet restaure depuis la FRAM");
        return 0;
    }

    if (ret == -EILSEQ ||
        ret == -EBADMSG ||
        ret == -EPROTONOSUPPORT) {
        LOG_WRN("Aucun etat FRAM valide (code %d) : initialisation par defaut...", ret);
        fram_state_set_defaults(&g_fram_state);
        return app_fram_save_state();
    }

    LOG_ERR("Erreur materielle / SPI pendant la lecture FRAM : %d", ret);
    return ret;
}

/**
 * Retourne un pointeur vers l'etat global BACnet en memoire.
 * @return Pointeur vers l'etat global BACnet.
 */
fram_state_t *fram_app_get_state(void)
{
    return &g_fram_state;
}

/**
 * Sauvegarde l'etat global BACnet dans la FRAM.
 * @return 0 en cas de succes, un code d'erreur negatif en cas d'echec. 
 */
int app_fram_save_state(void)
{
    if (s_fram_bus == NULL || s_fram_cfg == NULL) {
        LOG_ERR("Module FRAM non initialise (appeler fram_app_init)");
        return -EAGAIN;
    }

    int ret = fram_state_save_all(s_fram_bus, s_fram_cfg,
                                  FRAM_STATE_BASE_ADDR, &g_fram_state);
    if (ret < 0) {
        LOG_ERR("Echec sauvegarde etat global FRAM : %d", ret);
        return ret;
    }

    return 0;
}


/**
 * Affiche un résumé de l'état global FRAM.
 * @param st Pointeur vers l'état global FRAM à afficher.   
 */
void fram_log_state_summary(const fram_state_t *st)
{
    if (st == NULL) {
        return;
    }

    LOG_INF("------------------------------------");
    LOG_INF("ETAT GLOBAL FRAM (%u octets)", (unsigned int)sizeof(*st));
    LOG_INF("BO[0] = %u | BI[0] = %u | AO[0] = %.2f",
            (unsigned int)st->bo_present_value[0],
            (unsigned int)st->bi_present_value[0],
            (double)st->ao_present_value[0]);
    LOG_INF("Calendrier 1 : %u creneau(x) | Calendrier 2 : %u creneau(x)",
            st->calendars[0].slot_count,
            st->calendars[1].slot_count);
    LOG_INF("------------------------------------");
}
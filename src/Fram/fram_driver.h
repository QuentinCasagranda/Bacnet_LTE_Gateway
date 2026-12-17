#ifndef FRAM_DRIVER_H_
#define FRAM_DRIVER_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/drivers/spi.h>

/* ============================================================
 * COMMANDES SPI FRAM MB85RS256A
 * ============================================================ */

#define FRAM_CMD_WREN         0x06U
#define FRAM_CMD_WRITE        0x02U
#define FRAM_CMD_READ         0x03U

/* Capacite : 256 Kbits = 32 Ko */
#define FRAM_CAPACITY         32768U
#define FRAM_STATE_BASE_ADDR  0x0000U

/* ============================================================
 * ETAT GLOBAL PERSISTANT BACNET (BO, BI, AO + 2 CALENDRIERS)
 * ============================================================ */

#define FRAM_STATE_MAGIC      0x42414331U /* "BAC1" */
#define FRAM_STATE_VERSION    4U          /* Version 4 :instances d'objets persistes*/

#define FRAM_MAX_BO           20U
#define FRAM_MAX_BI           20U
#define FRAM_MAX_AO           20U
#define FRAM_MAX_CAL_SLOTS    16U
#define FRAM_CALENDAR_COUNT   20U

typedef struct {
    uint8_t  start_hour;
    uint8_t  start_min;
    uint8_t  end_hour;
    uint8_t  end_min;
    uint16_t day_mask;
    bool     active;
} fram_cal_slot_t;

typedef struct {
    uint8_t         slot_count;
    uint8_t         reserved[3];
    fram_cal_slot_t slots[FRAM_MAX_CAL_SLOTS];
} fram_calendar_t;

typedef struct {
    uint32_t        magic;
    uint16_t        crc16;
    uint16_t        version;

    bool            bo_present_value[FRAM_MAX_BO];
    bool            bi_present_value[FRAM_MAX_BI];
    float           ao_present_value[FRAM_MAX_AO];

    fram_calendar_t calendars[FRAM_CALENDAR_COUNT];
    /* v4 : objets BACnet crees (slot -> instance) */
    bool            bo_used[FRAM_MAX_BO];
    uint32_t        bo_instance[FRAM_MAX_BO];
    bool            bi_used[FRAM_MAX_BI];
    uint32_t        bi_instance[FRAM_MAX_BI];
    bool            ao_used[FRAM_MAX_AO];
    uint32_t        ao_instance[FRAM_MAX_AO];
    bool            cal_used[FRAM_CALENDAR_COUNT];      /* slots Schedule */
    uint32_t        cal_instance[FRAM_CALENDAR_COUNT];
    
} __attribute__((packed)) fram_state_t;

/* ============================================================
 * FONCTIONS BAS NIVEAU : ACCES SPI FRAM
 * ============================================================ */

int fram_write_addr(const struct device *bus,
                    const struct spi_config *cfg,
                    uint16_t addr,
                    const uint8_t *data,
                    size_t len);

int fram_read_addr(const struct device *bus,
                   const struct spi_config *cfg,
                   uint16_t addr,
                   uint8_t *data,
                   size_t len);

/* ============================================================
 * FONCTIONS HAUT NIVEAU : SAUVEGARDE / CHARGEMENT GLOBAL
 * ============================================================ */

void fram_state_set_defaults(fram_state_t *out_state);

int fram_state_save_all(const struct device *bus,
                        const struct spi_config *cfg,
                        uint16_t addr,
                        fram_state_t *state);

int fram_state_load_all(const struct device *bus,
                        const struct spi_config *cfg,
                        uint16_t addr,
                        fram_state_t *out_state);

/* ============================================================
 * API APPLICATIVE POUR LE PROJET D'EQUIPE (SANS main.c DE TEST)
 * ============================================================ */

int fram_app_init(const struct device *bus, const struct spi_config *cfg);
fram_state_t *fram_app_get_state(void);
int app_fram_save_state(void);
void fram_log_state_summary(const fram_state_t *st);

#endif /* FRAM_DRIVER_H_ */
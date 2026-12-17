/**
 * @file
 * @brief BACnet Stack sample Lighting Supervisor (B-LS) main file
 *        + persistance FRAM des objets BACnet + horloge RTC DS3231
 * @author Steve Karg <skarg@users.sourceforge.net>
 * @date November 2024
 * @copyright SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/random/random.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/drivers/spi.h>
#include <stdint.h>
#include <stdlib.h>
/*-----*/
#include <zephyr/drivers/spi.h>
#include "Fram/fram_driver.h"
#include "Fram/bacnet_server.h"
/* ----  */
#include "main.h"
#include "Rtc/rtc_driver.h"
#include "Fram/fram_driver.h"
#include "Fram/bacnet_server.h"
#include "hardware/gpios.h"
#include "bacnet/schedules_operations.h"
#ifdef CONFIG_CUSTOM_ANALOG_OUTPUT
#include "analog_output.h"
#endif
#ifdef CONFIG_CUSTOM_BINARY_OUTPUT
#include "binary_output.h"
#endif
#ifdef CONFIG_CUSTOM_BINARY_INPUT
#include "binary_input.h"
#endif
/* BACnet Stack defines - first */
#include "bacnet/bacdef.h"
/* BACnet Stack core API */
#include "bacnet/version.h"
#include "bacnet/datetime.h"
#include "bacnet/basic/services.h"
#include "bacnet/basic/sys/mstimer.h"
#include "bacnet/basic/sys/linear.h"
/* BACnet Stack basic device API -
   see bacnet/basic/server/bacnet_device.c for details */
#include "bacnet/basic/object/device.h"
/* BACnet Stack basic objects enabled in prj.conf */
#include "bacnet/basic/object/bv.h"
#include "bacnet/basic/object/av.h"
#include "bacnet/basic/object/schedule.h"
#if (BACNET_PROTOCOL_REVISION >= 17)
#include "bacnet/basic/object/netport.h"
#endif
#include "bacnet/basic/server/bacnet_basic.h"
#include "bacnet/basic/server/bacnet_port.h"
/* BACnet Stack Zephyr services */
#include <bacnet_settings/bacnet_settings.h>
#include <bacnet_osif/bacnet_reinit.h>
/* Logging module registration is already done in ports/zephyr/main.c */
#include <bacnet_osif/bacnet_log.h>
LOG_MODULE_DECLARE(bacnet, CONFIG_BACNETSTACK_LOG_LEVEL);

/* Default values before we get the device instance and name from settings */
static const uint32_t Device_Instance = CONFIG_BACNET_DEVICE_ID;
static const char *Device_Name = "BACnet GateWay";
/* instances for our objects */
static const uint32_t Analog_Value_Instance = 0;
static const uint32_t Binary_Value_Instance = 0;
static const uint32_t Schedule_Instance = 0;

/* FRAM MB85RS256A : noeud "fram" declare dans l'overlay (sur spi2) */
static const struct spi_dt_spec fram_spi =
    SPI_DT_SPEC_GET(DT_NODELABEL(fram), SPI_WORD_SET(8) | SPI_TRANSFER_MSB);

/* Annee minimale consideree comme valide pour l'heure lue dans la RTC */
#define RTC_MIN_VALID_YEAR 2024
#define RTC_MAX_VALID_YEAR 2099

/* Vrai si la date/heure lue dans la RTC est plausible */
static bool rtc_time_is_valid(const struct rtc_time *t)
{
    int year = t->tm_year + 1900;

    return (year >= RTC_MIN_VALID_YEAR) && (year <= RTC_MAX_VALID_YEAR) &&
           (t->tm_mon >= 0) && (t->tm_mon <= 11) &&
           (t->tm_mday >= 1) && (t->tm_mday <= 31) &&
           (t->tm_hour >= 0) && (t->tm_hour <= 23) &&
           (t->tm_min >= 0) && (t->tm_min <= 59) &&
           (t->tm_sec >= 0) && (t->tm_sec <= 59);
}

/* Demande de remise a l'heure de l'horloge BACnet (positionnee par le callback
 * de synchronisation NTP, consommee dans la tache BACnet). */
static atomic_t s_clock_resync_pending = ATOMIC_INIT(0);

/**
 * @brief Met l'horloge de la pile BACnet a l'heure locale de la puce RTC.
 * @return 0 en cas de succes, un code d'erreur negatif sinon
 *         (-ENODEV RTC absente, -ERANGE heure RTC invalide).
 * @note A appeler depuis la tache BACnet (ou avant son demarrage).
 */
static int bacnet_clock_set_from_rtc(void)
{
    struct rtc_time now = { 0 };
    BACNET_DATE bdate;
    BACNET_TIME btime;
    int ret;

    if (!rtc_driver_is_ready()) {
        return -ENODEV;
    }

    ret = rtc_driver_read_and_log(&now);
    if (ret < 0) {
        return ret;
    }

    if (!rtc_time_is_valid(&now)) { 
        LOG_WRN("Heure RTC invalide (annee %d) : horloge BACnet non modifiee",
                now.tm_year + 1900);
        return -ERANGE;
    }

    datetime_set_date(&bdate, (uint16_t)(now.tm_year + 1900),
                      (uint8_t)(now.tm_mon + 1), (uint8_t)now.tm_mday);
    datetime_set_time(&btime, (uint8_t)now.tm_hour, (uint8_t)now.tm_min,
                      (uint8_t)now.tm_sec, 0);
    datetime_timesync(&bdate, &btime, false);

    LOG_INF("Horloge BACnet mise a l'heure RTC : %04d-%02d-%02d %02d:%02d:%02d",
            now.tm_year + 1900, now.tm_mon + 1, now.tm_mday,
            now.tm_hour, now.tm_min, now.tm_sec);
    return 0;
}

void app_request_bacnet_clock_resync(void)
{
    atomic_set(&s_clock_resync_pending, 1);
}

static void BACnet_Lighting_Device_Coldstart_Callback(void *context)
{
    int err;

    (void)context;
    LOG_INF("COLDSTART: Clearing BACnet settings...");
    err = bacnet_settings_clear();
    if (err < 0) {
        LOG_ERR("COLDSTART: Failed to clear BACnet settings: %d", err);
    } else {
        LOG_INF("COLDSTART: Successfully cleared BACnet settings");
    }
}

/**
 * @brief Callback data for WriteProperty restore iterator
 * @param write_function The WriteProperty function to call
 * @param context The context to pass to the WriteProperty function
 * @return true if the WriteProperty succeeded
 */
static bool
Settings_Restore_Callback(BACNET_WRITE_PROPERTY_DATA *wp_data, void *context)
{
    (void)context;
    return Device_Write_Property(wp_data);
}

/**
 * @brief BACnet Project Initialization Handler
 * @param context [in] The context to pass to the callback function
 * @note This is called from the BACnet task
 */
static void BACnet_Device_Init_Handler(void *context)
{
    BACNET_TIME start;
    BACNET_TIME end;
    BACNET_PRIMITIVE_DATA_VALUE value = {
        .type.Enumerated = BINARY_INACTIVE,
        .tag = BACNET_APPLICATION_TAG_ENUMERATED,
    };

    int ret;

    (void)context;
    LOG_INF("BACnet Stack Initialized");
    /* initialize objects with default values for this basic sample */
    Device_Set_Object_Instance_Number(Device_Instance);
    Device_Object_Name_ANSI_Init(Device_Name);
    /* lighting output object */
    Binary_Value_Create(Binary_Value_Instance);
    Binary_Value_Name_Set(Binary_Value_Instance, "Binary-Value-1");
    /* binary lighting output object */
    Analog_Value_Create(Analog_Value_Instance);
    Analog_Value_Name_Set(Analog_Value_Instance, "Analog-Value-1");
    Analog_Value_Description_Set(Analog_Value_Instance, "an analog value object to store an analog value");

    Schedule_Create(Schedule_Instance);
    Schedule_Name_Set(Schedule_Instance, "Schedule-1");
    for (uint8_t j = 0; j < 7; j++)
    {
        for (uint8_t i = 0; i < 6; i++)
        {
            datetime_set_time(&start, 15, 10*i, 0, 0);

            datetime_set_time(&end, 15, 10*i+5, 0, 0);

            ret = schedule_add_weekly_event(start, end, value, j, Schedule_Instance);
            if (ret < 0)
            {
                LOG_ERR("error %i", ret);
            }

        }
    }
    // Schedule_Weekly_Schedule_Set(Schedule_Instance, 3, &entry);
    // Schedule_Weekly_Schedule_Time_Value_Set(Schedule_Instance, 3, 1, &entry2.Time_Value);
    // Schedule_Weekly_Schedule_Set(Schedule_Instance, 3, &entry2);
    uint32_t object_instance = bo_0_api->get_bacid(bo_0);
    Schedule_link_to_object_property(Schedule_Instance, object_instance, OBJECT_BINARY_OUTPUT, PROP_PRESENT_VALUE);

    /* recree les objets sauvegardes en FRAM (BO/BI/AO/Schedule crees par le
       reseau), APRES les objets par defaut et AVANT le rejeu des settings */
    bacnet_server_restore_objects();

    /* restore any property values previously stored via WriteProperty */
    bacnet_settings_init();
    bacnet_settings_write_property_restore(&Settings_Restore_Callback, NULL);
    /* writable property values are stored with WriteProperty.
       Set this callback after restore to prevent recursion. */
    bacnet_basic_store_callback_set(bacnet_settings_basic_store);
    /* initialize timesync callback function. */
    /* local time and date */
    apdu_set_unconfirmed_handler(SERVICE_UNCONFIRMED_TIME_SYNCHRONIZATION, handler_timesync);
    handler_timesync_set_callback_set(datetime_timesync);
    datetime_init();
    /* horloge BACnet = heure locale de la RTC (apres datetime_init) */
    (void)bacnet_clock_set_from_rtc();
    /* done */
    LOG_INF("BACnet Device ID: %u", Device_Object_Instance_Number());
    /* set the BACnet Basic Task device object timer for lighting output use */
    bacnet_basic_task_object_timer_set(10UL);
    bacnet_reinitialize_device_init(CONFIG_BACNET_REINIT_REBOOT_DELAY);
    srand(sys_rand32_get());
}

/**
 * @brief BACnet Project Task Handler
 * @param context [in] The context to pass to the callback function
 * @note This is called from the BACnet task
 */
static void BACnet_Device_Task_Handler(void *context)
{
    /* Nouvelle heure NTP ecrite dans la RTC : on remet l'horloge BACnet a l'heure */
    if (atomic_cas(&s_clock_resync_pending, 1, 0)) {
        (void)bacnet_clock_set_from_rtc();
    }

    bacnet_reinitialize_device_task(
        BACnet_Lighting_Device_Coldstart_Callback, context);
}

#define NTP_THREAD_STACK_SIZE 4096

/* Tente une synchro NTP toutes les 20 s jusqu'au succes, puis toutes les 6 h */
static void ntp_thread_fn(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    k_sleep(K_SECONDS(20));   /* laisse le Wi-Fi se connecter */
    for (;;) {
        if (rtc_driver_is_ready() && rtc_driver_sync_ntp(NULL, 0) == 0) {
            k_sleep(K_HOURS(6));
        } else {
            k_sleep(K_SECONDS(20));
        }
    }
}

K_THREAD_DEFINE(ntp_tid, NTP_THREAD_STACK_SIZE, ntp_thread_fn,
                NULL, NULL, NULL, 10, 0, 0);

int main(void)
{

    bool port_initialized = false;
    int err;

    LOG_INF("BACnet Device: %s", Device_Name);
    LOG_INF("BACnet Stack Version " BACNET_VERSION_TEXT);
    LOG_INF("BACnet Stack Max APDU: %d", MAX_APDU);
/* ----- FRAM SPI specification ----- */
    int err = fram_app_init(fram_spi.bus, &fram_spi.config);
    if (err < 0) {
        LOG_ERR("FRAM init KO: %d", err);
    }
    err = bacnet_server_init();
    if (err < 0) {
      LOG_ERR("bacnet_server init KO: %d", err);
    }
/* ---- */
    bacnet_basic_init_callback_set(BACnet_Device_Init_Handler, NULL);
    bacnet_basic_task_callback_set(BACnet_Device_Task_Handler, NULL);

    /* Initialisation de la FRAM (persistance des objets BACnet) :
       doit etre faite AVANT bacnet_basic_init() */
    err = fram_app_init(fram_spi.bus, &fram_spi.config);
    if (err < 0) {
        LOG_ERR("FRAM init KO: %d", err);
    }
    err = bacnet_server_init();
    if (err < 0) {
        LOG_ERR("bacnet_server init KO: %d", err);
    }

    /* Initialisation du module RTC DS3231 */
    rtc_driver_set_sync_callback(app_request_bacnet_clock_resync);
    if (rtc_driver_init() == 0) {
        LOG_INF("RTC DS3231 disponible");

        /* Lecture de l'heure conservee au demarrage */
        rtc_driver_read_and_log(NULL);
    } else {
        LOG_WRN("RTC indisponible - fonctionnement BACnet maintenu");
    }

    bacnet_basic_init();
    for (;;) {
        k_sleep(K_MSEC(CONFIG_BACNET_BASIC_SERVER_KSLEEP));
        bacnet_basic_task();
        if (port_initialized) {
            bacnet_port_task();
        } else {
            port_initialized = bacnet_port_init();

        }
    }

    return 0;
}
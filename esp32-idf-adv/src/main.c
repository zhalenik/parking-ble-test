#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_err.h"
#include "esp_pm.h"
#include "esp_bt.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#if !CONFIG_BT_CTRL_MODEM_SLEEP || !CONFIG_PM_ENABLE || !CONFIG_FREERTOS_USE_TICKLESS_IDLE
#error "Power saving must be compiled in; remove generated sdkconfig and rebuild."
#endif
#if !CONFIG_BT_CTRL_LPCLK_SEL_MAIN_XTAL || !CONFIG_BT_CTRL_MAIN_XTAL_PU_DURING_LIGHT_SLEEP
#error "Use ESP32-C3 main crystal for BLE power saving."
#endif
#ifndef BEACON_GATT
#error "Select beacon role in platformio.ini"
#endif
#ifndef BEACON_TX_POWER
#define BEACON_TX_POWER ESP_PWR_LVL_P12
#endif
#ifndef BEACON_ADV_UNITS
#error "Set advertising interval in units of 0.625 ms"
#endif
#ifndef IBEACON_MEASURED_RSSI
#define IBEACON_MEASURED_RSSI -50
#endif

_Static_assert(BEACON_ADV_UNITS >= (BEACON_GATT ? 32 : 160) && BEACON_ADV_UNITS <= 16384, "Invalid legacy advertising interval");
_Static_assert(IBEACON_MEASURED_RSSI >= -127 && IBEACON_MEASURED_RSSI <= 20, "Invalid measured RSSI");
static const char *TAG = "parking";
static uint8_t own_addr_type;
static void advertise(void);

// 31-byte legacy ADV: Flags, complete 128-bit service UUID, private test manufacturer data.
// 0xffff is for internal testing, not a production company identifier.
// Manufacturer data: ff ff 50 01 + unsigned 32-bit beacon number (big-endian).
#ifndef ADV_BEACON_NUMBER
#define ADV_BEACON_NUMBER 1
#endif
_Static_assert(ADV_BEACON_NUMBER > 0, "Beacon number must be positive");
static const uint8_t payload[] = {
    0x02,0x01,0x06, 0x11,0x07,
    0x10,0x7b,0xa1,0xd4,0xd4,0x31,0xf8,0x93,0x51,0x47,0x3a,0xe2,0x8d,0x1c,0xec,0xc6,
    0x09,0xff,0xff,0xff,0x50,0x01,
    (uint8_t)((uint32_t)ADV_BEACON_NUMBER >> 24),
    (uint8_t)((uint32_t)ADV_BEACON_NUMBER >> 16),
    (uint8_t)((uint32_t)ADV_BEACON_NUMBER >> 8),
    (uint8_t)ADV_BEACON_NUMBER
};
_Static_assert(sizeof(payload) == 31, "Legacy advertising payload size");

static void check_ble(int rc, const char *what) {
    if (rc != 0) {
        ESP_LOGE(TAG, "%s failed: %d", what, rc);
        abort();
    }
}
static int gap_event(struct ble_gap_event *event, void *arg) {
    switch (event->type) {
        case BLE_GAP_EVENT_ADV_COMPLETE:
            advertise();
            break;
        default:
            break;
    }
    return 0;
}

static void advertise(void) {
    if (ble_gap_adv_active()) return;
    ESP_ERROR_CHECK(esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_ADV, BEACON_TX_POWER));
    check_ble(ble_gap_adv_set_data(payload, sizeof(payload)), "adv data");
    struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_NON,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
        .itvl_min = BEACON_ADV_UNITS,
        .itvl_max = BEACON_ADV_UNITS,
    };
    check_ble(ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER,
                               &params, gap_event, NULL), "adv start");
    esp_power_level_t actual = esp_ble_tx_power_get(ESP_BLE_PWR_TYPE_ADV);
    if (actual != BEACON_TX_POWER) {
        ESP_LOGE(TAG, "TX power readback mismatch: %d != %d", (int)actual, (int)BEACON_TX_POWER);
        abort();
    }
}
static void on_sync(void) {
    check_ble(ble_hs_util_ensure_addr(0), "ensure address");
    check_ble(ble_hs_id_infer_auto(0, &own_addr_type), "infer address");
    ESP_ERROR_CHECK(esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_DEFAULT, BEACON_TX_POWER));
    advertise();
}
static void on_reset(int reason) {
    ESP_LOGW(TAG, "NimBLE reset %d; will advertise after sync", reason);
}
static void host_task(void *arg) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}
void app_main(void) {
    // GPIO8 is an active-low blue LED on the tested SuperMini boards.
    gpio_reset_pin(GPIO_NUM_8);
    ESP_ERROR_CHECK(gpio_set_direction(GPIO_NUM_8, GPIO_MODE_OUTPUT));
    gpio_set_level(GPIO_NUM_8, 1);

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    esp_pm_config_t pm = {
        .max_freq_mhz = 80, .min_freq_mhz = 40, .light_sleep_enable = true
    };
    ESP_ERROR_CHECK(esp_pm_configure(&pm));
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    nimble_port_freertos_init(host_task);
    // No periodic loop, logging or LED heartbeat to obstruct automatic sleep.
}

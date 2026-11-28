#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_err.h"
#include "esp_system.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "esp_bt.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"

#if !CONFIG_BT_CTRL_MODEM_SLEEP || !CONFIG_PM_ENABLE || !CONFIG_FREERTOS_USE_TICKLESS_IDLE
#error "Power saving must be enabled in sdkconfig; delete stale generated sdkconfig and rebuild."
#endif
#if !CONFIG_BT_CTRL_LPCLK_SEL_MAIN_XTAL || !CONFIG_BT_CTRL_MAIN_XTAL_PU_DURING_LIGHT_SLEEP
#error "Use main crystal configuration for this board."
#endif

#define LED GPIO_NUM_8
#define STAGE_US (45000LL * 1000)
static SemaphoreHandle_t sync_sem;
static uint8_t own_addr_type;
static bool advertising;
#ifndef TX_MAX_DBM
#define TX_MAX_DBM 18
#endif
static const struct { int dbm; esp_power_level_t level; } powers[] = {
    {-12, ESP_PWR_LVL_N12}, {-6, ESP_PWR_LVL_N6},
    {0, ESP_PWR_LVL_N0}, {3, ESP_PWR_LVL_P3},
    {6, ESP_PWR_LVL_P6}, {9, ESP_PWR_LVL_P9},
    {12, ESP_PWR_LVL_P12}, {15, ESP_PWR_LVL_P15},
    {18, ESP_PWR_LVL_P18}, {20, ESP_PWR_LVL_P20},
};

static void require_nimble(int rc, const char *op) {
    if (rc != 0) {
        printf("FATAL: %s rc=%d\n", op, rc);
        fflush(stdout);
        abort();
    }
}

static void pm(int max_mhz, int min_mhz, bool light) {
    esp_pm_config_t cfg = {
        .max_freq_mhz = max_mhz,
        .min_freq_mhz = min_mhz,
        .light_sleep_enable = light,
    };
    ESP_ERROR_CHECK(esp_pm_configure(&cfg));
    printf("PM configured: min=%d max=%d light=%d\n", min_mhz, max_mhz, light);
}

static void on_sync(void) {
    require_nimble(ble_hs_util_ensure_addr(0), "ensure address");
    require_nimble(ble_hs_id_infer_auto(0, &own_addr_type), "infer address");
    xSemaphoreGive(sync_sem);
}
static void on_reset(int reason) {
    printf("FATAL: NimBLE reset reason=%d\n", reason);
    fflush(stdout);
    abort();
}
static void host_task(void *arg) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}
static void init_ble(void) {
    sync_sem = xSemaphoreCreateBinary();
    configASSERT(sync_sem);
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    nimble_port_freertos_init(host_task);
    if (xSemaphoreTake(sync_sem, pdMS_TO_TICKS(10000)) != pdTRUE) {
        printf("FATAL: BLE sync timeout\n");
        fflush(stdout);
        abort();
    }
}
static int gap_event(struct ble_gap_event *event, void *arg) {
    return 0;
}
static void start_adv(esp_power_level_t level, int dbm) {
    const uint16_t units = 256;
    if (advertising) {
        require_nimble(ble_gap_adv_stop(), "stop advertising");
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    ESP_ERROR_CHECK(esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_ADV, level));
    // Same payload as the previous diagnostic; no parking UUID.
    const uint8_t payload[] = {
        2, 0x01, 0x06,
        11, 0x09, 'P','O','W','E','R','-','D','I','A','G'
    };
    require_nimble(ble_gap_adv_set_data(payload, sizeof(payload)), "set payload");
    struct ble_gap_adv_params p = {
        .conn_mode = BLE_GAP_CONN_MODE_NON,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
        .itvl_min = units, .itvl_max = units
    };
    require_nimble(ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER,
                                    &p, gap_event, NULL), "start advertising");
    advertising = true;
    esp_power_level_t actual = esp_ble_tx_power_get(ESP_BLE_PWR_TYPE_ADV);
    printf("TX requested=%+d dBm enum=%d readback=%d\n", dbm, (int)level, (int)actual);
    if (actual != level) {
        printf("FATAL: controller readback mismatch\n");
        fflush(stdout);
        abort();
    }
}

static void flash_stage(unsigned n) {
    for (unsigned i = 0; i < n; ++i) {
        gpio_set_level(LED, 0);
        vTaskDelay(pdMS_TO_TICKS(100));
        gpio_set_level(LED, 1);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}
static void wait_until(int64_t deadline) {
    while (1) {
        int64_t left = deadline - esp_timer_get_time();
        if (left <= 0) return;
        // Block for the entire measurement window, not a periodic polling loop.
        uint32_t ms = (uint32_t)((left + 999) / 1000);
        vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1));
    }
}

void app_main(void) {
    gpio_reset_pin(LED);
    ESP_ERROR_CHECK(gpio_set_direction(LED, GPIO_MODE_OUTPUT));
    gpio_set_level(LED, 1);
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    printf("ESP-IDF=%s; NimBLE TX power sweep\n", esp_get_idf_version());
    printf("BLE 160 ms; modem sleep + auto light sleep; CPU 40-80 MHz\n");
    unsigned count = 0;
    while (count < sizeof(powers)/sizeof(powers[0]) && powers[count].dbm <= TX_MAX_DBM) ++count;
    configASSERT(count > 0);
    pm(80,40,true);
    init_ble();
    printf("%u x 45 seconds; maximum requested %+d dBm\n", count, powers[count-1].dbm);
    for (unsigned i=0; i<count; ++i) {
        int64_t start = esp_timer_get_time();
        printf("\nSTAGE %u/%u: TX %+d dBm\n", i+1, count, powers[i].dbm);
        start_adv(powers[i].level, powers[i].dbm);
        flash_stage(i+1);
        printf("MEASURE NOW; no further logging until next stage\n");
        fflush(stdout);
        wait_until(start + STAGE_US);
    }
    // Restore a safe reference power; never leave maximum power running indefinitely.
    start_adv(ESP_PWR_LVL_N0, 0);
    printf("DONE; TX restored to 0 dBm. Reset to repeat.\n");
    fflush(stdout);
    // app_main returns; idle task can enter light sleep.
}

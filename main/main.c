/* ─────────────────────────────────────────────────────────────
 *  main.c — Homelab Monitor
 *  Guition JC-ESP32P4-M3-DEV  |  ESP-IDF 5.3+ + LVGL 9.x
 *
 *  Fluxo:
 *   1. NVS init
 *   2. Display init (MIPI-DSI + LVGL)
 *   3. Wi-Fi connect (via C6 coprocessor)
 *   4. MQTT connect + subscribe
 * ───────────────────────────────────────────────────────────── */

#include "nvs_flash.h"
#include "esp_log.h"
#include "display.h"
#include "wifi_manager.h"
#include "mqtt_manager.h"

static const char *TAG = "main";

void app_main(void)
{
    ESP_LOGI(TAG, "=== Homelab Monitor iniciando ===");

    /* NVS (necessário para Wi-Fi) */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* Display + UI */
    ESP_ERROR_CHECK(display_init());

    /* Wi-Fi */
    wifi_manager_init(); /* não fatal se falhar — tenta reconectar */

    /* MQTT */
    ESP_ERROR_CHECK(mqtt_manager_init());

    ESP_LOGI(TAG, "Sistema pronto. Aguardando mensagens MQTT...");
}

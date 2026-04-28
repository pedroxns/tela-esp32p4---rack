#pragma once
#include "esp_err.h"

/**
 * @brief Inicializa e conecta ao Wi-Fi.
 *        Bloqueia até conectar ou falhar (WIFI_MAX_RETRY tentativas).
 * @return ESP_OK se conectado, ESP_FAIL se falhou.
 */
esp_err_t wifi_manager_init(void);

/**
 * @brief Retorna o IP atual como string (ex: "192.168.1.42")
 *        ou NULL se desconectado.
 */
const char *wifi_manager_get_ip(void);

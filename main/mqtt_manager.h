#pragma once
#include "esp_err.h"

/**
 * @brief Inicia o cliente MQTT e se conecta ao broker.
 *        Subscribe automaticamente nos tópicos configurados.
 */
esp_err_t mqtt_manager_init(void);

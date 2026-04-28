#pragma once
#include <stdbool.h>

/* Tipos de mensagem que a tela pode exibir */
typedef enum {
    MSG_TYPE_INFO  = 0,  /* mensagem normal (branca)    */
    MSG_TYPE_ALERT,      /* alerta (amarelo/laranja)    */
    MSG_TYPE_ERROR,      /* erro (vermelho)             */
} msg_type_t;

/**
 * @brief Inicializa MIPI-DSI, LVGL e monta a UI base.
 *        Deve ser chamado após nvs_flash_init().
 */
esp_err_t display_init(void);

/**
 * @brief Atualiza o status de Wi-Fi na barra superior.
 * @param connected true = conectado
 * @param ip_str    string do IP (pode ser NULL se desconectado)
 */
void display_set_wifi_status(bool connected, const char *ip_str);

/**
 * @brief Atualiza o status de MQTT na barra superior.
 * @param connected true = broker conectado
 */
void display_set_mqtt_status(bool connected);

/**
 * @brief Exibe uma mensagem na área central da tela.
 *        Após MSG_DISPLAY_TIMEOUT_MS volta ao estado idle.
 * @param text  Texto a exibir (até MQTT_MAX_MSG_LEN caracteres)
 * @param type  Tipo/cor da mensagem
 */
void display_show_message(const char *text, msg_type_t type);

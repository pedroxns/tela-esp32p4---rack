/* ─────────────────────────────────────────────────────────────
 *  mqtt_manager.c
 *
 *  Gerencia conexão MQTT e recebimento de mensagens do
 *  Home Assistant para exibição na tela.
 *
 *  Tópicos esperados (configuráveis via menuconfig):
 *   • homelab/monitor/message  → mensagem normal (texto livre)
 *   • homelab/monitor/alert    → alerta (destaque amarelo)
 *
 *  Formato da mensagem: string UTF-8 simples.
 *  Exemplo de automação HA:
 *    service: mqtt.publish
 *    data:
 *      topic: homelab/monitor/message
 *      payload: "Servidor backup concluído ✓"
 * ───────────────────────────────────────────────────────────── */

#include <string.h>
#include "esp_log.h"
#include "mqtt_client.h"
#include "app_config.h"
#include "display.h"
#include "mqtt_manager.h"

static const char *TAG = "mqtt_mgr";
static esp_mqtt_client_handle_t s_client = NULL;

/* ── Handler de eventos MQTT ───────────────────────────────── */
static void mqtt_event_handler(void *handler_args,
                                esp_event_base_t base,
                                int32_t event_id,
                                void *event_data)
{
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {

    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "Conectado ao broker MQTT!");
        display_set_mqtt_status(true);

        /* Publica status online com Last Will para detectar desconexão */
        esp_mqtt_client_publish(s_client,
            MQTT_TOPIC_STATUS, "online", 0, 1, 1);

        /* Subscribe nos tópicos de mensagem */
        esp_mqtt_client_subscribe(s_client, MQTT_TOPIC_MESSAGE, 1);
        esp_mqtt_client_subscribe(s_client, MQTT_TOPIC_ALERT, 1);
        ESP_LOGI(TAG, "Subscribed em: %s", MQTT_TOPIC_MESSAGE);
        ESP_LOGI(TAG, "Subscribed em: %s", MQTT_TOPIC_ALERT);
        break;

    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "Desconectado do broker MQTT. Reconectando...");
        display_set_mqtt_status(false);
        break;

    case MQTT_EVENT_DATA: {
        /* Copia e null-termina topic e payload */
        char topic[128] = {0};
        char payload[MQTT_MAX_MSG_LEN] = {0};

        int topic_len = event->topic_len < (int)sizeof(topic) - 1
                        ? event->topic_len : (int)sizeof(topic) - 1;
        int data_len  = event->data_len  < (int)sizeof(payload) - 1
                        ? event->data_len  : (int)sizeof(payload) - 1;

        strncpy(topic,   event->topic, topic_len);
        strncpy(payload, event->data,  data_len);

        ESP_LOGI(TAG, "MSG recebida → [%s]: %s", topic, payload);

        /* Determina tipo de mensagem e exibe na tela */
        if (strncmp(topic, MQTT_TOPIC_ALERT,
                    strlen(MQTT_TOPIC_ALERT)) == 0) {
            display_show_message(payload, MSG_TYPE_ALERT);
        } else {
            display_show_message(payload, MSG_TYPE_INFO);
        }
        break;
    }

    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "Erro MQTT (tipo=%d)",
                 event->error_handle->error_type);
        break;

    default:
        break;
    }
}

/* ── mqtt_manager_init() ────────────────────────────────────── */
esp_err_t mqtt_manager_init(void)
{
    ESP_LOGI(TAG, "Conectando ao broker: %s", MQTT_BROKER_URI);

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = MQTT_BROKER_URI,
        .credentials = {
            .client_id = MQTT_CLIENT_ID,
            .username  = strlen(MQTT_USERNAME) ? MQTT_USERNAME : NULL,
            .authentication.password =
                strlen(MQTT_PASSWORD) ? MQTT_PASSWORD : NULL,
        },
        /* Last Will — publica "offline" se desconectar abruptamente */
        .session = {
            .last_will = {
                .topic  = MQTT_TOPIC_STATUS,
                .msg    = "offline",
                .qos    = 1,
                .retain = 1,
            },
            .keepalive = 30,
        },
        .network.reconnect_timeout_ms = 5000,
    };

    s_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_client) {
        ESP_LOGE(TAG, "Falha ao criar cliente MQTT");
        return ESP_FAIL;
    }

    ESP_ERROR_CHECK(esp_mqtt_client_register_event(
        s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL));
    ESP_ERROR_CHECK(esp_mqtt_client_start(s_client));

    return ESP_OK;
}

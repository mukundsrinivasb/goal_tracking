// app_mqtt.c - MQTT connection, online status and last-will for the desk organizer
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_crt_bundle.h"
#include "mqtt_client.h"
#include "sdkconfig.h"
#include "shared_state.h"
#include "app_mqtt.h"

static const char *TAG = "mqtt";

#define STATUS_ONLINE   "online"
#define STATUS_OFFLINE  "offline"

static esp_mqtt_client_handle_t s_client;
static char s_status_topic[96];

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "Connected to broker, status topic: %s", s_status_topic);
        atomic_store(&g_mqtt_connected, true);
        // Retained, so anyone subscribing later still sees the current state.
        esp_mqtt_client_publish(s_client, s_status_topic, STATUS_ONLINE,
                                0, 1, 1);
        break;

    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "Disconnected (client reconnects automatically)");
        atomic_store(&g_mqtt_connected, false);
        break;

    case MQTT_EVENT_ERROR:
        if (event->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
            ESP_LOGE(TAG, "Transport error: esp-tls 0x%x, socket errno %d",
                     event->error_handle->esp_tls_last_esp_err,
                     event->error_handle->esp_transport_sock_errno);
        } else if (event->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
            ESP_LOGE(TAG, "Broker refused connection, code 0x%x (bad credentials?)",
                     event->error_handle->connect_return_code);
        }
        break;

    default:
        break;
    }
}

void app_mqtt_start(void)
{
    if (s_client != NULL) {
        return; // already started
    }

    snprintf(s_status_topic, sizeof(s_status_topic), "%s/%s/status",
             CONFIG_DESK_MQTT_TOPIC_PREFIX, CONFIG_DESK_MQTT_DEVICE_ID);

    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = CONFIG_DESK_MQTT_BROKER_URI,
        // Used only for mqtts:// brokers with a public CA certificate.
        // A self-signed broker needs .broker.verification.certificate instead.
        .broker.verification.crt_bundle_attach = esp_crt_bundle_attach,
        .credentials.client_id = CONFIG_DESK_MQTT_DEVICE_ID,
        // Broker marks us offline after roughly 1.5 x keepalive (~45 s).
        .session.keepalive = 30,
        // Last will: the BROKER publishes this if we vanish (unplugged, crash).
        .session.last_will = {
            .topic  = s_status_topic,
            .msg    = STATUS_OFFLINE,
            .msg_len = sizeof(STATUS_OFFLINE) - 1,
            .qos    = 1,
            .retain = 1,
        },
    };

    if (strlen(CONFIG_DESK_MQTT_USERNAME) > 0) {
        cfg.credentials.username = CONFIG_DESK_MQTT_USERNAME;
        cfg.credentials.authentication.password = CONFIG_DESK_MQTT_PASSWORD;
    }

    s_client = esp_mqtt_client_init(&cfg);
    if (s_client == NULL) {
        ESP_LOGE(TAG, "esp_mqtt_client_init failed");
        return;
    }

    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID,
                                   mqtt_event_handler, NULL);
    ESP_ERROR_CHECK(esp_mqtt_client_start(s_client));
}

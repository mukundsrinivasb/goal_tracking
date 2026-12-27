// app_mqtt.c - MQTT connection, online status, last-will and heartbeat for the desk organizer
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_system.h"
#include "esp_timer.h"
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
static char s_heartbeat_topic[96];

// Anything earlier than this means SNTP has not set the clock yet (Jan 2021).
#define MIN_VALID_EPOCH 1609459200

// Publishes a small JSON "I'm alive" message every CONFIG_DESK_MQTT_HEARTBEAT_SEC.
// Retained, so the broker always holds the LAST time the board was seen alive,
// even after the board has been unplugged.
static void heartbeat_task(void *arg)
{
    char payload[192];

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(CONFIG_DESK_MQTT_HEARTBEAT_SEC * 1000));

        if (!atomic_load(&g_mqtt_connected)) {
            continue; // nothing to report while the broker link is down
        }

        time_t now;
        time(&now);
        if (now < MIN_VALID_EPOCH) {
            continue; // clock not valid yet, a bad timestamp is worse than none
        }

        struct tm local;
        localtime_r(&now, &local);
        char last_seen[32];
        strftime(last_seen, sizeof(last_seen), "%Y-%m-%dT%H:%M:%S%z", &local);

        int rssi = 0;
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            rssi = ap.rssi;
        }

        int len = snprintf(payload, sizeof(payload),
            "{\"last_seen\":\"%s\",\"epoch\":%lld,\"uptime_s\":%lld,"
            "\"rssi\":%d,\"free_heap\":%u}",
            last_seen, (long long)now,
            (long long)(esp_timer_get_time() / 1000000),
            rssi, (unsigned)esp_get_free_heap_size());

        esp_mqtt_client_publish(s_client, s_heartbeat_topic, payload, len, 1, 1);
        ESP_LOGI(TAG, "Heartbeat sent: %s", last_seen);
    }
}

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
    snprintf(s_heartbeat_topic, sizeof(s_heartbeat_topic), "%s/%s/heartbeat",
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

    xTaskCreatePinnedToCore(heartbeat_task, "mqtt_hb", 3072, NULL, 2, NULL, 1);
}

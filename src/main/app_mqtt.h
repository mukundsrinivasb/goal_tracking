#ifndef APP_MQTT_H
#define APP_MQTT_H

// Connects to the MQTT broker (non-blocking) and keeps reconnecting.
// Call once, after WiFi is up and the clock is synced (TLS needs valid time).
void app_mqtt_start(void);

#endif

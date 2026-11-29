// Настройки устройства: Wi-Fi, сервер и ключ устройства. Значения лежат вне репозитория
// (~/.config/ai-meeting-assistant/device.env или файл из DEVICE_SETTINGS) и попадают в прошивку при
// сборке: scripts/settings.py создаёт исходник в папке сборки. Без настроек сборка останавливается.
// Секреты отсюда не печатаются в журнал.
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DEVICE_SETTINGS_SHA256_LEN 32
#define DEVICE_SETTINGS_KEY_LEN 32

typedef struct {
    const char *wifi_ssid;
    const char *wifi_password; // секрет: в журнал не печатается
    const char *server_uri;    // wss://адрес:порт/путь
    uint8_t server_cert_sha256[DEVICE_SETTINGS_SHA256_LEN]; // отпечаток сертификата сервера
    const char *device_id;
    uint8_t device_key[DEVICE_SETTINGS_KEY_LEN]; // секрет: в журнал не печатается
} device_settings_t;

extern const device_settings_t device_settings;

#ifdef __cplusplus
}
#endif

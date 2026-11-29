// Сеть устройства на ESP-IDF: Wi-Fi, WebSocket поверх TLS со сверкой отпечатка, подпись ключом.
// Что значат сообщения и когда связь есть, решает сеанс связи (link_session), здесь только его обвязка.
#include "device_net.h"

#include <stdlib.h>
#include <string.h>

#include "device_settings.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_websocket_client.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "link_session.h"
#include "mbedtls/md.h"
#include "mbedtls/sha256.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "nvs_flash.h"

#define WS_BUFFER_SIZE 4096          // целое сообщение контракта в обе стороны одним куском
#define WS_TASK_STACK 8192           // рукопожатие TLS идёт в задаче клиента
#define WS_RECONNECT_MS 3000         // пауза между попытками соединения, попыток сколько угодно
#define WS_PING_S 5                  // проверка живости соединения
#define WS_PONG_TIMEOUT_S 15         // без ответа на проверку соединение считается оборванным
#define SEND_TIMEOUT_MS 1000
#define WIFI_RETRY_MS 3000
#define NET_TASK_STACK 4096
#define NET_TICK_MS 500
#define NET_QUEUE_LEN 16

_Static_assert(WS_BUFFER_SIZE >= CONTRACT_SERVER_MSG_MAX && WS_BUFFER_SIZE >= CONTRACT_DEVICE_MSG_MAX,
               "buffer of the WebSocket client must hold any contract message");

static const char *TAG = "net";

static device_net_event_cb_t on_event;
static esp_websocket_client_handle_t client;
static QueueHandle_t commands;
static link_session_t session;
static volatile bool ready; // сервер принял устройство: отправки ядра есть куда слать
static esp_timer_handle_t wifi_retry;

// Сверка сертификата сервера с вшитым отпечатком: только он решает, свой ли сервер. Цепочка
// удостоверяющих центров, имя и срок не проверяются: часов у устройства нет, сертификат самоподписанный.
static const mbedtls_x509_crt no_ca; // пустой список: mbedTLS требует непустой указатель на доверенные

static bool same_bytes(const uint8_t *a, const uint8_t *b, size_t n)
{
    uint8_t diff = 0;
    for (size_t i = 0; i < n; i++) {
        diff |= a[i] ^ b[i];
    }
    return diff == 0;
}

static int verify_pinned(void *ctx, mbedtls_x509_crt *crt, int depth, uint32_t *flags)
{
    (void)ctx;
    if (depth > 0) {
        // Сертификаты выше по цепочке не важны: решает отпечаток сертификата самого сервера
        *flags = 0;
        return 0;
    }
    uint8_t hash[32];
    if (mbedtls_sha256(crt->raw.p, crt->raw.len, hash, 0) == 0 &&
        same_bytes(hash, device_settings.server_cert_sha256, sizeof(hash))) {
        *flags = 0;
    } else {
        *flags |= MBEDTLS_X509_BADCERT_NOT_TRUSTED;
        ESP_LOGW(TAG, "server certificate does not match the pinned fingerprint, connection refused");
    }
    return 0;
}

static esp_err_t attach_pin(void *conf)
{
    mbedtls_ssl_config *ssl = conf;
    mbedtls_ssl_conf_authmode(ssl, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(ssl, (mbedtls_x509_crt *)&no_ca, NULL);
    mbedtls_ssl_conf_verify(ssl, verify_pinned, NULL);
    return ESP_OK;
}

// Сеанс связи трогает только задача сети: события клиента WebSocket и отправки ядра приходят к ней
// очередью. Так нет общих замков с клиентом, а закрывать соединение задаче сети можно (клиенту нельзя).
typedef enum {
    CMD_CONNECTED,
    CMD_DISCONNECTED,
    CMD_DATA,
    CMD_SEND_MSG,
    CMD_SEND_AUDIO,
} cmd_type_t;

typedef struct {
    cmd_type_t type;
    union {
        struct {
            uint8_t *data; // копия куска сообщения, освобождает задача сети
            size_t len;
            size_t offset;
            size_t total;
            bool binary;
        } in;
        struct {
            core_msg_t msg;
            uint32_t frame;
        } msg;
        struct {
            core_id_t id;
            uint32_t frame;
            int16_t *samples; // копия, освобождает задача сети
            size_t count;
        } audio;
    };
} cmd_t;

static bool io_send(void *ctx, const uint8_t *data, size_t len)
{
    (void)ctx;
    const bool sent = esp_websocket_client_send_bin(client, (const char *)data, (int)len,
                                                    pdMS_TO_TICKS(SEND_TIMEOUT_MS)) == (int)len;
    if (!sent) {
        ESP_LOGW(TAG, "send to server failed");
    }
    return sent;
}

static void io_close(void *ctx)
{
    (void)ctx;
    ESP_LOGW(TAG, "server broke the handshake, dropping connection");
    // При переподключении после закрытия клиент возвращается сам; вызов не ждёт конца закрытия
    esp_websocket_client_close(client, pdMS_TO_TICKS(SEND_TIMEOUT_MS));
}

static bool io_prove(void *ctx, const uint8_t nonce[CONTRACT_NONCE_LEN], const char *device_id,
                     uint8_t proof[CONTRACT_PROOF_LEN])
{
    (void)ctx;
    const mbedtls_md_info_t *sha256 = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    mbedtls_md_context_t md;
    mbedtls_md_init(&md);
    const bool ok = sha256 != NULL && mbedtls_md_setup(&md, sha256, 1) == 0 &&
                    mbedtls_md_hmac_starts(&md, device_settings.device_key, DEVICE_SETTINGS_KEY_LEN) == 0 &&
                    mbedtls_md_hmac_update(&md, nonce, CONTRACT_NONCE_LEN) == 0 &&
                    mbedtls_md_hmac_update(&md, (const uint8_t *)device_id, strlen(device_id)) == 0 &&
                    mbedtls_md_hmac_finish(&md, proof) == 0;
    mbedtls_md_free(&md);
    return ok;
}

static void io_event(void *ctx, const core_event_t *ev)
{
    (void)ctx;
    if (ev->type == CORE_EV_LINK_UP) {
        ready = true;
        ESP_LOGI(TAG, "server accepted the device, link is up");
    } else if (ev->type == CORE_EV_LINK_DOWN) {
        ready = false;
        ESP_LOGW(TAG, "link to server lost, reconnecting");
    }
    on_event(ev);
}

// Копии, которые команда держит в куче; освобождаются ровно здесь
static void cmd_free(const cmd_t *cmd)
{
    if (cmd->type == CMD_DATA) {
        free(cmd->in.data);
    } else if (cmd->type == CMD_SEND_AUDIO) {
        free(cmd->audio.samples);
    }
}

static void post(const cmd_t *cmd)
{
    if (xQueueSend(commands, cmd, pdMS_TO_TICKS(SEND_TIMEOUT_MS)) != pdTRUE) {
        // Сеть не успевает: потерянный кусок сеанс заметит и отбросит сообщение целиком
        ESP_LOGW(TAG, "network queue is full, dropped");
        cmd_free(cmd);
    }
}

// Зовётся из задачи клиента WebSocket: только копирует и передаёт задаче сети
static void on_ws_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    const esp_websocket_event_data_t *ev = data;
    cmd_t cmd = {0};
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED:
        ESP_LOGI(TAG, "TLS connection with pinned server, waiting for challenge");
        cmd.type = CMD_CONNECTED;
        post(&cmd);
        return;
    case WEBSOCKET_EVENT_DISCONNECTED:
    case WEBSOCKET_EVENT_CLOSED:
        cmd.type = CMD_DISCONNECTED;
        post(&cmd);
        return;
    case WEBSOCKET_EVENT_DATA:
        // В сеанс идут сообщения из одного кадра WebSocket: двоичные и текстовые (текст он отбросит).
        // Дроблёное на кадры сообщение контракт не использует: его первый кадр и продолжения отбрасываются,
        // иначе первый кадр выглядел бы целым сообщением. Служебные кадры обрабатывает сам клиент.
        if ((ev->op_code != WS_TRANSPORT_OPCODES_TEXT && ev->op_code != WS_TRANSPORT_OPCODES_BINARY) || !ev->fin ||
            ev->data_len < 0 || ev->payload_len < 0 || ev->payload_offset < 0) {
            return;
        }
        cmd.type = CMD_DATA;
        cmd.in.len = (size_t)ev->data_len;
        cmd.in.offset = (size_t)ev->payload_offset;
        cmd.in.total = (size_t)ev->payload_len;
        cmd.in.binary = ev->op_code == WS_TRANSPORT_OPCODES_BINARY;
        cmd.in.data = malloc(cmd.in.len > 0 ? cmd.in.len : 1);
        if (cmd.in.data == NULL) {
            ESP_LOGE(TAG, "no memory for incoming message");
            return;
        }
        memcpy(cmd.in.data, ev->data_ptr, cmd.in.len);
        // Копия переходит задаче сети; не дошла до очереди, значит её освобождает post
        post(&cmd);
        return;
    case WEBSOCKET_EVENT_ERROR:
        // Поля TLS клиент заполняет только для ошибок транспорта; в остальных случаях там случайные значения
        if (ev->error_handle.error_type == WEBSOCKET_ERROR_TYPE_TCP_TRANSPORT) {
            ESP_LOGW(TAG, "connection error, tls 0x%x, cert flags 0x%x, errno %d",
                     (unsigned)ev->error_handle.esp_tls_last_esp_err,
                     (unsigned)ev->error_handle.esp_tls_cert_verify_flags, ev->error_handle.esp_transport_sock_errno);
        } else {
            ESP_LOGW(TAG, "connection error, type %d", (int)ev->error_handle.error_type);
        }
        return;
    default:
        return;
    }
}

static void run_command(const cmd_t *cmd)
{
    switch (cmd->type) {
    case CMD_CONNECTED:
        link_session_connected(&session);
        break;
    case CMD_DISCONNECTED:
        link_session_disconnected(&session);
        break;
    case CMD_DATA:
        link_session_receive(&session, cmd->in.binary, cmd->in.data, cmd->in.len, cmd->in.offset, cmd->in.total);
        break;
    case CMD_SEND_MSG:
        if (!link_session_send_msg(&session, &cmd->msg.msg, cmd->msg.frame)) {
            ESP_LOGW(TAG, "message to server not sent: no link");
        }
        break;
    case CMD_SEND_AUDIO:
        if (!link_session_send_audio(&session, cmd->audio.id, cmd->audio.frame, cmd->audio.samples,
                                     cmd->audio.count)) {
            ESP_LOGW(TAG, "audio frame %u not sent: no link", (unsigned)cmd->audio.frame);
        }
        break;
    }
    cmd_free(cmd);
}

// Задача сети: единственная, кто трогает сеанс; заодно отсчитывает ожидание рукопожатия
static void net_task(void *arg)
{
    (void)arg;
    int64_t last_us = esp_timer_get_time();
    for (;;) {
        cmd_t cmd;
        if (xQueueReceive(commands, &cmd, pdMS_TO_TICKS(NET_TICK_MS)) == pdTRUE) {
            run_command(&cmd);
        }
        const int64_t now_us = esp_timer_get_time();
        if (now_us - last_us >= NET_TICK_MS * 1000) {
            link_session_tick(&session, (uint32_t)((now_us - last_us) / 1000));
            last_us = now_us;
        }
    }
}

static void wifi_connect(void *arg)
{
    (void)arg;
    esp_wifi_connect();
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        ESP_LOGW(TAG, "wifi disconnected, retry in %d ms", WIFI_RETRY_MS);
        esp_timer_start_once(wifi_retry, (uint64_t)WIFI_RETRY_MS * 1000);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ESP_LOGI(TAG, "wifi connected");
    }
}

static esp_err_t start_wifi(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(err, TAG, "nvs init");
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init");
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    esp_netif_create_default_wifi_sta();

    const esp_timer_create_args_t retry = {.callback = wifi_connect, .name = "wifi_retry"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&retry, &wifi_retry), TAG, "wifi retry timer");

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "wifi init");
    // Пароль сети не копируется во флеш-память: настройки Wi-Fi живут только в оперативной
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "wifi storage");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL), TAG, "wifi");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi_event, NULL), TAG, "ip");

    wifi_config_t config = {
        .sta = {
            // Только сети с паролем: открытые, WEP и WPA устройство не принимает
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {.capable = true, .required = false},
            .sae_pwe_h2e = WPA3_SAE_PWE_BOTH,
        },
    };
    strlcpy((char *)config.sta.ssid, device_settings.wifi_ssid, sizeof(config.sta.ssid));
    strlcpy((char *)config.sta.password, device_settings.wifi_password, sizeof(config.sta.password));
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "wifi mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &config), TAG, "wifi config");
    memset(&config, 0, sizeof(config));
    return esp_wifi_start();
}

static esp_err_t start_client(void)
{
    const esp_websocket_client_config_t config = {
        .uri = device_settings.server_uri,
        .crt_bundle_attach = attach_pin,
        // Имя сервера заменяет сверка отпечатка: сертификат самоподписанный, адрес может быть числом
        .skip_cert_common_name_check = true,
        .buffer_size = WS_BUFFER_SIZE,
        .task_stack = WS_TASK_STACK,
        .reconnect_timeout_ms = WS_RECONNECT_MS,
        .enable_close_reconnect = true,
        .ping_interval_sec = WS_PING_S,
        .pingpong_timeout_sec = WS_PONG_TIMEOUT_S,
    };
    client = esp_websocket_client_init(&config);
    if (client == NULL) {
        return ESP_FAIL;
    }
    ESP_RETURN_ON_ERROR(esp_websocket_register_events(client, WEBSOCKET_EVENT_ANY, on_ws_event, NULL), TAG, "ws");
    // Клиент сам ждёт сеть и переподключается без ограничения попыток
    return esp_websocket_client_start(client);
}

esp_err_t device_net_start(device_net_event_cb_t cb)
{
    on_event = cb;
    commands = xQueueCreate(NET_QUEUE_LEN, sizeof(cmd_t));
    if (commands == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const link_io_t io = {.send = io_send, .close = io_close, .prove = io_prove, .event = io_event};
    link_session_init(&session, &io, device_settings.device_id);
    ESP_RETURN_ON_ERROR(start_wifi(), TAG, "wifi start");
    ESP_RETURN_ON_ERROR(start_client(), TAG, "client start");
    if (xTaskCreate(net_task, "net", NET_TASK_STACK, NULL, 5, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "device %s, connecting to server", device_settings.device_id);
    return ESP_OK;
}

bool device_net_send_msg(const core_msg_t *msg, uint32_t frame)
{
    if (!ready) {
        return false;
    }
    const cmd_t cmd = {.type = CMD_SEND_MSG, .msg = {.msg = *msg, .frame = frame}};
    post(&cmd);
    return true;
}

bool device_net_send_audio(core_id_t id, uint32_t frame, const int16_t *samples, size_t count)
{
    if (!ready || samples == NULL || count == 0 || count > CONTRACT_AUDIO_MAX_SAMPLES) {
        return false;
    }
    cmd_t cmd = {.type = CMD_SEND_AUDIO, .audio = {.id = id, .frame = frame, .count = count}};
    cmd.audio.samples = malloc(count * sizeof(int16_t));
    if (cmd.audio.samples == NULL) {
        return false;
    }
    memcpy(cmd.audio.samples, samples, count * sizeof(int16_t));
    post(&cmd);
    return true;
}

// Сеанс связи с сервером поверх одного соединения WebSocket, без сети и без ESP-IDF.
// Рукопожатие: сервер шлёт вызов, устройство отвечает приветствием с подписью ключом, сервер принимает.
// Только после этого ядро получает «связь установлена», а обрыв принятой связи даёт «связь потеряна».
// Входящие сообщения собираются из кусков, разбираются строго и превращаются в события ядра; битое,
// непонятное и слишком большое отбрасывается без обрыва связи. Нарушение рукопожатия рвёт соединение.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "device_core.h"
#include "server_contract.h"

#ifdef __cplusplus
extern "C" {
#endif

// Столько ждём вызова сервера после соединения и принятия после приветствия
#define LINK_HANDSHAKE_TIMEOUT_MS 10000
// Ответ сервера не длиннее 60 секунд звука 16 кГц
#define LINK_ANSWER_MAX_SAMPLES (60 * 16000)

// Связь с внешним миром: сеть, подпись ключом и ядро. Все функции обязательны.
typedef struct {
    void *ctx;
    // Отправить одно двоичное сообщение WebSocket; false, если не ушло
    bool (*send)(void *ctx, const uint8_t *data, size_t len);
    // Разорвать соединение; после разрыва сеть зовёт link_session_disconnected
    void (*close)(void *ctx);
    // Подпись ключом устройства: HMAC-SHA256 от вызова и идентификатора устройства; false при сбое
    bool (*prove)(void *ctx, const uint8_t nonce[CONTRACT_NONCE_LEN], const char *device_id,
                  uint8_t proof[CONTRACT_PROOF_LEN]);
    // Событие ядру. Отсчёты кадра ответа живут только до возврата из вызова.
    void (*event)(void *ctx, const core_event_t *ev);
} link_io_t;

typedef enum {
    LINK_OFFLINE,        // соединения нет
    LINK_WAIT_CHALLENGE, // соединились, ждём вызова
    LINK_WAIT_WELCOME,   // приветствие ушло, ждём принятия
    LINK_READY,          // сервер принял устройство: связь есть
} link_state_t;

// Состояние сеанса. Поля внутренние: снаружи работают только функции ниже.
typedef struct {
    link_io_t io;
    char device_id[CONTRACT_DEVICE_ID_MAX + 1];
    link_state_t state;
    uint32_t wait_ms; // сколько ждём шага рукопожатия

    uint8_t in[CONTRACT_SERVER_MSG_MAX]; // сборка входящего сообщения из кусков
    size_t in_len;
    size_t in_total;      // длина сообщения по первому куску
    bool in_dropping;     // сообщение отбрасывается до конца: не помещается или куски не по порядку
    bool in_answer_frame; // по первому куску это кадр ответа

    bool answering;          // идёт ответ сервера
    bool answer_broken;      // ответ оборван: остаток до нового начала ответа отбрасывается
    uint32_t answer_samples; // звука в ответе уже пришло

    contract_server_msg_t msg;
    uint8_t out[CONTRACT_DEVICE_MSG_MAX];
} link_session_t;

// device_id должен проходить contract_device_id_ok, иначе сеанс не начнёт рукопожатие
void link_session_init(link_session_t *s, const link_io_t *io, const char *device_id);

// Соединение WebSocket поверх TLS установлено (сертификат сервера уже сверен) или разорвано
void link_session_connected(link_session_t *s);
void link_session_disconnected(link_session_t *s);

// Кусок входящего сообщения WebSocket: data[0..len) лежит со смещения offset в сообщении длиной total
void link_session_receive(link_session_t *s, bool binary, const uint8_t *data, size_t len, size_t offset,
                          size_t total);

// Прошло время: ожидание рукопожатия не бесконечно
void link_session_tick(link_session_t *s, uint32_t elapsed_ms);

// Связь принята сервером: можно слать сообщения
bool link_session_ready(const link_session_t *s);

// Сообщение ядра или кадр звука серверу. false: связи нет или поля недопустимы, ничего не ушло.
bool link_session_send_msg(link_session_t *s, const core_msg_t *msg, uint32_t frame);
bool link_session_send_audio(link_session_t *s, core_id_t id, uint32_t frame, const int16_t *samples, size_t count);

#ifdef __cplusplus
}
#endif

// Контракт обмена с сервером: двоичные сообщения WebSocket, числа в порядке little-endian.
// Каждое сообщение начинается с версии контракта и типа; дальше поля фиксированной длины.
// Устройство кодирует свои сообщения и разбирает сообщения сервера. Разбор строгий: неизвестная версия
// или тип, длина не по типу и значения вне допустимых отбрасываются целиком.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "device_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CONTRACT_VERSION 1

#define CONTRACT_ID_LEN 12      // идентификатор записи: случайное число включения (8 байт) и номер (4 байта)
#define CONTRACT_DEVICE_ID_MAX 32
#define CONTRACT_NONCE_LEN 32   // случайное число вызова сервера
#define CONTRACT_PROOF_LEN 32   // HMAC-SHA256 ключом устройства от вызова и идентификатора устройства
#define CONTRACT_AUDIO_MAX_SAMPLES 1600 // кадр звука устройства не длиннее 100 мс при 16 кГц

// Самое длинное сообщение сервера: кадр ответа в 100 мс
#define CONTRACT_SERVER_MSG_MAX (2 + 2 * CORE_ANSWER_FRAME_MAX_SAMPLES)
// Самое длинное сообщение устройства: кадр звука
#define CONTRACT_DEVICE_MSG_MAX (2 + CONTRACT_ID_LEN + 4 + 2 * CONTRACT_AUDIO_MAX_SAMPLES)

// Типы сообщений: у устройства с 0x01, у сервера с 0x81
enum {
    CONTRACT_HELLO = 0x01,
    CONTRACT_REC_STARTED = 0x02,
    CONTRACT_AUDIO = 0x03,
    CONTRACT_QUESTION_STARTED = 0x04,
    CONTRACT_QUESTION_ENDED = 0x05,
    CONTRACT_REC_STOPPED = 0x06,

    CONTRACT_CHALLENGE = 0x81,
    CONTRACT_WELCOME = 0x82,
    CONTRACT_ACK = 0x83,
    CONTRACT_ANSWER_START = 0x84,
    CONTRACT_ANSWER_FRAME = 0x85,
    CONTRACT_ANSWER_END = 0x86,
    CONTRACT_PROTOCOL_READY = 0x87,
    CONTRACT_ERROR = 0x88,
};

// Разобранное сообщение сервера
typedef struct {
    uint8_t type;
    union {
        uint8_t nonce[CONTRACT_NONCE_LEN]; // CONTRACT_CHALLENGE
        core_ack_t ack;                    // CONTRACT_ACK: звук записи принят до кадра включительно
        core_id_t rec_id;                  // CONTRACT_PROTOCOL_READY
        uint32_t error_code;               // CONTRACT_ERROR
    };
    // CONTRACT_ANSWER_FRAME: отсчёты уже в порядке байтов устройства
    int16_t samples[CORE_ANSWER_FRAME_MAX_SAMPLES];
    size_t sample_count;
} contract_server_msg_t;

// Идентификатор устройства годится для контракта: 1…32 знака из латиницы, цифр, точки, дефиса и подчёркивания
bool contract_device_id_ok(const char *device_id);

// Кодирование: число записанных байт или 0, если поля недопустимы или места в buf не хватает.
// Приветствие: идентификатор устройства в поле CONTRACT_DEVICE_ID_MAX байт, остаток поля нули, затем подпись.
size_t contract_encode_hello(const char *device_id, const uint8_t proof[CONTRACT_PROOF_LEN], uint8_t *buf,
                             size_t cap);
// Сообщение ядра серверу. frame: номер кадра записи для отметок вопроса и последний кадр для остановки.
size_t contract_encode_msg(const core_msg_t *msg, uint32_t frame, uint8_t *buf, size_t cap);
// Кадр звука записи или вопроса: 1…CONTRACT_AUDIO_MAX_SAMPLES отсчётов
size_t contract_encode_audio(core_id_t id, uint32_t frame, const int16_t *samples, size_t count, uint8_t *buf,
                             size_t cap);

// Разбор сообщения сервера целиком. false: сообщение отброшено, msg не определён.
bool contract_decode_server(const uint8_t *data, size_t len, contract_server_msg_t *msg);

#ifdef __cplusplus
}
#endif

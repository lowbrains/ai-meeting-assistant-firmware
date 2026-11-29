#include "server_contract.h"

#include <string.h>

#define HEADER_LEN 2

// Запись полей по порядку с проверкой места: переполнение делает итог нулевым
typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t len;
    bool overflow;
} writer_t;

static void put(writer_t *w, const void *data, size_t n)
{
    if (w->overflow || n > w->cap - w->len) {
        w->overflow = true;
        return;
    }
    memcpy(w->buf + w->len, data, n);
    w->len += n;
}

static void put_u8(writer_t *w, uint8_t v)
{
    put(w, &v, 1);
}

static void put_u32(writer_t *w, uint32_t v)
{
    const uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    put(w, b, sizeof(b));
}

static void put_id(writer_t *w, core_id_t id)
{
    put_u32(w, (uint32_t)id.boot);
    put_u32(w, (uint32_t)(id.boot >> 32));
    put_u32(w, id.seq);
}

static writer_t start(uint8_t *buf, size_t cap, uint8_t type)
{
    writer_t w = {.buf = buf, .cap = buf == NULL ? 0 : cap};
    put_u8(&w, CONTRACT_VERSION);
    put_u8(&w, type);
    return w;
}

static size_t finish(const writer_t *w)
{
    return w->overflow ? 0 : w->len;
}

bool contract_device_id_ok(const char *device_id)
{
    if (device_id == NULL) {
        return false;
    }
    size_t n = 0;
    for (const char *p = device_id; *p != '\0'; p++, n++) {
        const char c = *p;
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
                        c == '-' || c == '_';
        if (!ok || n >= CONTRACT_DEVICE_ID_MAX) {
            return false;
        }
    }
    return n > 0;
}

size_t contract_encode_hello(const char *device_id, const uint8_t proof[CONTRACT_PROOF_LEN], uint8_t *buf,
                             size_t cap)
{
    if (!contract_device_id_ok(device_id) || proof == NULL) {
        return 0;
    }
    // Идентификатор в поле фиксированной длины, остаток поля нули
    uint8_t id_field[CONTRACT_DEVICE_ID_MAX] = {0};
    memcpy(id_field, device_id, strlen(device_id));
    writer_t w = start(buf, cap, CONTRACT_HELLO);
    put(&w, id_field, sizeof(id_field));
    put(&w, proof, CONTRACT_PROOF_LEN);
    return finish(&w);
}

size_t contract_encode_msg(const core_msg_t *msg, uint32_t frame, uint8_t *buf, size_t cap)
{
    if (msg == NULL) {
        return 0;
    }
    writer_t w;
    switch (msg->type) {
    case CORE_MSG_REC_STARTED:
        w = start(buf, cap, CONTRACT_REC_STARTED);
        put_id(&w, msg->id);
        put_u8(&w, msg->offline ? 1 : 0);
        return finish(&w);
    case CORE_MSG_REC_STOPPED: {
        // Причина на проводе: 1 кнопка, 2 обрыв связи; 0 не используется, чтобы пустое поле не читалось причиной
        uint8_t reason;
        switch (msg->reason) {
        case CORE_STOP_BUTTON:
            reason = 1;
            break;
        case CORE_STOP_LINK_LOST:
            reason = 2;
            break;
        default:
            return 0;
        }
        w = start(buf, cap, CONTRACT_REC_STOPPED);
        put_id(&w, msg->id);
        put_u8(&w, reason);
        put_u32(&w, frame);
        return finish(&w);
    }
    case CORE_MSG_QUESTION_STARTED:
    case CORE_MSG_QUESTION_ENDED:
        w = start(buf, cap, msg->type == CORE_MSG_QUESTION_STARTED ? CONTRACT_QUESTION_STARTED : CONTRACT_QUESTION_ENDED);
        put_id(&w, msg->id);
        put_u8(&w, msg->in_recording ? 1 : 0);
        put_u32(&w, frame);
        return finish(&w);
    }
    return 0;
}

size_t contract_encode_audio(core_id_t id, uint32_t frame, const int16_t *samples, size_t count, uint8_t *buf,
                             size_t cap)
{
    if (samples == NULL || count == 0 || count > CONTRACT_AUDIO_MAX_SAMPLES) {
        return 0;
    }
    writer_t w = start(buf, cap, CONTRACT_AUDIO);
    put_id(&w, id);
    put_u32(&w, frame);
    for (size_t i = 0; i < count; i++) {
        const uint16_t s = (uint16_t)samples[i];
        const uint8_t b[2] = {(uint8_t)s, (uint8_t)(s >> 8)};
        put(&w, b, sizeof(b));
    }
    return finish(&w);
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static core_id_t get_id(const uint8_t *p)
{
    return (core_id_t){.boot = (uint64_t)get_u32(p) | ((uint64_t)get_u32(p + 4) << 32), .seq = get_u32(p + 8)};
}

bool contract_decode_server(const uint8_t *data, size_t len, contract_server_msg_t *msg)
{
    if (data == NULL || msg == NULL || len < HEADER_LEN || len > CONTRACT_SERVER_MSG_MAX ||
        data[0] != CONTRACT_VERSION) {
        return false;
    }
    const uint8_t *body = data + HEADER_LEN;
    const size_t body_len = len - HEADER_LEN;
    msg->type = data[1];
    msg->sample_count = 0;
    switch (msg->type) {
    case CONTRACT_CHALLENGE:
        if (body_len != CONTRACT_NONCE_LEN) {
            return false;
        }
        memcpy(msg->nonce, body, CONTRACT_NONCE_LEN);
        return true;
    case CONTRACT_WELCOME:
    case CONTRACT_ANSWER_START:
    case CONTRACT_ANSWER_END:
        return body_len == 0;
    case CONTRACT_ACK:
        if (body_len != CONTRACT_ID_LEN + 4) {
            return false;
        }
        msg->ack.rec_id = get_id(body);
        msg->ack.frame = get_u32(body + CONTRACT_ID_LEN);
        return true;
    case CONTRACT_ANSWER_FRAME:
        // Длина уже ограничена сверху CONTRACT_SERVER_MSG_MAX, то есть кадром в 100 мс
        if (body_len == 0 || body_len % 2 != 0) {
            return false;
        }
        msg->sample_count = body_len / 2;
        for (size_t i = 0; i < msg->sample_count; i++) {
            msg->samples[i] = (int16_t)(uint16_t)(body[2 * i] | (body[2 * i + 1] << 8));
        }
        return true;
    case CONTRACT_PROTOCOL_READY:
        if (body_len != CONTRACT_ID_LEN) {
            return false;
        }
        msg->rec_id = get_id(body);
        return true;
    case CONTRACT_ERROR:
        if (body_len != 4) {
            return false;
        }
        msg->error_code = get_u32(body);
        return true;
    default:
        return false;
    }
}

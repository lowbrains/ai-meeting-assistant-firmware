#include "session_kit.h"

#include <string.h>

#include "unity.h"
#include "vectors.h"

link_session_t session;

static struct {
    uint8_t data[CONTRACT_DEVICE_MSG_MAX];
    size_t len;
} sent[KIT_SENT_MAX];
static size_t sent_count;
static size_t closed;
static bool prove_ok;
static uint8_t proved_nonce[CONTRACT_NONCE_LEN];
static core_event_t events[KIT_EVENTS_MAX];
static int16_t first_sample[KIT_EVENTS_MAX];
static size_t event_count;

static bool fake_send(void *ctx, const uint8_t *data, size_t len)
{
    (void)ctx;
    TEST_ASSERT_TRUE_MESSAGE(sent_count < KIT_SENT_MAX, "too many messages sent");
    TEST_ASSERT_TRUE(len <= sizeof(sent[0].data));
    memcpy(sent[sent_count].data, data, len);
    sent[sent_count].len = len;
    sent_count++;
    return true;
}

static void fake_close(void *ctx)
{
    (void)ctx;
    closed++;
}

// Поддельная подпись: байт вызова плюс номер байта; настоящую HMAC проверяют приёмник и плата
static bool fake_prove(void *ctx, const uint8_t nonce[CONTRACT_NONCE_LEN], const char *device_id,
                       uint8_t proof[CONTRACT_PROOF_LEN])
{
    (void)ctx;
    TEST_ASSERT_EQUAL_STRING(KIT_DEVICE_ID, device_id);
    memcpy(proved_nonce, nonce, CONTRACT_NONCE_LEN);
    for (size_t i = 0; i < CONTRACT_PROOF_LEN; i++) {
        proof[i] = (uint8_t)(nonce[i] + i);
    }
    return prove_ok;
}

static void fake_event(void *ctx, const core_event_t *ev)
{
    (void)ctx;
    TEST_ASSERT_TRUE_MESSAGE(event_count < KIT_EVENTS_MAX, "too many core events");
    events[event_count] = *ev;
    first_sample[event_count] = 0;
    if (ev->type == CORE_EV_ANSWER_FRAME && ev->answer.count > 0) {
        TEST_ASSERT_NOT_NULL(ev->answer.samples);
        first_sample[event_count] = ev->answer.samples[0];
    }
    // Отсчёты живут только до возврата: указатель в журнале не храним
    if (ev->type == CORE_EV_ANSWER_FRAME) {
        events[event_count].answer.samples = NULL;
    }
    event_count++;
}

void kit_start(void)
{
    sent_count = 0;
    closed = 0;
    event_count = 0;
    prove_ok = true;
    memset(proved_nonce, 0, sizeof(proved_nonce));
    const link_io_t io = {.send = fake_send, .close = fake_close, .prove = fake_prove, .event = fake_event};
    link_session_init(&session, &io, KIT_DEVICE_ID);
}

void kit_prove_fails(void)
{
    prove_ok = false;
}

void kit_server(const uint8_t *data, size_t len)
{
    link_session_receive(&session, true, data, len, 0, len);
}

void kit_server_vector(const char *vector)
{
    uint8_t bytes[VECTOR_MAX];
    const size_t n = vector_bytes(vector, bytes, sizeof(bytes));
    kit_server(bytes, n);
}

void kit_server_answer_frame(size_t count, int16_t value)
{
    static uint8_t frame[2 + 2 * (CORE_ANSWER_FRAME_MAX_SAMPLES + 1)];
    TEST_ASSERT_TRUE(count <= CORE_ANSWER_FRAME_MAX_SAMPLES + 1);
    frame[0] = CONTRACT_VERSION;
    frame[1] = CONTRACT_ANSWER_FRAME;
    for (size_t i = 0; i < count; i++) {
        frame[2 + 2 * i] = (uint8_t)((uint16_t)value & 0xFF);
        frame[3 + 2 * i] = (uint8_t)((uint16_t)value >> 8);
    }
    kit_server(frame, 2 + 2 * count);
}

void kit_connect_and_accept(void)
{
    link_session_connected(&session);
    kit_server_vector("server challenge");
    kit_server_vector("server welcome");
    TEST_ASSERT_TRUE_MESSAGE(link_session_ready(&session), "handshake did not complete");
}

size_t kit_sent_count(void)
{
    return sent_count;
}

const uint8_t *kit_sent(size_t i, size_t *len)
{
    TEST_ASSERT_TRUE(i < sent_count);
    *len = sent[i].len;
    return sent[i].data;
}

size_t kit_closed(void)
{
    return closed;
}

const uint8_t *kit_proved_nonce(void)
{
    return proved_nonce;
}

size_t kit_event_count(void)
{
    return event_count;
}

core_event_t kit_event(size_t i)
{
    TEST_ASSERT_TRUE(i < event_count);
    return events[i];
}

int16_t kit_event_first_sample(size_t i)
{
    TEST_ASSERT_TRUE(i < event_count);
    return first_sample[i];
}

size_t kit_events_of(core_event_type_t type)
{
    size_t n = 0;
    for (size_t i = 0; i < event_count; i++) {
        n += events[i].type == type;
    }
    return n;
}

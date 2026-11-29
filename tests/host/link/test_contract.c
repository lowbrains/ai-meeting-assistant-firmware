// Кодек контракта обмена с сервером: сообщения устройства кодируются ровно в байты примеров,
// сообщения сервера из примеров разбираются в те же поля, а битое, длинное и непонятное отбрасывается.
#include <string.h>

#include "server_contract.h"
#include "unity.h"
#include "vectors.h"

static const core_id_t REC = {.boot = 0x1122334455667788ULL, .seq = 7};
static const core_id_t QUESTION = {.boot = 0x1122334455667788ULL, .seq = 8};

static uint8_t buf[CONTRACT_DEVICE_MSG_MAX];
static uint8_t expected[VECTOR_MAX];

void setUp(void)
{
    memset(buf, 0xAA, sizeof(buf));
}

void tearDown(void) {}

static void assert_encoded(const char *vector, size_t len)
{
    const size_t n = vector_bytes(vector, expected, sizeof(expected));
    TEST_ASSERT_EQUAL_MESSAGE(n, len, vector);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(expected, buf, n, vector);
}

static void test_hello_carries_contract_version_device_id_and_proof(void)
{
    uint8_t proof[CONTRACT_PROOF_LEN];
    for (size_t i = 0; i < sizeof(proof); i++) {
        proof[i] = (uint8_t)i;
    }
    assert_encoded("device hello", contract_encode_hello("room-1", proof, buf, sizeof(buf)));
}

static void test_recording_messages_encode_as_in_contract(void)
{
    core_msg_t started = {.type = CORE_MSG_REC_STARTED, .id = REC, .offline = true};
    assert_encoded("device rec_started", contract_encode_msg(&started, 0, buf, sizeof(buf)));

    core_msg_t stopped = {.type = CORE_MSG_REC_STOPPED, .id = REC, .reason = CORE_STOP_BUTTON};
    assert_encoded("device rec_stopped", contract_encode_msg(&stopped, 1000, buf, sizeof(buf)));
}

static void test_question_marks_encode_as_in_contract(void)
{
    core_msg_t started = {.type = CORE_MSG_QUESTION_STARTED, .id = REC, .in_recording = true};
    assert_encoded("device question_started", contract_encode_msg(&started, 42, buf, sizeof(buf)));

    core_msg_t ended = {.type = CORE_MSG_QUESTION_ENDED, .id = QUESTION, .in_recording = false};
    assert_encoded("device question_ended", contract_encode_msg(&ended, 0, buf, sizeof(buf)));
}

static void test_audio_frame_carries_id_frame_number_and_samples(void)
{
    const int16_t samples[] = {1, -1, 32767, -32768};
    assert_encoded("device audio", contract_encode_audio(REC, 5, samples, 4, buf, sizeof(buf)));
}

static void test_encoding_refuses_bad_fields_and_short_buffer(void)
{
    const uint8_t proof[CONTRACT_PROOF_LEN] = {0};
    TEST_ASSERT_EQUAL(0, contract_encode_hello("", proof, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(0, contract_encode_hello("room 1", proof, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(0, contract_encode_hello("room-1-is-a-much-too-long-device-id", proof, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(0, contract_encode_hello("room-1", proof, buf, 10));

    static int16_t samples[CONTRACT_AUDIO_MAX_SAMPLES + 1];
    TEST_ASSERT_EQUAL(0, contract_encode_audio(REC, 1, samples, 0, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(0, contract_encode_audio(REC, 1, samples, CONTRACT_AUDIO_MAX_SAMPLES + 1, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(CONTRACT_DEVICE_MSG_MAX,
                      contract_encode_audio(REC, 1, samples, CONTRACT_AUDIO_MAX_SAMPLES, buf, sizeof(buf)));

    memset(buf, 0xAA, sizeof(buf));
    core_msg_t stopped = {.type = CORE_MSG_REC_STOPPED, .id = REC, .reason = CORE_STOP_BUTTON};
    TEST_ASSERT_EQUAL(0, contract_encode_msg(&stopped, 1, buf, 18));
    // Ни байта за пределами отведённого места
    TEST_ASSERT_EQUAL_HEX8(0xAA, buf[18]);
}

static contract_server_msg_t msg;

static bool decode_vector(const char *vector)
{
    const size_t n = vector_bytes(vector, expected, sizeof(expected));
    return contract_decode_server(expected, n, &msg);
}

static void assert_id(core_id_t want, core_id_t got)
{
    TEST_ASSERT_EQUAL_HEX64(want.boot, got.boot);
    TEST_ASSERT_EQUAL_UINT32(want.seq, got.seq);
}

static void test_server_messages_decode_into_their_fields(void)
{
    TEST_ASSERT_TRUE(decode_vector("server challenge"));
    TEST_ASSERT_EQUAL_HEX8(CONTRACT_CHALLENGE, msg.type);
    for (size_t i = 0; i < CONTRACT_NONCE_LEN; i++) {
        TEST_ASSERT_EQUAL_HEX8(32 + i, msg.nonce[i]);
    }

    TEST_ASSERT_TRUE(decode_vector("server welcome"));
    TEST_ASSERT_EQUAL_HEX8(CONTRACT_WELCOME, msg.type);

    TEST_ASSERT_TRUE(decode_vector("server ack"));
    TEST_ASSERT_EQUAL_HEX8(CONTRACT_ACK, msg.type);
    assert_id(REC, msg.ack.rec_id);
    TEST_ASSERT_EQUAL_UINT32(99, msg.ack.frame);

    TEST_ASSERT_TRUE(decode_vector("server answer_start"));
    TEST_ASSERT_EQUAL_HEX8(CONTRACT_ANSWER_START, msg.type);

    TEST_ASSERT_TRUE(decode_vector("server answer_frame"));
    TEST_ASSERT_EQUAL_HEX8(CONTRACT_ANSWER_FRAME, msg.type);
    const int16_t samples[] = {0, 256, -2};
    TEST_ASSERT_EQUAL(3, msg.sample_count);
    TEST_ASSERT_EQUAL_INT16_ARRAY(samples, msg.samples, 3);

    TEST_ASSERT_TRUE(decode_vector("server answer_end"));
    TEST_ASSERT_EQUAL_HEX8(CONTRACT_ANSWER_END, msg.type);

    TEST_ASSERT_TRUE(decode_vector("server protocol_ready"));
    TEST_ASSERT_EQUAL_HEX8(CONTRACT_PROTOCOL_READY, msg.type);
    assert_id(REC, msg.rec_id);

    TEST_ASSERT_TRUE(decode_vector("server error"));
    TEST_ASSERT_EQUAL_HEX8(CONTRACT_ERROR, msg.type);
    TEST_ASSERT_EQUAL_UINT32(7, msg.error_code);
}

// Сообщение примера с изменённым байтом или длиной
static bool decode_altered(const char *vector, size_t at, uint8_t value, int len_delta)
{
    size_t n = vector_bytes(vector, expected, sizeof(expected) - 1);
    if (at < n) {
        expected[at] = value;
    }
    n = (size_t)((int)n + len_delta);
    return contract_decode_server(expected, n, &msg);
}

static void test_broken_unknown_and_wrong_length_messages_are_dropped(void)
{
    TEST_ASSERT_FALSE(contract_decode_server(NULL, 0, &msg));
    TEST_ASSERT_FALSE(contract_decode_server(expected, 1, &msg));
    TEST_ASSERT_FALSE_MESSAGE(decode_altered("server welcome", 0, 2, 0), "other contract version");
    TEST_ASSERT_FALSE_MESSAGE(decode_altered("server welcome", 1, 0x89, 0), "unknown type");
    TEST_ASSERT_FALSE_MESSAGE(decode_altered("server welcome", 1, CONTRACT_HELLO, 0), "device message from server");
    TEST_ASSERT_FALSE_MESSAGE(decode_altered("server welcome", 9, 0, 1), "extra byte");
    TEST_ASSERT_FALSE_MESSAGE(decode_altered("server ack", 99, 0, -1), "short ack");
    TEST_ASSERT_FALSE_MESSAGE(decode_altered("server ack", 99, 0, 1), "long ack");
    TEST_ASSERT_FALSE_MESSAGE(decode_altered("server challenge", 99, 0, -1), "short challenge");
    TEST_ASSERT_FALSE_MESSAGE(decode_altered("server protocol_ready", 99, 0, 1), "long protocol ready");
    TEST_ASSERT_FALSE_MESSAGE(decode_altered("server error", 99, 0, -1), "short error");
    TEST_ASSERT_FALSE_MESSAGE(decode_altered("server answer_frame", 99, 0, -1), "half a sample");
    TEST_ASSERT_FALSE_MESSAGE(decode_altered("server answer_frame", 99, 0, -6), "frame without samples");
}

static void test_answer_frame_longer_than_100_ms_is_dropped(void)
{
    static uint8_t frame[CONTRACT_SERVER_MSG_MAX + 2];
    memset(frame, 0, sizeof(frame));
    frame[0] = CONTRACT_VERSION;
    frame[1] = CONTRACT_ANSWER_FRAME;
    TEST_ASSERT_TRUE(contract_decode_server(frame, CONTRACT_SERVER_MSG_MAX, &msg));
    TEST_ASSERT_EQUAL(CORE_ANSWER_FRAME_MAX_SAMPLES, msg.sample_count);
    TEST_ASSERT_FALSE(contract_decode_server(frame, CONTRACT_SERVER_MSG_MAX + 2, &msg));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_hello_carries_contract_version_device_id_and_proof);
    RUN_TEST(test_recording_messages_encode_as_in_contract);
    RUN_TEST(test_question_marks_encode_as_in_contract);
    RUN_TEST(test_audio_frame_carries_id_frame_number_and_samples);
    RUN_TEST(test_encoding_refuses_bad_fields_and_short_buffer);
    RUN_TEST(test_server_messages_decode_into_their_fields);
    RUN_TEST(test_broken_unknown_and_wrong_length_messages_are_dropped);
    RUN_TEST(test_answer_frame_longer_than_100_ms_is_dropped);
    return UNITY_END();
}

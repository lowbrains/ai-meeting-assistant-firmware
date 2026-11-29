// Рукопожатие и обрыв: «связь установлена» только после принятия сервером, «связь потеряна» только
// после принятой связи; нарушение и молчание сервера во время рукопожатия рвут соединение.
#include <string.h>

#include "session_kit.h"
#include "unity.h"
#include "vectors.h"

void setUp(void)
{
    kit_start();
}

void tearDown(void) {}

static void test_challenge_is_answered_with_hello_signed_by_device_key(void)
{
    link_session_connected(&session);
    TEST_ASSERT_EQUAL(0, kit_sent_count());
    kit_server_vector("server challenge");

    TEST_ASSERT_EQUAL(1, kit_sent_count());
    uint8_t challenge[VECTOR_MAX];
    vector_bytes("server challenge", challenge, sizeof(challenge));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(challenge + 2, kit_proved_nonce(), CONTRACT_NONCE_LEN);

    size_t len;
    const uint8_t *hello = kit_sent(0, &len);
    TEST_ASSERT_EQUAL(2 + CONTRACT_DEVICE_ID_MAX + CONTRACT_PROOF_LEN, len);
    TEST_ASSERT_EQUAL_HEX8(CONTRACT_VERSION, hello[0]);
    TEST_ASSERT_EQUAL_HEX8(CONTRACT_HELLO, hello[1]);
    TEST_ASSERT_EQUAL_MEMORY(KIT_DEVICE_ID, hello + 2, strlen(KIT_DEVICE_ID));
    const uint8_t *proof = hello + 2 + CONTRACT_DEVICE_ID_MAX;
    for (size_t i = 0; i < CONTRACT_PROOF_LEN; i++) {
        TEST_ASSERT_EQUAL_HEX8((uint8_t)(challenge[2 + i] + i), proof[i]);
    }
    TEST_ASSERT_EQUAL_MESSAGE(0, kit_event_count(), "link is up before the server accepted the device");
}

static void test_link_is_up_only_after_server_welcome(void)
{
    link_session_connected(&session);
    kit_server_vector("server challenge");
    TEST_ASSERT_FALSE(link_session_ready(&session));
    kit_server_vector("server welcome");

    TEST_ASSERT_TRUE(link_session_ready(&session));
    TEST_ASSERT_EQUAL(1, kit_event_count());
    TEST_ASSERT_EQUAL(CORE_EV_LINK_UP, kit_event(0).type);
    TEST_ASSERT_EQUAL(0, kit_closed());
}

static void test_drop_of_accepted_link_is_reported_once_and_link_comes_back(void)
{
    kit_connect_and_accept();
    link_session_disconnected(&session);
    link_session_disconnected(&session);
    TEST_ASSERT_FALSE(link_session_ready(&session));
    TEST_ASSERT_EQUAL(1, kit_events_of(CORE_EV_LINK_DOWN));

    kit_connect_and_accept();
    TEST_ASSERT_EQUAL(2, kit_events_of(CORE_EV_LINK_UP));
    TEST_ASSERT_EQUAL(CORE_EV_LINK_UP, kit_event(kit_event_count() - 1).type);
}

static void test_drop_during_handshake_tells_core_nothing(void)
{
    link_session_connected(&session);
    kit_server_vector("server challenge");
    link_session_disconnected(&session);
    TEST_ASSERT_EQUAL(0, kit_event_count());
}

static void test_message_out_of_handshake_order_breaks_connection(void)
{
    link_session_connected(&session);
    kit_server_vector("server welcome");
    TEST_ASSERT_EQUAL(1, kit_closed());
    TEST_ASSERT_FALSE(link_session_ready(&session));

    kit_start();
    link_session_connected(&session);
    kit_server_vector("server challenge");
    kit_server_vector("server ack");
    TEST_ASSERT_EQUAL(1, kit_closed());

    kit_start();
    link_session_connected(&session);
    kit_server_vector("server challenge");
    kit_server_vector("server challenge");
    TEST_ASSERT_EQUAL(1, kit_closed());
    TEST_ASSERT_EQUAL_MESSAGE(1, kit_sent_count(), "second hello sent");
    TEST_ASSERT_EQUAL(0, kit_event_count());
}

static void test_broken_message_during_handshake_breaks_connection(void)
{
    link_session_connected(&session);
    const uint8_t broken[] = {CONTRACT_VERSION, CONTRACT_CHALLENGE, 1, 2, 3};
    kit_server(broken, sizeof(broken));
    TEST_ASSERT_EQUAL(1, kit_closed());
    TEST_ASSERT_EQUAL(0, kit_sent_count());

    kit_start();
    link_session_connected(&session);
    link_session_receive(&session, false, (const uint8_t *)"hi", 2, 0, 2);
    TEST_ASSERT_EQUAL_MESSAGE(1, kit_closed(), "text message during handshake");
}

static void test_failed_signature_breaks_connection_without_hello(void)
{
    kit_prove_fails();
    link_session_connected(&session);
    kit_server_vector("server challenge");
    TEST_ASSERT_EQUAL(0, kit_sent_count());
    TEST_ASSERT_EQUAL(1, kit_closed());
}

static void test_silent_server_during_handshake_is_dropped_after_timeout(void)
{
    link_session_connected(&session);
    link_session_tick(&session, LINK_HANDSHAKE_TIMEOUT_MS - 1);
    TEST_ASSERT_EQUAL(0, kit_closed());
    link_session_tick(&session, 1);
    TEST_ASSERT_EQUAL_MESSAGE(1, kit_closed(), "no challenge");

    kit_start();
    link_session_connected(&session);
    link_session_tick(&session, LINK_HANDSHAKE_TIMEOUT_MS - 1);
    kit_server_vector("server challenge");
    link_session_tick(&session, LINK_HANDSHAKE_TIMEOUT_MS - 1);
    TEST_ASSERT_EQUAL_MESSAGE(0, kit_closed(), "the wait restarts after hello");
    link_session_tick(&session, 1);
    TEST_ASSERT_EQUAL_MESSAGE(1, kit_closed(), "no welcome");

    kit_start();
    kit_connect_and_accept();
    link_session_tick(&session, 10 * LINK_HANDSHAKE_TIMEOUT_MS);
    TEST_ASSERT_EQUAL_MESSAGE(0, kit_closed(), "accepted link is not timed out");
}

static void test_nothing_is_sent_before_server_accepts_device(void)
{
    const core_msg_t started = {.type = CORE_MSG_REC_STARTED, .id = {.boot = 1, .seq = 1}};
    const int16_t samples[] = {1, 2};
    TEST_ASSERT_FALSE(link_session_send_msg(&session, &started, 0));
    link_session_connected(&session);
    kit_server_vector("server challenge");
    TEST_ASSERT_FALSE(link_session_send_msg(&session, &started, 0));
    TEST_ASSERT_FALSE(link_session_send_audio(&session, started.id, 1, samples, 2));
    TEST_ASSERT_EQUAL_MESSAGE(1, kit_sent_count(), "only hello may leave before welcome");

    kit_server_vector("server welcome");
    TEST_ASSERT_TRUE(link_session_send_msg(&session, &started, 0));
    TEST_ASSERT_TRUE(link_session_send_audio(&session, started.id, 1, samples, 2));
    TEST_ASSERT_EQUAL(3, kit_sent_count());
    size_t len;
    TEST_ASSERT_EQUAL_HEX8(CONTRACT_REC_STARTED, kit_sent(1, &len)[1]);
    TEST_ASSERT_EQUAL_HEX8(CONTRACT_AUDIO, kit_sent(2, &len)[1]);

    link_session_disconnected(&session);
    TEST_ASSERT_FALSE(link_session_send_msg(&session, &started, 0));
}

static void test_bad_device_id_never_starts_handshake(void)
{
    const link_io_t io = session.io;
    link_session_init(&session, &io, "room 1");
    link_session_connected(&session);
    kit_server_vector("server challenge");
    TEST_ASSERT_EQUAL(0, kit_sent_count());
    TEST_ASSERT_EQUAL(1, kit_closed());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_challenge_is_answered_with_hello_signed_by_device_key);
    RUN_TEST(test_link_is_up_only_after_server_welcome);
    RUN_TEST(test_drop_of_accepted_link_is_reported_once_and_link_comes_back);
    RUN_TEST(test_drop_during_handshake_tells_core_nothing);
    RUN_TEST(test_message_out_of_handshake_order_breaks_connection);
    RUN_TEST(test_broken_message_during_handshake_breaks_connection);
    RUN_TEST(test_failed_signature_breaks_connection_without_hello);
    RUN_TEST(test_silent_server_during_handshake_is_dropped_after_timeout);
    RUN_TEST(test_nothing_is_sent_before_server_accepts_device);
    RUN_TEST(test_bad_device_id_never_starts_handshake);
    return UNITY_END();
}

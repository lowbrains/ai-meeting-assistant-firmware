// Сообщения сервера при принятой связи: каждое становится своим событием ядра, а битое, непонятное и
// слишком большое отбрасывается, не обрывая связь. Внутри ответа битый кадр и ответ длиннее 60 секунд
// доходят до ядра битым кадром: так ядро обрывает ответ с репликой.
#include <string.h>

#include "session_kit.h"
#include "unity.h"
#include "vectors.h"

static size_t mark;

void setUp(void)
{
    kit_start();
    kit_connect_and_accept();
    mark = kit_event_count();
}

void tearDown(void) {}

// Событий после рукопожатия
static size_t new_events(void)
{
    return kit_event_count() - mark;
}

static core_event_t new_event(size_t i)
{
    return kit_event(mark + i);
}

static void test_server_messages_become_core_events(void)
{
    kit_server_vector("server ack");
    kit_server_vector("server protocol_ready");
    kit_server_vector("server error");
    TEST_ASSERT_EQUAL(3, new_events());
    TEST_ASSERT_EQUAL(CORE_EV_SERVER_ACK, new_event(0).type);
    TEST_ASSERT_EQUAL_UINT32(99, new_event(0).ack.frame);
    TEST_ASSERT_EQUAL_UINT32(7, new_event(0).ack.rec_id.seq);
    TEST_ASSERT_EQUAL(CORE_EV_PROTOCOL_READY, new_event(1).type);
    TEST_ASSERT_EQUAL_HEX64(0x1122334455667788ULL, new_event(1).rec_id.boot);
    TEST_ASSERT_EQUAL_UINT32(7, new_event(1).rec_id.seq);
    TEST_ASSERT_EQUAL(CORE_EV_SERVER_ERROR, new_event(2).type);
    TEST_ASSERT_EQUAL_UINT32(7, new_event(2).error_code);
}

static void test_answer_goes_to_core_frame_by_frame(void)
{
    kit_server_vector("server answer_start");
    kit_server_vector("server answer_frame");
    kit_server_answer_frame(CORE_ANSWER_FRAME_MAX_SAMPLES, -5);
    kit_server_vector("server answer_end");
    TEST_ASSERT_EQUAL(4, new_events());
    TEST_ASSERT_EQUAL(CORE_EV_ANSWER_START, new_event(0).type);
    TEST_ASSERT_EQUAL(CORE_EV_ANSWER_FRAME, new_event(1).type);
    TEST_ASSERT_EQUAL(3, new_event(1).answer.count);
    TEST_ASSERT_EQUAL_INT16(0, kit_event_first_sample(mark + 1));
    TEST_ASSERT_EQUAL(CORE_ANSWER_FRAME_MAX_SAMPLES, new_event(2).answer.count);
    TEST_ASSERT_EQUAL_INT16(-5, kit_event_first_sample(mark + 2));
    TEST_ASSERT_EQUAL(CORE_EV_ANSWER_END, new_event(3).type);
}

static void test_broken_unknown_text_and_oversized_messages_are_dropped_and_link_stays(void)
{
    const uint8_t unknown[] = {CONTRACT_VERSION, 0x99};
    const uint8_t other_version[] = {CONTRACT_VERSION + 1, CONTRACT_WELCOME};
    const uint8_t short_ack[] = {CONTRACT_VERSION, CONTRACT_ACK, 1, 2, 3};
    kit_server(unknown, sizeof(unknown));
    kit_server(other_version, sizeof(other_version));
    kit_server(short_ack, sizeof(short_ack));
    link_session_receive(&session, false, (const uint8_t *)"{\"ack\":1}", 9, 0, 9);
    static uint8_t huge[CONTRACT_SERVER_MSG_MAX + 1];
    huge[0] = CONTRACT_VERSION;
    huge[1] = CONTRACT_ERROR;
    kit_server(huge, sizeof(huge));
    // Повторное рукопожатие посреди связи ничего не значит
    kit_server_vector("server challenge");
    kit_server_vector("server welcome");

    TEST_ASSERT_EQUAL(0, new_events());
    TEST_ASSERT_EQUAL(0, kit_closed());
    TEST_ASSERT_EQUAL_MESSAGE(1, kit_sent_count(), "only the first hello was ever sent");
    TEST_ASSERT_TRUE(link_session_ready(&session));

    kit_server_vector("server ack");
    TEST_ASSERT_EQUAL_MESSAGE(1, new_events(), "good message after bad ones still goes through");
}

static void test_message_in_pieces_is_assembled_once(void)
{
    uint8_t ack[VECTOR_MAX];
    const size_t n = vector_bytes("server ack", ack, sizeof(ack));
    link_session_receive(&session, true, ack, 1, 0, n);
    link_session_receive(&session, true, ack + 1, 7, 1, n);
    TEST_ASSERT_EQUAL(0, new_events());
    link_session_receive(&session, true, ack + 8, n - 8, 8, n);
    TEST_ASSERT_EQUAL(1, new_events());
    TEST_ASSERT_EQUAL_UINT32(99, new_event(0).ack.frame);
}

static void test_pieces_out_of_order_or_too_many_bytes_are_dropped(void)
{
    uint8_t ack[VECTOR_MAX];
    const size_t n = vector_bytes("server ack", ack, sizeof(ack));
    link_session_receive(&session, true, ack, 4, 0, n);
    link_session_receive(&session, true, ack + 6, n - 6, 6, n);
    TEST_ASSERT_EQUAL_MESSAGE(0, new_events(), "gap between pieces");

    link_session_receive(&session, true, ack, n, 0, n - 2);
    TEST_ASSERT_EQUAL_MESSAGE(0, new_events(), "piece longer than the message");

    // Огромное сообщение кусками не собирается в память и не доходит до ядра
    static uint8_t piece[1024];
    piece[0] = CONTRACT_VERSION;
    piece[1] = CONTRACT_ERROR;
    const size_t total = 64 * 1024;
    for (size_t off = 0; off < total; off += sizeof(piece)) {
        link_session_receive(&session, true, piece, sizeof(piece), off, total);
    }
    TEST_ASSERT_EQUAL(0, new_events());
    TEST_ASSERT_TRUE(link_session_ready(&session));
}

static void test_message_length_changed_between_pieces_is_dropped(void)
{
    // Первый кусок обещает маленькое сообщение, второй объявляет его огромным: буфер сборки не переполняется
    static uint8_t piece[CONTRACT_SERVER_MSG_MAX * 2];
    memset(piece, 0x55, sizeof(piece));
    piece[0] = CONTRACT_VERSION;
    piece[1] = CONTRACT_ERROR;
    link_session_receive(&session, true, piece, 4, 0, 6);
    link_session_receive(&session, true, piece, sizeof(piece), 4, sizeof(piece) + 4);
    TEST_ASSERT_EQUAL(0, new_events());

    // Длина сменилась, но кусок сам по себе мал: сообщение всё равно не собрано
    link_session_receive(&session, true, piece, 4, 0, 6);
    link_session_receive(&session, true, piece, 4, 4, 8);
    TEST_ASSERT_EQUAL(0, new_events());

    link_session_receive(&session, true, NULL, 4, 0, 4);
    TEST_ASSERT_EQUAL_MESSAGE(0, new_events(), "no data");
    TEST_ASSERT_TRUE(link_session_ready(&session));
    kit_server_vector("server ack");
    TEST_ASSERT_EQUAL(1, new_events());
}

static void test_broken_frame_inside_answer_reaches_core_as_broken_frame(void)
{
    kit_server_vector("server answer_start");
    const uint8_t half_sample[] = {CONTRACT_VERSION, CONTRACT_ANSWER_FRAME, 1, 2, 3};
    kit_server(half_sample, sizeof(half_sample));
    kit_server_answer_frame(4, 1);
    kit_server_vector("server answer_end");

    TEST_ASSERT_EQUAL_MESSAGE(2, new_events(), "rest of the broken answer must not play");
    TEST_ASSERT_EQUAL(CORE_EV_ANSWER_START, new_event(0).type);
    TEST_ASSERT_EQUAL(CORE_EV_ANSWER_FRAME, new_event(1).type);
    TEST_ASSERT_EQUAL(0, new_event(1).answer.count);

    kit_server_vector("server answer_start");
    kit_server_vector("server answer_frame");
    TEST_ASSERT_EQUAL_MESSAGE(4, new_events(), "next answer plays again");
}

static void test_answer_frame_longer_than_100_ms_breaks_answer(void)
{
    kit_server_vector("server answer_start");
    kit_server_answer_frame(CORE_ANSWER_FRAME_MAX_SAMPLES + 1, 1);
    TEST_ASSERT_EQUAL(2, new_events());
    TEST_ASSERT_EQUAL(0, new_event(1).answer.count);
}

static void test_answer_longer_than_60_seconds_is_cut(void)
{
    kit_server_vector("server answer_start");
    const size_t frames = LINK_ANSWER_MAX_SAMPLES / CORE_ANSWER_FRAME_MAX_SAMPLES;
    for (size_t i = 0; i < frames; i++) {
        kit_server_answer_frame(CORE_ANSWER_FRAME_MAX_SAMPLES, 1);
    }
    TEST_ASSERT_EQUAL_MESSAGE(1 + frames, new_events(), "exactly 60 seconds still plays");
    kit_server_answer_frame(1, 1);
    kit_server_answer_frame(1, 1);
    kit_server_vector("server answer_end");
    TEST_ASSERT_EQUAL(2 + frames, new_events());
    TEST_ASSERT_EQUAL(CORE_EV_ANSWER_FRAME, new_event(1 + frames).type);
    TEST_ASSERT_EQUAL(0, new_event(1 + frames).answer.count);
}

static void test_answer_frames_outside_answer_are_dropped(void)
{
    kit_server_vector("server answer_frame");
    kit_server_vector("server answer_end");
    const uint8_t broken[] = {CONTRACT_VERSION, CONTRACT_ANSWER_FRAME, 1};
    kit_server(broken, sizeof(broken));
    TEST_ASSERT_EQUAL(0, new_events());
}

static void test_drop_in_the_middle_of_answer_forgets_it(void)
{
    kit_server_vector("server answer_start");
    link_session_disconnected(&session);
    kit_connect_and_accept();
    mark = kit_event_count();
    kit_server_vector("server answer_frame");
    TEST_ASSERT_EQUAL_MESSAGE(0, new_events(), "frame of an answer from before the drop");
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_server_messages_become_core_events);
    RUN_TEST(test_answer_goes_to_core_frame_by_frame);
    RUN_TEST(test_broken_unknown_text_and_oversized_messages_are_dropped_and_link_stays);
    RUN_TEST(test_message_in_pieces_is_assembled_once);
    RUN_TEST(test_pieces_out_of_order_or_too_many_bytes_are_dropped);
    RUN_TEST(test_message_length_changed_between_pieces_is_dropped);
    RUN_TEST(test_broken_frame_inside_answer_reaches_core_as_broken_frame);
    RUN_TEST(test_answer_frame_longer_than_100_ms_breaks_answer);
    RUN_TEST(test_answer_longer_than_60_seconds_is_cut);
    RUN_TEST(test_answer_frames_outside_answer_are_dropped);
    RUN_TEST(test_drop_in_the_middle_of_answer_forgets_it);
    return UNITY_END();
}

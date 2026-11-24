// Запись и правило 2 минут: начало и остановка кнопкой «Запись», протокол по записи от 2 минут.
#include "core_kit.h"
#include "unity.h"

void setUp(void)
{
    kit_power_on();
    kit_link_up();
    kit_clear();
}

void tearDown(void) {}

static void test_rec_press_starts_recording_with_line_red_eyes_timer_and_server_mark(void)
{
    kit_rec();

    TEST_ASSERT_EQUAL(1, kit_sounds_played());
    TEST_ASSERT_EQUAL(CORE_SOUND_REC_START, kit_sound_at(0));
    TEST_ASSERT_TRUE(kit_eyes().red);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_RECORDING, kit_screen().rec);
    TEST_ASSERT_EQUAL(0, kit_screen().rec_seconds);
    const core_msg_t started = kit_last_sent(CORE_MSG_REC_STARTED);
    TEST_ASSERT_FALSE(started.offline);
    TEST_ASSERT_EQUAL_UINT64(KIT_BOOT, started.id.boot);
    const core_stream_t capture = kit_capture();
    TEST_ASSERT_EQUAL(CORE_STREAM_RECORDING, capture.kind);
    TEST_ASSERT_EQUAL_UINT32(started.id.seq, capture.id.seq);
}

static void test_recording_timer_counts_whole_seconds(void)
{
    kit_rec();
    kit_wait_ms(61500);

    TEST_ASSERT_EQUAL(61, kit_screen().rec_seconds);
}

static void test_stop_after_two_minutes_prepares_protocol(void)
{
    kit_rec();
    const core_id_t id = kit_last_sent(CORE_MSG_REC_STARTED).id;
    kit_wait_ms(120000);
    kit_clear();

    kit_rec();

    TEST_ASSERT_EQUAL(1, kit_sounds_played());
    TEST_ASSERT_EQUAL(CORE_SOUND_REC_STOP_PROTOCOL, kit_sound_at(0));
    TEST_ASSERT_EQUAL(CORE_REC_LINE_PROTOCOL_PREPARING, kit_screen().rec);
    TEST_ASSERT_FALSE(kit_eyes().red);
    const core_msg_t stopped = kit_last_sent(CORE_MSG_REC_STOPPED);
    TEST_ASSERT_EQUAL(CORE_STOP_BUTTON, stopped.reason);
    TEST_ASSERT_EQUAL_UINT32(id.seq, stopped.id.seq);
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_CAPTURE_STOP));
}

static void test_stop_before_two_minutes_needs_no_protocol(void)
{
    kit_rec();
    kit_wait_ms(119900);
    kit_clear();

    kit_rec();

    TEST_ASSERT_EQUAL(1, kit_sounds_played());
    TEST_ASSERT_EQUAL(CORE_SOUND_REC_STOP_SHORT, kit_sound_at(0));
    TEST_ASSERT_EQUAL(CORE_REC_LINE_NONE, kit_screen().rec);
    TEST_ASSERT_EQUAL(CORE_STOP_BUTTON, kit_last_sent(CORE_MSG_REC_STOPPED).reason);
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_CAPTURE_STOP));
}

static void test_every_recording_gets_its_own_id(void)
{
    kit_rec();
    const core_id_t first = kit_last_sent(CORE_MSG_REC_STARTED).id;
    kit_rec();
    kit_rec();
    const core_id_t second = kit_last_sent(CORE_MSG_REC_STARTED).id;

    TEST_ASSERT_EQUAL_UINT64(KIT_BOOT, second.boot);
    TEST_ASSERT_NOT_EQUAL(first.seq, second.seq);
}

static void test_server_protocol_ready_shows_protocol_ready(void)
{
    kit_rec();
    const core_id_t id = kit_last_sent(CORE_MSG_REC_STARTED).id;
    kit_wait_ms(150000);
    kit_rec();

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_protocol_ready(id));

    TEST_ASSERT_EQUAL(CORE_REC_LINE_PROTOCOL_READY, kit_screen().rec);
}

static void test_next_recording_shows_timer_instead_of_protocol(void)
{
    kit_rec();
    const core_id_t id = kit_last_sent(CORE_MSG_REC_STARTED).id;
    kit_wait_ms(150000);
    kit_rec();
    kit_protocol_ready(id);

    kit_rec();

    TEST_ASSERT_EQUAL(CORE_REC_LINE_RECORDING, kit_screen().rec);
    TEST_ASSERT_EQUAL(0, kit_screen().rec_seconds);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_rec_press_starts_recording_with_line_red_eyes_timer_and_server_mark);
    RUN_TEST(test_recording_timer_counts_whole_seconds);
    RUN_TEST(test_stop_after_two_minutes_prepares_protocol);
    RUN_TEST(test_stop_before_two_minutes_needs_no_protocol);
    RUN_TEST(test_every_recording_gets_its_own_id);
    RUN_TEST(test_server_protocol_ready_shows_protocol_ready);
    RUN_TEST(test_next_recording_shows_timer_instead_of_protocol);
    return UNITY_END();
}

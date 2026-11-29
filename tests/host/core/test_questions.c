// Вопросы: пока держат «Вопросы», устройство слушает; после отпускания ждёт ответа до 15 секунд и говорит его.
#include "core_kit.h"
#include "unity.h"

void setUp(void)
{
    kit_power_on();
    kit_link_up();
    kit_clear();
}

void tearDown(void) {}

static void ask_and_release(void)
{
    kit_ask_press();
    kit_ask_release();
}

static void test_ask_press_without_recording_opens_own_question_stream(void)
{
    kit_ask_press();

    TEST_ASSERT_EQUAL(1, kit_sounds_played());
    TEST_ASSERT_EQUAL(CORE_SOUND_ASK_TONE, kit_sound_at(0));
    TEST_ASSERT_EQUAL(CORE_LOOK_LISTEN, kit_eyes().look);
    TEST_ASSERT_EQUAL(CORE_ASK_LINE_LISTENING, kit_screen().ask);
    const core_msg_t started = kit_last_sent(CORE_MSG_QUESTION_STARTED);
    TEST_ASSERT_FALSE(started.in_recording);
    const core_stream_t capture = kit_capture();
    TEST_ASSERT_EQUAL(CORE_STREAM_QUESTION, capture.kind);
    TEST_ASSERT_EQUAL_UINT32(started.id.seq, capture.id.seq);
}

static void test_ask_release_without_recording_closes_stream_and_thinks(void)
{
    kit_ask_press();
    const core_id_t stream = kit_last_sent(CORE_MSG_QUESTION_STARTED).id;
    kit_clear();

    kit_ask_release();

    TEST_ASSERT_EQUAL(CORE_LOOK_THINK, kit_eyes().look);
    TEST_ASSERT_EQUAL(CORE_ASK_LINE_THINKING, kit_screen().ask);
    const core_msg_t ended = kit_last_sent(CORE_MSG_QUESTION_ENDED);
    TEST_ASSERT_FALSE(ended.in_recording);
    TEST_ASSERT_EQUAL_UINT32(stream.seq, ended.id.seq);
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_CAPTURE_STOP));
}

static void test_question_during_recording_is_marked_inside_recording(void)
{
    kit_rec();
    const core_id_t rec = kit_last_sent(CORE_MSG_REC_STARTED).id;
    kit_wait_ms(5000);
    kit_clear();

    kit_ask_press();

    TEST_ASSERT_EQUAL(CORE_SOUND_ASK_TONE, kit_sound_at(0));
    TEST_ASSERT_EQUAL(CORE_LOOK_LISTEN, kit_eyes().look);
    TEST_ASSERT_TRUE(kit_eyes().red);
    const core_msg_t started = kit_last_sent(CORE_MSG_QUESTION_STARTED);
    TEST_ASSERT_TRUE(started.in_recording);
    TEST_ASSERT_EQUAL_UINT32(rec.seq, started.id.seq);
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_CAPTURE_START));

    kit_ask_release();

    const core_msg_t ended = kit_last_sent(CORE_MSG_QUESTION_ENDED);
    TEST_ASSERT_TRUE(ended.in_recording);
    TEST_ASSERT_EQUAL_UINT32(rec.seq, ended.id.seq);
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_CAPTURE_STOP));
    TEST_ASSERT_EQUAL(CORE_LOOK_THINK, kit_eyes().look);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_RECORDING, kit_screen().rec);
}

static void test_answer_speaks_with_sound_arcs_then_previous_state_returns(void)
{
    ask_and_release();
    kit_clear();

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_answer_start());
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_ANSWER_START));
    TEST_ASSERT_EQUAL(CORE_LOOK_SPEAK, kit_eyes().look);
    TEST_ASSERT_EQUAL(CORE_ASK_LINE_NONE, kit_screen().ask);

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_answer_frame(320));
    const core_action_t *frame = kit_last(CORE_ACT_ANSWER_FRAME);
    TEST_ASSERT_NOT_NULL(frame);
    TEST_ASSERT_EQUAL(320, frame->answer.count);
    TEST_ASSERT_NOT_NULL(frame->answer.samples);

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_answer_end());
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_ANSWER_END));
    TEST_ASSERT_EQUAL(CORE_LOOK_IDLE, kit_eyes().look);
    TEST_ASSERT_FALSE(kit_eyes().red);
    TEST_ASSERT_EQUAL(CORE_ASK_LINE_NONE, kit_screen().ask);
    TEST_ASSERT_EQUAL(0, kit_times_played(CORE_SOUND_ANSWER_FAILED));
}

static void test_answer_during_recording_returns_to_red_eyes_and_timer(void)
{
    kit_rec();
    ask_and_release();
    kit_answer_start();
    kit_answer_frame(320);

    kit_answer_end();

    TEST_ASSERT_TRUE(kit_eyes().red);
    TEST_ASSERT_EQUAL(CORE_LOOK_IDLE, kit_eyes().look);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_RECORDING, kit_screen().rec);
}

static void test_fifteen_seconds_without_answer_says_it_failed(void)
{
    ask_and_release();
    kit_wait_ms(14900);
    TEST_ASSERT_EQUAL(0, kit_times_played(CORE_SOUND_ANSWER_FAILED));

    kit_wait_ms(100);

    TEST_ASSERT_EQUAL(1, kit_times_played(CORE_SOUND_ANSWER_FAILED));
    TEST_ASSERT_EQUAL(CORE_LOOK_IDLE, kit_eyes().look);
    TEST_ASSERT_EQUAL(CORE_ASK_LINE_NONE, kit_screen().ask);
    TEST_ASSERT_EQUAL(CORE_REJECTED, kit_answer_start());
}

static void test_answer_that_stops_coming_for_fifteen_seconds_is_cut(void)
{
    ask_and_release();
    kit_answer_start();
    kit_answer_frame(320);
    kit_wait_ms(14900);
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_ANSWER_END));

    kit_wait_ms(100);

    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_ANSWER_END));
    TEST_ASSERT_EQUAL(1, kit_times_played(CORE_SOUND_ANSWER_FAILED));
    TEST_ASSERT_EQUAL(CORE_LOOK_IDLE, kit_eyes().look);
}

static void test_answer_frames_keep_long_answer_going(void)
{
    ask_and_release();
    kit_answer_start();
    for (int i = 0; i < 4; i++) {
        kit_wait_ms(10000);
        kit_answer_frame(320);
    }

    TEST_ASSERT_EQUAL(0, kit_times_played(CORE_SOUND_ANSWER_FAILED));
    TEST_ASSERT_EQUAL(CORE_LOOK_SPEAK, kit_eyes().look);
    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_answer_end());
}

static void test_new_ask_press_while_waiting_or_answering_does_nothing(void)
{
    ask_and_release();

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_ask_press());
    TEST_ASSERT_EQUAL(0, kit_last_feed_count());
    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_ask_release());
    TEST_ASSERT_EQUAL(0, kit_last_feed_count());

    kit_answer_start();

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_ask_press());
    TEST_ASSERT_EQUAL(0, kit_last_feed_count());
    TEST_ASSERT_EQUAL(CORE_LOOK_SPEAK, kit_eyes().look);
}

static void test_rec_press_while_question_is_held_does_nothing(void)
{
    kit_ask_press();

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_rec());
    TEST_ASSERT_EQUAL(0, kit_last_feed_count());

    kit_ask_release();
    kit_answer_start();
    kit_answer_end();
    kit_rec();
    kit_ask_press();

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_rec());
    TEST_ASSERT_EQUAL(0, kit_last_feed_count());
    TEST_ASSERT_EQUAL(CORE_REC_LINE_RECORDING, kit_screen().rec);
}

static void test_rec_press_while_waiting_for_answer_starts_recording(void)
{
    ask_and_release();

    kit_rec();

    TEST_ASSERT_EQUAL(CORE_REC_LINE_RECORDING, kit_screen().rec);
    TEST_ASSERT_EQUAL(CORE_LOOK_THINK, kit_eyes().look);
    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_answer_start());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ask_press_without_recording_opens_own_question_stream);
    RUN_TEST(test_ask_release_without_recording_closes_stream_and_thinks);
    RUN_TEST(test_question_during_recording_is_marked_inside_recording);
    RUN_TEST(test_answer_speaks_with_sound_arcs_then_previous_state_returns);
    RUN_TEST(test_answer_during_recording_returns_to_red_eyes_and_timer);
    RUN_TEST(test_fifteen_seconds_without_answer_says_it_failed);
    RUN_TEST(test_answer_that_stops_coming_for_fifteen_seconds_is_cut);
    RUN_TEST(test_answer_frames_keep_long_answer_going);
    RUN_TEST(test_new_ask_press_while_waiting_or_answering_does_nothing);
    RUN_TEST(test_rec_press_while_question_is_held_does_nothing);
    RUN_TEST(test_rec_press_while_waiting_for_answer_starts_recording);
    return UNITY_END();
}

// Сценарии режимов и всё вместе: нажатия от начала до конца, как на встрече.
#include "core_kit.h"
#include "unity.h"

void setUp(void)
{
    kit_power_on();
    kit_link_up();
    kit_clear();
}

void tearDown(void) {}

static void test_recording_until_second_press_and_two_minute_rule(void)
{
    kit_rec();
    kit_wait_ms(150000);
    kit_rec();
    TEST_ASSERT_EQUAL(CORE_REC_LINE_PROTOCOL_PREPARING, kit_screen().rec);
    kit_protocol_ready(kit_last_sent(CORE_MSG_REC_STOPPED).id);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_PROTOCOL_READY, kit_screen().rec);

    kit_rec();
    kit_wait_ms(40000);
    kit_rec();

    const core_sound_t plays[] = {CORE_SOUND_REC_START, CORE_SOUND_REC_STOP_PROTOCOL, CORE_SOUND_REC_START,
                                  CORE_SOUND_REC_STOP_SHORT};
    kit_assert_sounds(plays, 4);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_NONE, kit_screen().rec);
    TEST_ASSERT_FALSE(kit_eyes().red);
}

static void test_recording_with_question(void)
{
    kit_rec();
    const core_id_t rec = kit_last_sent(CORE_MSG_REC_STARTED).id;
    kit_wait_ms(30000);
    kit_ask_press();
    kit_wait_ms(3000);
    kit_ask_release();
    kit_wait_ms(2000);
    kit_answer_start();
    for (int i = 0; i < 5; i++) {
        kit_answer_frame(1600);
    }
    kit_answer_end();
    kit_wait_ms(100000);
    kit_rec();

    const core_msg_type_t sent[] = {CORE_MSG_REC_STARTED, CORE_MSG_QUESTION_STARTED, CORE_MSG_QUESTION_ENDED,
                                    CORE_MSG_REC_STOPPED};
    kit_assert_sent(sent, 4);
    TEST_ASSERT_TRUE(kit_last_sent(CORE_MSG_QUESTION_STARTED).in_recording);
    TEST_ASSERT_EQUAL_UINT32(rec.seq, kit_last_sent(CORE_MSG_QUESTION_ENDED).id.seq);
    const core_sound_t plays[] = {CORE_SOUND_REC_START, CORE_SOUND_ASK_TONE, CORE_SOUND_REC_STOP_PROTOCOL};
    kit_assert_sounds(plays, 3);
    TEST_ASSERT_EQUAL(5, kit_count(CORE_ACT_ANSWER_FRAME));
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_CAPTURE_START));
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_CAPTURE_STOP));
}

static void test_question_without_recording(void)
{
    kit_ask_press();
    kit_wait_ms(3000);
    kit_ask_release();
    kit_answer_start();
    kit_answer_frame(1600);
    kit_answer_end();

    const core_msg_type_t sent[] = {CORE_MSG_QUESTION_STARTED, CORE_MSG_QUESTION_ENDED};
    kit_assert_sent(sent, 2);
    const core_msg_t started = kit_last_sent(CORE_MSG_QUESTION_STARTED);
    TEST_ASSERT_FALSE(started.in_recording);
    TEST_ASSERT_EQUAL_UINT32(started.id.seq, kit_last_sent(CORE_MSG_QUESTION_ENDED).id.seq);
    const core_sound_t plays[] = {CORE_SOUND_ASK_TONE};
    kit_assert_sounds(plays, 1);
    for (size_t i = 0; i < kit_total(); i++) {
        if (kit_action(i)->type == CORE_ACT_EYES) {
            TEST_ASSERT_FALSE_MESSAGE(kit_action(i)->eyes.red, "eyes turned red without recording");
        }
    }
}

static void test_without_recording_audio_is_captured_only_while_ask_is_held(void)
{
    kit_ask_press();
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_CAPTURE_START));
    TEST_ASSERT_EQUAL(CORE_STREAM_QUESTION, kit_capture().kind);
    kit_wait_ms(2000);
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_CAPTURE_STOP));

    kit_ask_release();
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_CAPTURE_STOP));

    kit_answer_start();
    kit_answer_frame(320);
    kit_answer_end();
    kit_link_down();
    kit_link_up();
    kit_error(1);
    kit_wait_ms(60000);

    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_CAPTURE_START));
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_CAPTURE_STOP));
}

static void test_everything_together(void)
{
    kit_rec();
    kit_wait_ms(20000);
    kit_ask_press();
    kit_wait_ms(2000);
    kit_ask_release();
    kit_answer_start();
    kit_answer_frame(320);
    kit_answer_end();
    kit_link_down();
    kit_wait_ms(60000);
    TEST_ASSERT_EQUAL(240, kit_screen().offline_left_s);
    kit_link_up();
    kit_ask_press();
    kit_ask_release();
    kit_wait_ms(15000);
    kit_wait_ms(30000);
    kit_rec();

    const core_sound_t plays[] = {CORE_SOUND_REC_START, CORE_SOUND_ASK_TONE, CORE_SOUND_LINK_LOST,
                                  CORE_SOUND_ASK_TONE, CORE_SOUND_ANSWER_FAILED, CORE_SOUND_REC_STOP_PROTOCOL};
    kit_assert_sounds(plays, 6);
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_BUFFER_HOLD));
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_BUFFER_RESEND));
    TEST_ASSERT_EQUAL(CORE_STOP_BUTTON, kit_last_sent(CORE_MSG_REC_STOPPED).reason);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_PROTOCOL_PREPARING, kit_screen().rec);
    TEST_ASSERT_FALSE(kit_eyes().dim);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_recording_until_second_press_and_two_minute_rule);
    RUN_TEST(test_recording_with_question);
    RUN_TEST(test_question_without_recording);
    RUN_TEST(test_without_recording_audio_is_captured_only_while_ask_is_held);
    RUN_TEST(test_everything_together);
    return UNITY_END();
}

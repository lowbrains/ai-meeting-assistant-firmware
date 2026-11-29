// Обрыв связи: запись переживает обрыв не дольше 5 минут, звук копится в буфере и досылается, когда связь вернётся.
#include "core_kit.h"
#include "unity.h"

void setUp(void)
{
    kit_power_on();
    kit_link_up();
    kit_clear();
}

void tearDown(void) {}

static void test_link_loss_during_recording_warns_dims_eyes_counts_down_and_holds_audio(void)
{
    kit_rec();
    kit_wait_ms(10000);
    kit_clear();

    kit_link_down();

    TEST_ASSERT_EQUAL(1, kit_sounds_played());
    TEST_ASSERT_EQUAL(CORE_SOUND_LINK_LOST, kit_sound_at(0));
    TEST_ASSERT_TRUE(kit_eyes().dim);
    TEST_ASSERT_TRUE(kit_eyes().red);
    TEST_ASSERT_FALSE(kit_screen().link);
    TEST_ASSERT_EQUAL(300, kit_screen().offline_left_s);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_RECORDING, kit_screen().rec);
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_BUFFER_HOLD));
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_CAPTURE_STOP));
}

static void test_outage_countdown_goes_down_every_second(void)
{
    kit_rec();
    kit_link_down();

    kit_wait_ms(1000);
    TEST_ASSERT_EQUAL(299, kit_screen().offline_left_s);
    kit_wait_ms(60000);
    TEST_ASSERT_EQUAL(239, kit_screen().offline_left_s);
}

static void test_link_return_resends_buffer_and_shows_server_ok(void)
{
    kit_rec();
    kit_link_down();
    kit_wait_ms(30000);
    kit_clear();

    kit_link_up();

    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_BUFFER_RESEND));
    TEST_ASSERT_TRUE(kit_screen().link);
    TEST_ASSERT_EQUAL(0, kit_screen().offline_left_s);
    TEST_ASSERT_FALSE(kit_eyes().dim);
    TEST_ASSERT_EQUAL(0, kit_sounds_played());
    TEST_ASSERT_EQUAL(CORE_REC_LINE_RECORDING, kit_screen().rec);
}

static void test_five_minutes_without_link_stops_recording(void)
{
    kit_rec();
    const core_id_t rec = kit_last_sent(CORE_MSG_REC_STARTED).id;
    kit_link_down();
    kit_wait_ms(299900);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_RECORDING, kit_screen().rec);
    TEST_ASSERT_EQUAL(1, kit_screen().offline_left_s);
    kit_clear();

    kit_wait_ms(100);

    TEST_ASSERT_EQUAL(1, kit_sounds_played());
    TEST_ASSERT_EQUAL(CORE_SOUND_LINK_STOP, kit_sound_at(0));
    const core_msg_t stopped = kit_last_sent(CORE_MSG_REC_STOPPED);
    TEST_ASSERT_EQUAL(CORE_STOP_LINK_LOST, stopped.reason);
    TEST_ASSERT_EQUAL_UINT32(rec.seq, stopped.id.seq);
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_CAPTURE_STOP));
    TEST_ASSERT_FALSE(kit_eyes().red);
    TEST_ASSERT_TRUE(kit_eyes().dim);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_PROTOCOL_PREPARING, kit_screen().rec);
    TEST_ASSERT_EQUAL(0, kit_screen().offline_left_s);
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_BUFFER_ERASE));
}

static void test_buffer_waits_for_link_after_outage_stop(void)
{
    kit_rec();
    kit_link_down();
    kit_wait_ms(300000);
    kit_wait_ms(600000);
    kit_clear();

    kit_link_up();

    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_BUFFER_RESEND));
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_BUFFER_ERASE));
}

static void test_rec_press_without_link_starts_as_outage_with_both_lines(void)
{
    kit_power_on();
    kit_clear();

    kit_rec();

    TEST_ASSERT_EQUAL(2, kit_sounds_played());
    TEST_ASSERT_EQUAL(CORE_SOUND_REC_START, kit_sound_at(0));
    TEST_ASSERT_EQUAL(CORE_SOUND_LINK_LOST, kit_sound_at(1));
    TEST_ASSERT_TRUE(kit_last_sent(CORE_MSG_REC_STARTED).offline);
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_BUFFER_HOLD));
    TEST_ASSERT_EQUAL(CORE_STREAM_RECORDING, kit_capture().kind);
    TEST_ASSERT_TRUE(kit_eyes().red);
    TEST_ASSERT_TRUE(kit_eyes().dim);
    TEST_ASSERT_EQUAL(300, kit_screen().offline_left_s);

    kit_wait_ms(300000);

    TEST_ASSERT_EQUAL(1, kit_times_played(CORE_SOUND_LINK_STOP));
    TEST_ASSERT_EQUAL(CORE_STOP_LINK_LOST, kit_last_sent(CORE_MSG_REC_STOPPED).reason);
}

static void test_link_loss_without_recording_only_dims_eyes(void)
{
    kit_link_down();

    TEST_ASSERT_EQUAL(0, kit_sounds_played());
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_BUFFER_HOLD));
    TEST_ASSERT_TRUE(kit_eyes().dim);
    TEST_ASSERT_FALSE(kit_screen().link);
    TEST_ASSERT_EQUAL(0, kit_screen().offline_left_s);
}

static void test_each_outage_in_recording_gets_fresh_five_minutes(void)
{
    kit_rec();
    kit_link_down();
    kit_wait_ms(240000);
    kit_link_up();
    kit_clear();

    kit_link_down();

    TEST_ASSERT_EQUAL(1, kit_times_played(CORE_SOUND_LINK_LOST));
    TEST_ASSERT_EQUAL(300, kit_screen().offline_left_s);
}

static void test_server_ack_drops_confirmed_audio_of_that_recording_from_buffer(void)
{
    kit_rec();
    const core_id_t rec = kit_last_sent(CORE_MSG_REC_STARTED).id;
    kit_clear();

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_ack(rec, 500));

    const core_action_t *ack = kit_last(CORE_ACT_BUFFER_ACK);
    TEST_ASSERT_NOT_NULL(ack);
    TEST_ASSERT_EQUAL_HEX64(rec.boot, ack->ack.rec_id.boot);
    TEST_ASSERT_EQUAL_UINT32(rec.seq, ack->ack.rec_id.seq);
    TEST_ASSERT_EQUAL_UINT32(500, ack->ack.frame);
}

static void test_late_ack_of_previous_recording_keeps_its_own_id(void)
{
    kit_rec();
    const core_id_t first = kit_last_sent(CORE_MSG_REC_STARTED).id;
    kit_rec();
    kit_rec();
    kit_clear();

    // Буфер удаляет по паре «запись, кадр»: позднее подтверждение первой записи не трогает вторую
    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_ack(first, 700));
    TEST_ASSERT_EQUAL_UINT32(first.seq, kit_last(CORE_ACT_BUFFER_ACK)->ack.rec_id.seq);
}

static void test_ack_of_recording_from_another_power_on_is_dropped(void)
{
    kit_rec();
    const core_id_t stranger = {.boot = KIT_BOOT + 1, .seq = 1};
    kit_clear();
    TEST_ASSERT_EQUAL(CORE_REJECTED, kit_ack(stranger, 10));
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_BUFFER_ACK));
}

static void test_outage_stop_while_question_is_held_closes_the_question_then_recording(void)
{
    kit_rec();
    const core_id_t rec = kit_last_sent(CORE_MSG_REC_STARTED).id;
    kit_link_down();
    kit_wait_ms(299000);
    kit_ask_press();
    kit_clear();

    kit_wait_ms(1000);

    // Отметки вопроса в записи парные: конец вопроса уходит раньше остановки записи
    const core_msg_type_t sent[] = {CORE_MSG_QUESTION_ENDED, CORE_MSG_REC_STOPPED};
    kit_assert_sent(sent, 2);
    const core_msg_t ended = kit_last_sent(CORE_MSG_QUESTION_ENDED);
    TEST_ASSERT_TRUE(ended.in_recording);
    TEST_ASSERT_EQUAL_UINT32(rec.seq, ended.id.seq);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_PROTOCOL_PREPARING, kit_screen().rec);
    TEST_ASSERT_EQUAL(CORE_LOOK_IDLE, kit_eyes().look);
    TEST_ASSERT_EQUAL(CORE_ASK_LINE_NONE, kit_screen().ask);
    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_ask_release());
    TEST_ASSERT_EQUAL(0, kit_last_feed_count());
}

static void test_full_buffer_stops_recording_like_outage(void)
{
    kit_rec();
    const core_id_t rec = kit_last_sent(CORE_MSG_REC_STARTED).id;
    kit_link_down();
    kit_wait_ms(240000);
    kit_link_up();
    kit_link_down();
    kit_wait_ms(60000);
    kit_clear();

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_buffer_full());

    const core_sound_t sounds[] = {CORE_SOUND_LINK_STOP};
    kit_assert_sounds(sounds, 1);
    const core_msg_t stopped = kit_last_sent(CORE_MSG_REC_STOPPED);
    TEST_ASSERT_EQUAL(CORE_STOP_LINK_LOST, stopped.reason);
    TEST_ASSERT_EQUAL_UINT32(rec.seq, stopped.id.seq);
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_CAPTURE_STOP));
    TEST_ASSERT_FALSE(kit_eyes().red);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_PROTOCOL_PREPARING, kit_screen().rec);
    TEST_ASSERT_EQUAL(0, kit_screen().offline_left_s);
}

static void test_full_buffer_without_recording_changes_nothing(void)
{
    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_buffer_full());

    TEST_ASSERT_EQUAL(0, kit_last_feed_count());
}

static void test_link_up_before_any_recording_resends_nothing(void)
{
    kit_power_on();
    kit_clear();

    kit_link_up();

    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_BUFFER_RESEND));
}

static void test_repeated_link_events_change_nothing(void)
{
    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_link_up());
    TEST_ASSERT_EQUAL(0, kit_last_feed_count());

    kit_rec();
    kit_link_down();
    kit_clear();

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_link_down());
    TEST_ASSERT_EQUAL(0, kit_last_feed_count());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_link_loss_during_recording_warns_dims_eyes_counts_down_and_holds_audio);
    RUN_TEST(test_outage_countdown_goes_down_every_second);
    RUN_TEST(test_link_return_resends_buffer_and_shows_server_ok);
    RUN_TEST(test_five_minutes_without_link_stops_recording);
    RUN_TEST(test_buffer_waits_for_link_after_outage_stop);
    RUN_TEST(test_rec_press_without_link_starts_as_outage_with_both_lines);
    RUN_TEST(test_link_loss_without_recording_only_dims_eyes);
    RUN_TEST(test_each_outage_in_recording_gets_fresh_five_minutes);
    RUN_TEST(test_server_ack_drops_confirmed_audio_of_that_recording_from_buffer);
    RUN_TEST(test_late_ack_of_previous_recording_keeps_its_own_id);
    RUN_TEST(test_ack_of_recording_from_another_power_on_is_dropped);
    RUN_TEST(test_outage_stop_while_question_is_held_closes_the_question_then_recording);
    RUN_TEST(test_full_buffer_stops_recording_like_outage);
    RUN_TEST(test_full_buffer_without_recording_changes_nothing);
    RUN_TEST(test_link_up_before_any_recording_resends_nothing);
    RUN_TEST(test_repeated_link_events_change_nothing);
    return UNITY_END();
}

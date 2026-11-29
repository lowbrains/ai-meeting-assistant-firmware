// Защита ядра: непонятное, битое и слишком длинное событие от сервера отбрасывается и ничего не меняет,
// а битый кадр посреди ответа обрывает ответ. «Ничего не меняет» проверяется поведением: после такого
// события ядро делает то же, что и без него.
#include "core_kit.h"
#include "unity.h"

#define REFERENCE_MAX 4096

typedef void (*steps_t)(void);

static core_action_t reference[REFERENCE_MAX];
static size_t reference_count;

void setUp(void)
{
    kit_power_on();
}

void tearDown(void) {}

// Подать before, событие ev, затем after. Событие должно дать результат expected без единого действия,
// а действия на after должны совпасть с прогоном того же сценария без ev.
static void assert_changes_nothing(steps_t before, core_event_t ev, core_result_t expected, steps_t after)
{
    kit_power_on();
    before();
    size_t mark = kit_total();
    after();
    reference_count = kit_total() - mark;
    TEST_ASSERT_TRUE(reference_count <= REFERENCE_MAX);
    for (size_t i = 0; i < reference_count; i++) {
        reference[i] = *kit_action(mark + i);
    }

    kit_power_on();
    before();
    TEST_ASSERT_EQUAL(expected, kit_feed(ev));
    TEST_ASSERT_EQUAL_MESSAGE(0, kit_last_feed_count(), "dropped event produced actions");
    mark = kit_total();
    after();
    TEST_ASSERT_EQUAL_MESSAGE(reference_count, kit_total() - mark, "behaviour after the event differs");
    for (size_t i = 0; i < reference_count; i++) {
        TEST_ASSERT_TRUE_MESSAGE(kit_actions_equal(&reference[i], kit_action(mark + i)),
                                 "behaviour after the event differs");
    }
}

static void nothing_recorded(void)
{
    kit_link_up();
}

static void waiting_for_answer_in_recording(void)
{
    kit_link_up();
    kit_rec();
    kit_wait_ms(3000);
    kit_ask_press();
    kit_wait_ms(1000);
    kit_ask_release();
}

static void answer_playing(void)
{
    waiting_for_answer_in_recording();
    kit_answer_start();
    kit_answer_frame(320);
}

static void long_recording_stopped(void)
{
    kit_link_up();
    kit_rec();
    kit_wait_ms(150000);
    kit_rec();
}

static void answer_then_finish_recording(void)
{
    kit_answer_start();
    kit_answer_frame(320);
    kit_answer_end();
    kit_wait_ms(125000);
    kit_rec();
}

static void rest_of_answer(void)
{
    kit_answer_frame(320);
    kit_answer_end();
    kit_wait_ms(2000);
}

static void record_two_minutes(void)
{
    kit_rec();
    kit_wait_ms(121000);
    kit_rec();
}

static void protocol_ready_then_new_recording(void)
{
    kit_protocol_ready(kit_last_sent(CORE_MSG_REC_STOPPED).id);
    record_two_minutes();
}

static void test_unknown_event_is_dropped(void)
{
    assert_changes_nothing(waiting_for_answer_in_recording, (core_event_t){.type = (core_event_type_t)250},
                           CORE_REJECTED, answer_then_finish_recording);
}

// Битый кадр посреди ответа обрывает весь ответ: сломанный сервер слышно сразу, остаток ответа не играет
static void assert_broken_frame_cuts_answer(core_event_t broken)
{
    kit_power_on();
    answer_playing();
    kit_clear();

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_feed(broken));

    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_ANSWER_FRAME));
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_ANSWER_END));
    const core_sound_t sounds[] = {CORE_SOUND_ANSWER_FAILED};
    kit_assert_sounds(sounds, 1);
    TEST_ASSERT_EQUAL(CORE_LOOK_IDLE, kit_eyes().look);
    TEST_ASSERT_TRUE(kit_eyes().red);
    TEST_ASSERT_EQUAL(CORE_REJECTED, kit_answer_frame(320));
    TEST_ASSERT_EQUAL(CORE_REJECTED, kit_answer_end());
}

static void test_too_long_answer_frame_cuts_the_answer(void)
{
    static const int16_t samples[CORE_ANSWER_FRAME_MAX_SAMPLES + 1];
    assert_broken_frame_cuts_answer((core_event_t){
        .type = CORE_EV_ANSWER_FRAME, .answer = {.samples = samples, .count = CORE_ANSWER_FRAME_MAX_SAMPLES + 1}});
}

static void test_longest_allowed_answer_frame_plays(void)
{
    answer_playing();

    TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_answer_frame(1600));
    TEST_ASSERT_EQUAL(CORE_LOOK_SPEAK, kit_eyes().look);
}

static void test_empty_answer_frame_cuts_the_answer(void)
{
    assert_broken_frame_cuts_answer(
        (core_event_t){.type = CORE_EV_ANSWER_FRAME, .answer = {.samples = NULL, .count = 320}});

    static const int16_t samples[1];
    assert_broken_frame_cuts_answer(
        (core_event_t){.type = CORE_EV_ANSWER_FRAME, .answer = {.samples = samples, .count = 0}});
}

static void test_answer_without_question_is_dropped(void)
{
    assert_changes_nothing(nothing_recorded, (core_event_t){.type = CORE_EV_ANSWER_START}, CORE_REJECTED,
                           record_two_minutes);
    assert_changes_nothing(nothing_recorded, (core_event_t){.type = CORE_EV_ANSWER_END}, CORE_REJECTED,
                           record_two_minutes);
}

static void test_answer_frame_or_end_before_answer_start_is_dropped(void)
{
    static const int16_t samples[CORE_ANSWER_FRAME_MAX_SAMPLES + 1];
    core_event_t frame = {.type = CORE_EV_ANSWER_FRAME, .answer = {.samples = samples, .count = 320}};
    assert_changes_nothing(waiting_for_answer_in_recording, frame, CORE_REJECTED, answer_then_finish_recording);
    core_event_t too_long = {.type = CORE_EV_ANSWER_FRAME,
                             .answer = {.samples = samples, .count = CORE_ANSWER_FRAME_MAX_SAMPLES + 1}};
    assert_changes_nothing(waiting_for_answer_in_recording, too_long, CORE_REJECTED, answer_then_finish_recording);
    assert_changes_nothing(waiting_for_answer_in_recording, (core_event_t){.type = CORE_EV_ANSWER_END},
                           CORE_REJECTED, answer_then_finish_recording);
}

static void test_second_answer_start_is_dropped(void)
{
    assert_changes_nothing(answer_playing, (core_event_t){.type = CORE_EV_ANSWER_START}, CORE_REJECTED,
                           rest_of_answer);
}

static void test_protocol_ready_for_unknown_recording_is_dropped(void)
{
    core_event_t other_seq = {.type = CORE_EV_PROTOCOL_READY, .rec_id = {.boot = KIT_BOOT, .seq = 999}};
    assert_changes_nothing(long_recording_stopped, other_seq, CORE_REJECTED, protocol_ready_then_new_recording);

    core_event_t other_boot = {.type = CORE_EV_PROTOCOL_READY, .rec_id = {.boot = KIT_BOOT + 1, .seq = 1}};
    assert_changes_nothing(long_recording_stopped, other_boot, CORE_REJECTED, protocol_ready_then_new_recording);
}

static void test_protocol_ready_for_short_recording_is_dropped(void)
{
    kit_link_up();
    kit_rec();
    const core_id_t rec = kit_last_sent(CORE_MSG_REC_STARTED).id;
    kit_wait_ms(30000);
    kit_rec();

    TEST_ASSERT_EQUAL(CORE_REJECTED, kit_protocol_ready(rec));
    TEST_ASSERT_EQUAL(CORE_REC_LINE_NONE, kit_screen().rec);
}

static void test_ack_before_any_recording_is_dropped(void)
{
    assert_changes_nothing(nothing_recorded, (core_event_t){.type = CORE_EV_SERVER_ACK, .ack = {.rec_id = {.boot = KIT_BOOT, .seq = 1}, .frame = 100}},
                           CORE_REJECTED, record_two_minutes);
}

static void test_server_error_changes_nothing(void)
{
    assert_changes_nothing(waiting_for_answer_in_recording,
                           (core_event_t){.type = CORE_EV_SERVER_ERROR, .error_code = 7}, CORE_ACCEPTED,
                           answer_then_finish_recording);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_unknown_event_is_dropped);
    RUN_TEST(test_too_long_answer_frame_cuts_the_answer);
    RUN_TEST(test_longest_allowed_answer_frame_plays);
    RUN_TEST(test_empty_answer_frame_cuts_the_answer);
    RUN_TEST(test_answer_without_question_is_dropped);
    RUN_TEST(test_answer_frame_or_end_before_answer_start_is_dropped);
    RUN_TEST(test_second_answer_start_is_dropped);
    RUN_TEST(test_protocol_ready_for_unknown_recording_is_dropped);
    RUN_TEST(test_protocol_ready_for_short_recording_is_dropped);
    RUN_TEST(test_ack_before_any_recording_is_dropped);
    RUN_TEST(test_server_error_changes_nothing);
    return UNITY_END();
}

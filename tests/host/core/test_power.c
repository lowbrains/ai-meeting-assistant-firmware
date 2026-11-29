// Включение питания: приветствие, глаза просыпаются, записи нет.
#include "core_kit.h"
#include "unity.h"

void setUp(void)
{
    kit_power_on();
}

void tearDown(void) {}

static void test_power_on_greets_and_wakes_blue_eyes_without_recording(void)
{
    TEST_ASSERT_EQUAL(1, kit_sounds_played());
    TEST_ASSERT_EQUAL(CORE_SOUND_GREETING, kit_sound_at(0));
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_EYES_WAKE));
    TEST_ASSERT_FALSE(kit_eyes().red);
    TEST_ASSERT_EQUAL(CORE_LOOK_IDLE, kit_eyes().look);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_NONE, kit_screen().rec);
    TEST_ASSERT_EQUAL(CORE_ASK_LINE_NONE, kit_screen().ask);
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_SEND));
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_CAPTURE_START));
}

static void test_until_link_is_up_eyes_are_dim_and_screen_shows_no_link_without_countdown(void)
{
    TEST_ASSERT_TRUE(kit_eyes().dim);
    TEST_ASSERT_FALSE(kit_screen().link);
    TEST_ASSERT_EQUAL(0, kit_screen().offline_left_s);

    kit_link_up();

    TEST_ASSERT_FALSE(kit_eyes().dim);
    TEST_ASSERT_TRUE(kit_screen().link);
}

static void test_power_on_erases_outage_buffer(void)
{
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_BUFFER_ERASE));
}

static void test_power_reset_mid_recording_forgets_recording_question_and_buffer(void)
{
    kit_link_up();
    kit_rec();
    kit_wait_ms(20000);
    kit_link_down();
    kit_ask_press();

    kit_power_on();

    TEST_ASSERT_EQUAL(1, kit_sounds_played());
    TEST_ASSERT_EQUAL(CORE_SOUND_GREETING, kit_sound_at(0));
    TEST_ASSERT_EQUAL(1, kit_count(CORE_ACT_BUFFER_ERASE));
    TEST_ASSERT_FALSE(kit_eyes().red);
    TEST_ASSERT_EQUAL(CORE_LOOK_IDLE, kit_eyes().look);
    TEST_ASSERT_EQUAL(CORE_REC_LINE_NONE, kit_screen().rec);
    TEST_ASSERT_EQUAL(0, kit_screen().offline_left_s);
    TEST_ASSERT_EQUAL(CORE_ASK_LINE_NONE, kit_screen().ask);

    kit_link_up();
    kit_ask_release();
    kit_wait_ms(400000);

    TEST_ASSERT_EQUAL(1, kit_sounds_played());
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_BUFFER_RESEND));
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_SEND));
    TEST_ASSERT_EQUAL(0, kit_count(CORE_ACT_CAPTURE_START));
    TEST_ASSERT_EQUAL(CORE_REC_LINE_NONE, kit_screen().rec);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_power_on_greets_and_wakes_blue_eyes_without_recording);
    RUN_TEST(test_until_link_is_up_eyes_are_dim_and_screen_shows_no_link_without_countdown);
    RUN_TEST(test_power_on_erases_outage_buffer);
    RUN_TEST(test_power_reset_mid_recording_forgets_recording_question_and_buffer);
    return UNITY_END();
}

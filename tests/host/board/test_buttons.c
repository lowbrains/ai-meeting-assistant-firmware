// Кнопки LyraT V4.3: Rec (GPIO36) подаёт «Запись», Mode (GPIO39) подаёт «Вопросы» нажатием и отпусканием.
#include "device_board_buttons.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void assert_event(int gpio, int change, core_event_type_t expected)
{
    core_event_t ev = {.type = CORE_EV_TICK};
    TEST_ASSERT_TRUE_MESSAGE(device_board_button_event(gpio, change, &ev), "button change gave no event");
    TEST_ASSERT_EQUAL(expected, ev.type);
}

static void assert_nothing(int gpio, int change)
{
    core_event_t ev;
    TEST_ASSERT_FALSE_MESSAGE(device_board_button_event(gpio, change, &ev), "button change gave an event");
}

static void test_rec_press_is_record_button(void)
{
    assert_event(36, BOARD_BUTTON_PRESSED, CORE_EV_REC_PRESS);
}

static void test_rec_release_and_long_hold_give_nothing(void)
{
    assert_nothing(36, BOARD_BUTTON_RELEASE);
    assert_nothing(36, BOARD_BUTTON_LONG_PRESSED);
    assert_nothing(36, BOARD_BUTTON_LONG_RELEASE);
}

static void test_mode_press_and_release_are_question_button(void)
{
    assert_event(39, BOARD_BUTTON_PRESSED, CORE_EV_ASK_PRESS);
    assert_event(39, BOARD_BUTTON_RELEASE, CORE_EV_ASK_RELEASE);
}

static void test_mode_release_after_long_hold_still_ends_question(void)
{
    assert_nothing(39, BOARD_BUTTON_LONG_PRESSED);
    assert_event(39, BOARD_BUTTON_LONG_RELEASE, CORE_EV_ASK_RELEASE);
}

static void test_other_pins_and_unknown_changes_give_nothing(void)
{
    assert_nothing(33, BOARD_BUTTON_PRESSED);
    assert_nothing(34, BOARD_BUTTON_PRESSED);
    assert_nothing(-1, BOARD_BUTTON_PRESSED);
    assert_nothing(36, 0);
    assert_nothing(39, 99);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_rec_press_is_record_button);
    RUN_TEST(test_rec_release_and_long_hold_give_nothing);
    RUN_TEST(test_mode_press_and_release_are_question_button);
    RUN_TEST(test_mode_release_after_long_hold_still_ends_question);
    RUN_TEST(test_other_pins_and_unknown_changes_give_nothing);
    return UNITY_END();
}

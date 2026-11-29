// Реплика закончилась: проигрыватель сообщает ядру, что реплика доиграла. Ядру пока нечего с этим делать,
// поэтому событие принимается и ничего не меняет: после него ядро ведёт себя так же, как без него.
#include "core_kit.h"
#include "unity.h"

#define REFERENCE_MAX 512

void setUp(void)
{
    kit_power_on();
}

void tearDown(void) {}

static core_result_t sound_done(core_sound_t sound)
{
    return kit_feed((core_event_t){.type = CORE_EV_SOUND_DONE, .sound = sound});
}

static void recording_without_link(void)
{
    kit_rec(); // две реплики подряд: «Записываю…» и «Потеряна связь…»
    kit_wait_ms(2000);
}

static void rest_of_recording(void)
{
    kit_link_up();
    kit_wait_ms(130000);
    kit_rec();
}

static void test_sound_done_is_accepted_and_changes_nothing(void)
{
    static core_action_t reference[REFERENCE_MAX];
    recording_without_link();
    size_t mark = kit_total();
    rest_of_recording();
    const size_t reference_count = kit_total() - mark;
    TEST_ASSERT_TRUE(reference_count > 0 && reference_count <= REFERENCE_MAX);
    for (size_t i = 0; i < reference_count; i++) {
        reference[i] = *kit_action(mark + i);
    }

    kit_power_on();
    recording_without_link();
    TEST_ASSERT_EQUAL(CORE_ACCEPTED, sound_done(CORE_SOUND_REC_START));
    TEST_ASSERT_EQUAL(0, kit_last_feed_count());
    TEST_ASSERT_EQUAL(CORE_ACCEPTED, sound_done(CORE_SOUND_LINK_LOST));
    TEST_ASSERT_EQUAL(0, kit_last_feed_count());
    mark = kit_total();
    rest_of_recording();
    TEST_ASSERT_EQUAL(reference_count, kit_total() - mark);
    for (size_t i = 0; i < reference_count; i++) {
        TEST_ASSERT_TRUE_MESSAGE(kit_actions_equal(&reference[i], kit_action(mark + i)),
                                 "behaviour after sound done differs");
    }
}

static void test_sound_done_for_unknown_sound_is_dropped(void)
{
    TEST_ASSERT_EQUAL(CORE_REJECTED, sound_done(CORE_SOUND_COUNT));
    TEST_ASSERT_EQUAL(0, kit_last_feed_count());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_sound_done_is_accepted_and_changes_nothing);
    RUN_TEST(test_sound_done_for_unknown_sound_is_dropped);
    return UNITY_END();
}

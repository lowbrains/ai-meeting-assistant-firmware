// Обвязка тестов ядра: включает ядро, подаёт события и копит выданные действия.
#include "core_kit.h"

#include <string.h>

#include "unity.h"

#define LOG_MAX 8192

static core_t core;
static core_action_t log_actions[LOG_MAX];
static size_t log_count;
static size_t last_feed_count;
static core_eyes_t eyes;
static core_screen_t screen;
// Отсчёты тишины для кадров ответа: длиннее самого длинного допустимого кадра
static const int16_t silence[CORE_ANSWER_FRAME_MAX_SAMPLES + 100];

static void record(const core_out_t *out)
{
    TEST_ASSERT_FALSE_MESSAGE(out->overflow, "core emitted more than CORE_OUT_MAX actions");
    for (size_t i = 0; i < out->count; i++) {
        TEST_ASSERT_TRUE_MESSAGE(log_count < LOG_MAX, "test action log is full");
        const core_action_t *a = &out->actions[i];
        log_actions[log_count++] = *a;
        if (a->type == CORE_ACT_EYES) {
            eyes = a->eyes;
        } else if (a->type == CORE_ACT_SCREEN) {
            screen = a->screen;
        }
    }
    last_feed_count = out->count;
}

void kit_power_on(void)
{
    core_out_t out;
    log_count = 0;
    memset(&eyes, 0, sizeof(eyes));
    memset(&screen, 0, sizeof(screen));
    core_init(&core, KIT_BOOT, &out);
    record(&out);
}

core_result_t kit_feed(core_event_t ev)
{
    core_out_t out;
    core_result_t result = core_handle(&core, &ev, &out);
    record(&out);
    return result;
}

size_t kit_last_feed_count(void)
{
    return last_feed_count;
}

core_result_t kit_rec(void)
{
    return kit_feed((core_event_t){.type = CORE_EV_REC_PRESS});
}

core_result_t kit_ask_press(void)
{
    return kit_feed((core_event_t){.type = CORE_EV_ASK_PRESS});
}

core_result_t kit_ask_release(void)
{
    return kit_feed((core_event_t){.type = CORE_EV_ASK_RELEASE});
}

core_result_t kit_link_up(void)
{
    return kit_feed((core_event_t){.type = CORE_EV_LINK_UP});
}

core_result_t kit_link_down(void)
{
    return kit_feed((core_event_t){.type = CORE_EV_LINK_DOWN});
}

core_result_t kit_buffer_full(void)
{
    return kit_feed((core_event_t){.type = CORE_EV_BUFFER_FULL});
}

core_result_t kit_ack(core_id_t rec_id, uint32_t frame)
{
    return kit_feed((core_event_t){.type = CORE_EV_SERVER_ACK, .ack = {.rec_id = rec_id, .frame = frame}});
}

core_result_t kit_answer_start(void)
{
    return kit_feed((core_event_t){.type = CORE_EV_ANSWER_START});
}

core_result_t kit_answer_frame(size_t count)
{
    TEST_ASSERT_TRUE(count <= sizeof(silence) / sizeof(silence[0]));
    return kit_feed((core_event_t){.type = CORE_EV_ANSWER_FRAME, .answer = {.samples = silence, .count = count}});
}

core_result_t kit_answer_end(void)
{
    return kit_feed((core_event_t){.type = CORE_EV_ANSWER_END});
}

core_result_t kit_protocol_ready(core_id_t rec_id)
{
    return kit_feed((core_event_t){.type = CORE_EV_PROTOCOL_READY, .rec_id = rec_id});
}

core_result_t kit_error(uint32_t code)
{
    return kit_feed((core_event_t){.type = CORE_EV_SERVER_ERROR, .error_code = code});
}

void kit_wait_ms(uint32_t ms)
{
    for (uint32_t done = 0; done < ms; done += 100) {
        uint32_t step = ms - done < 100 ? ms - done : 100;
        TEST_ASSERT_EQUAL(CORE_ACCEPTED, kit_feed((core_event_t){.type = CORE_EV_TICK, .elapsed_ms = step}));
    }
}

void kit_clear(void)
{
    log_count = 0;
}

size_t kit_total(void)
{
    return log_count;
}

const core_action_t *kit_action(size_t i)
{
    TEST_ASSERT_TRUE(i < log_count);
    return &log_actions[i];
}

size_t kit_count(core_action_type_t type)
{
    size_t n = 0;
    for (size_t i = 0; i < log_count; i++) {
        n += log_actions[i].type == type;
    }
    return n;
}

size_t kit_times_played(core_sound_t sound)
{
    size_t n = 0;
    for (size_t i = 0; i < log_count; i++) {
        n += log_actions[i].type == CORE_ACT_PLAY && log_actions[i].sound == sound;
    }
    return n;
}

size_t kit_sounds_played(void)
{
    return kit_count(CORE_ACT_PLAY);
}

core_sound_t kit_sound_at(size_t n)
{
    for (size_t i = 0; i < log_count; i++) {
        if (log_actions[i].type == CORE_ACT_PLAY && n-- == 0) {
            return log_actions[i].sound;
        }
    }
    TEST_FAIL_MESSAGE("no such sound in the log");
    return CORE_SOUND_GREETING;
}

const core_action_t *kit_last(core_action_type_t type)
{
    for (size_t i = log_count; i > 0; i--) {
        if (log_actions[i - 1].type == type) {
            return &log_actions[i - 1];
        }
    }
    return NULL;
}

core_msg_t kit_last_sent(core_msg_type_t type)
{
    for (size_t i = log_count; i > 0; i--) {
        const core_action_t *a = &log_actions[i - 1];
        if (a->type == CORE_ACT_SEND && a->msg.type == type) {
            return a->msg;
        }
    }
    TEST_FAIL_MESSAGE("no such message to the server in the log");
    return (core_msg_t){0};
}

void kit_assert_sounds(const core_sound_t *expected, size_t n)
{
    TEST_ASSERT_EQUAL_MESSAGE(n, kit_sounds_played(), "number of lines and signals");
    for (size_t i = 0; i < n; i++) {
        TEST_ASSERT_EQUAL_MESSAGE(expected[i], kit_sound_at(i), "line or signal out of order");
    }
}

void kit_assert_sent(const core_msg_type_t *expected, size_t n)
{
    size_t found = 0;
    for (size_t i = 0; i < log_count; i++) {
        if (log_actions[i].type != CORE_ACT_SEND) {
            continue;
        }
        TEST_ASSERT_TRUE_MESSAGE(found < n, "more messages to the server than expected");
        TEST_ASSERT_EQUAL_MESSAGE(expected[found], log_actions[i].msg.type, "message to the server out of order");
        found++;
    }
    TEST_ASSERT_EQUAL_MESSAGE(n, found, "fewer messages to the server than expected");
}

core_stream_t kit_capture(void)
{
    const core_action_t *a = kit_last(CORE_ACT_CAPTURE_START);
    TEST_ASSERT_NOT_NULL_MESSAGE(a, "no capture start in the log");
    return a->stream;
}

static bool ids_equal(core_id_t a, core_id_t b)
{
    return a.boot == b.boot && a.seq == b.seq;
}

bool kit_actions_equal(const core_action_t *a, const core_action_t *b)
{
    if (a->type != b->type) {
        return false;
    }
    switch (a->type) {
    case CORE_ACT_PLAY:
        return a->sound == b->sound;
    case CORE_ACT_EYES:
        return a->eyes.red == b->eyes.red && a->eyes.look == b->eyes.look && a->eyes.dim == b->eyes.dim;
    case CORE_ACT_SCREEN:
        return a->screen.rec == b->screen.rec && a->screen.rec_seconds == b->screen.rec_seconds &&
               a->screen.link == b->screen.link && a->screen.offline_left_s == b->screen.offline_left_s &&
               a->screen.ask == b->screen.ask;
    case CORE_ACT_SEND:
        return a->msg.type == b->msg.type && ids_equal(a->msg.id, b->msg.id) && a->msg.offline == b->msg.offline &&
               a->msg.reason == b->msg.reason && a->msg.in_recording == b->msg.in_recording;
    case CORE_ACT_CAPTURE_START:
        return a->stream.kind == b->stream.kind && ids_equal(a->stream.id, b->stream.id);
    case CORE_ACT_ANSWER_FRAME:
        return a->answer.samples == b->answer.samples && a->answer.count == b->answer.count;
    case CORE_ACT_BUFFER_ACK:
        return a->ack.frame == b->ack.frame && a->ack.rec_id.boot == b->ack.rec_id.boot &&
               a->ack.rec_id.seq == b->ack.rec_id.seq;
    // Действия без данных. Без default: новый тип действия компилятор заставит разобрать здесь
    case CORE_ACT_SOUND_CUT:
    case CORE_ACT_EYES_WAKE:
    case CORE_ACT_CAPTURE_STOP:
    case CORE_ACT_ANSWER_START:
    case CORE_ACT_ANSWER_END:
    case CORE_ACT_BUFFER_HOLD:
    case CORE_ACT_BUFFER_RESEND:
    case CORE_ACT_BUFFER_ERASE:
        return true;
    }
    return false;
}

core_eyes_t kit_eyes(void)
{
    return eyes;
}

core_screen_t kit_screen(void)
{
    return screen;
}

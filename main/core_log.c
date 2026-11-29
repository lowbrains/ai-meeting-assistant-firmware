// Журнал ядра: события и решения ядра, строка на каждое.
#include "core_log.h"

#include <inttypes.h>
#include <stdio.h>

#include "esp_log.h"

static const char *TAG = "core";

static const char *event_name(core_event_type_t type)
{
    switch (type) {
    case CORE_EV_REC_PRESS:
        return "rec_press";
    case CORE_EV_ASK_PRESS:
        return "ask_press";
    case CORE_EV_ASK_RELEASE:
        return "ask_release";
    case CORE_EV_LINK_UP:
        return "link_up";
    case CORE_EV_LINK_DOWN:
        return "link_down";
    case CORE_EV_BUFFER_FULL:
        return "buffer_full";
    case CORE_EV_SERVER_ACK:
        return "server_ack";
    case CORE_EV_ANSWER_START:
        return "answer_start";
    case CORE_EV_ANSWER_FRAME:
        return "answer_frame";
    case CORE_EV_ANSWER_END:
        return "answer_end";
    case CORE_EV_PROTOCOL_READY:
        return "protocol_ready";
    case CORE_EV_SERVER_ERROR:
        return "server_error";
    case CORE_EV_TICK:
        return "tick";
    }
    return "?";
}

static const char *sound_name(core_sound_t sound)
{
    switch (sound) {
    case CORE_SOUND_GREETING:
        return "greeting";
    case CORE_SOUND_REC_START:
        return "rec_start";
    case CORE_SOUND_REC_STOP_PROTOCOL:
        return "rec_stop_protocol";
    case CORE_SOUND_REC_STOP_SHORT:
        return "rec_stop_short";
    case CORE_SOUND_LINK_LOST:
        return "link_lost";
    case CORE_SOUND_LINK_STOP:
        return "link_stop";
    case CORE_SOUND_ANSWER_FAILED:
        return "answer_failed";
    case CORE_SOUND_ASK_TONE:
        return "ask_tone";
    }
    return "?";
}

static const char *look_name(core_look_t look)
{
    switch (look) {
    case CORE_LOOK_IDLE:
        return "idle";
    case CORE_LOOK_LISTEN:
        return "listen";
    case CORE_LOOK_THINK:
        return "think";
    case CORE_LOOK_SPEAK:
        return "speak";
    }
    return "?";
}

static const char *msg_name(core_msg_type_t type)
{
    switch (type) {
    case CORE_MSG_REC_STARTED:
        return "rec_started";
    case CORE_MSG_REC_STOPPED:
        return "rec_stopped";
    case CORE_MSG_QUESTION_STARTED:
        return "question_started";
    case CORE_MSG_QUESTION_ENDED:
        return "question_ended";
    }
    return "?";
}

static void log_screen(const core_screen_t *s)
{
    char rec[32];
    switch (s->rec) {
    case CORE_REC_LINE_RECORDING:
        snprintf(rec, sizeof(rec), "recording %02" PRIu32 ":%02" PRIu32 ":%02" PRIu32, s->rec_seconds / 3600,
                 s->rec_seconds / 60 % 60, s->rec_seconds % 60);
        break;
    case CORE_REC_LINE_PROTOCOL_PREPARING:
        snprintf(rec, sizeof(rec), "protocol preparing");
        break;
    case CORE_REC_LINE_PROTOCOL_READY:
        snprintf(rec, sizeof(rec), "protocol ready");
        break;
    default:
        snprintf(rec, sizeof(rec), "no recording");
        break;
    }
    char link[24];
    if (s->link) {
        snprintf(link, sizeof(link), "server ok");
    } else if (s->offline_left_s > 0) {
        snprintf(link, sizeof(link), "no link %02" PRIu32 ":%02" PRIu32, s->offline_left_s / 60, s->offline_left_s % 60);
    } else {
        snprintf(link, sizeof(link), "no link");
    }
    const char *ask = s->ask == CORE_ASK_LINE_LISTENING ? ", listening"
                      : s->ask == CORE_ASK_LINE_THINKING ? ", thinking"
                                                         : "";
    ESP_LOGI(TAG, "screen: %s, %s%s", rec, link, ask);
}

static void log_action(const core_action_t *a)
{
    switch (a->type) {
    case CORE_ACT_PLAY:
        ESP_LOGI(TAG, "play %s", sound_name(a->sound));
        break;
    case CORE_ACT_EYES_WAKE:
        ESP_LOGI(TAG, "eyes wake up");
        break;
    case CORE_ACT_EYES:
        ESP_LOGI(TAG, "eyes: %s, %s%s", a->eyes.red ? "red" : "blue", look_name(a->eyes.look),
                 a->eyes.dim ? ", dim" : "");
        break;
    case CORE_ACT_SCREEN:
        log_screen(&a->screen);
        break;
    case CORE_ACT_SEND:
        ESP_LOGI(TAG, "send %s id=%08" PRIx32 ":%" PRIu32 "%s%s%s", msg_name(a->msg.type), (uint32_t)a->msg.id.boot,
                 a->msg.id.seq, a->msg.type == CORE_MSG_REC_STARTED && a->msg.offline ? " offline" : "",
                 a->msg.type == CORE_MSG_REC_STOPPED
                     ? (a->msg.reason == CORE_STOP_LINK_LOST ? " reason=link_lost" : " reason=button")
                     : "",
                 (a->msg.type == CORE_MSG_QUESTION_STARTED || a->msg.type == CORE_MSG_QUESTION_ENDED)
                     ? (a->msg.in_recording ? " in_recording" : " own_stream")
                     : "");
        break;
    case CORE_ACT_CAPTURE_START:
        ESP_LOGI(TAG, "capture start: %s id=%08" PRIx32 ":%" PRIu32,
                 a->stream.kind == CORE_STREAM_RECORDING ? "recording" : "question", (uint32_t)a->stream.id.boot,
                 a->stream.id.seq);
        break;
    case CORE_ACT_CAPTURE_STOP:
        ESP_LOGI(TAG, "capture stop");
        break;
    case CORE_ACT_ANSWER_START:
        ESP_LOGI(TAG, "answer start");
        break;
    case CORE_ACT_ANSWER_FRAME:
        ESP_LOGI(TAG, "answer frame: %u samples", (unsigned)a->answer.count);
        break;
    case CORE_ACT_ANSWER_END:
        ESP_LOGI(TAG, "answer end");
        break;
    case CORE_ACT_BUFFER_HOLD:
        ESP_LOGI(TAG, "buffer hold");
        break;
    case CORE_ACT_BUFFER_RESEND:
        ESP_LOGI(TAG, "buffer resend");
        break;
    case CORE_ACT_BUFFER_ACK:
        ESP_LOGI(TAG, "buffer ack recording %" PRIu32 " up to frame %" PRIu32, a->ack.rec_id.seq, a->ack.frame);
        break;
    case CORE_ACT_BUFFER_ERASE:
        ESP_LOGI(TAG, "buffer erase");
        break;
    }
}

void core_log_event(const core_event_t *ev, core_result_t result)
{
    if (result == CORE_REJECTED) {
        ESP_LOGW(TAG, "event %s rejected", event_name(ev->type));
    } else if (ev->type != CORE_EV_TICK) {
        ESP_LOGI(TAG, "event %s", event_name(ev->type));
    }
}

void core_log_actions(const core_out_t *out)
{
    for (size_t i = 0; i < out->count; i++) {
        log_action(&out->actions[i]);
    }
    if (out->overflow) {
        ESP_LOGE(TAG, "core produced more than %d actions, the rest were dropped", CORE_OUT_MAX);
    }
}

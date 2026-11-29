// Ядро устройства: что делать на кнопки, связь, сообщения сервера и время. Вход и выход: include/device_core.h.
#include "device_core.h"

#include <string.h>

#define PROTOCOL_MIN_MS (2 * 60 * 1000) // протокол готовится по записи от 2 минут
#define ANSWER_WAIT_MS (15 * 1000)      // столько ждём начала ответа и каждого следующего кадра
#define OUTAGE_LIMIT_MS (5 * 60 * 1000) // запись переживает обрыв связи не дольше 5 минут

static void out_reset(core_out_t *out)
{
    out->count = 0;
    out->overflow = false;
}

// Новое действие заданного типа. Слот обнуляется целиком: поля, которые действию не нужны, остаются нулями.
static core_action_t *emit(core_out_t *out, core_action_type_t type)
{
    static core_action_t spill; // сюда пишет действие сверх CORE_OUT_MAX, чтобы вызывающий не проверял
    core_action_t *a = &spill;
    if (out->count < CORE_OUT_MAX) {
        a = &out->actions[out->count++];
    } else {
        out->overflow = true;
    }
    memset(a, 0, sizeof(*a));
    a->type = type;
    return a;
}

static void play(core_out_t *out, core_sound_t sound)
{
    emit(out, CORE_ACT_PLAY)->sound = sound;
}

static core_msg_t *send(core_out_t *out, core_msg_type_t type, core_id_t id)
{
    core_msg_t *msg = &emit(out, CORE_ACT_SEND)->msg;
    msg->type = type;
    msg->id = id;
    return msg;
}

static bool id_equal(core_id_t a, core_id_t b)
{
    return a.boot == b.boot && a.seq == b.seq;
}

static core_id_t next_id(core_t *core)
{
    return (core_id_t){.boot = core->boot, .seq = ++core->last_seq};
}

// Как вопрос виден на глазах и на заднем экране
static const struct {
    core_look_t look;
    core_ask_line_t ask;
} question_view[] = {
    [CORE_QUESTION_NONE] = {CORE_LOOK_IDLE, CORE_ASK_LINE_NONE},
    [CORE_QUESTION_LISTENING] = {CORE_LOOK_LISTEN, CORE_ASK_LINE_LISTENING},
    [CORE_QUESTION_THINKING] = {CORE_LOOK_THINK, CORE_ASK_LINE_THINKING},
    [CORE_QUESTION_ANSWERING] = {CORE_LOOK_SPEAK, CORE_ASK_LINE_NONE},
};

// Глаза и задний экран выводятся из состояния и выдаются, только когда меняются.
static core_eyes_t eyes_now(const core_t *core)
{
    return (core_eyes_t){.red = core->recording, .look = question_view[core->question].look, .dim = !core->link};
}

static core_rec_line_t rec_line(const core_t *core)
{
    if (core->recording) {
        return CORE_REC_LINE_RECORDING;
    }
    switch (core->protocol) {
    case CORE_PROTOCOL_PREPARING:
        return CORE_REC_LINE_PROTOCOL_PREPARING;
    case CORE_PROTOCOL_READY:
        return CORE_REC_LINE_PROTOCOL_READY;
    default:
        return CORE_REC_LINE_NONE;
    }
}

static core_screen_t screen_now(const core_t *core)
{
    core_screen_t screen = {.rec = rec_line(core), .link = core->link, .ask = question_view[core->question].ask};
    if (core->recording) {
        screen.rec_seconds = (uint32_t)((core->now_ms - core->rec_started_ms) / 1000);
    }
    if (core->recording && !core->link) {
        // Округление вверх: в первую секунду обрыва видно 05:00, в последнюю 00:01
        const uint64_t offline_ms = core->now_ms - core->offline_since_ms;
        const uint64_t left_ms = offline_ms < OUTAGE_LIMIT_MS ? OUTAGE_LIMIT_MS - offline_ms : 0;
        screen.offline_left_s = (uint32_t)((left_ms + 999) / 1000);
    }
    return screen;
}

static bool eyes_equal(core_eyes_t a, core_eyes_t b)
{
    return a.red == b.red && a.look == b.look && a.dim == b.dim;
}

static bool screen_equal(core_screen_t a, core_screen_t b)
{
    return a.rec == b.rec && a.rec_seconds == b.rec_seconds && a.link == b.link &&
           a.offline_left_s == b.offline_left_s && a.ask == b.ask;
}

static void show(core_t *core, core_out_t *out)
{
    core_eyes_t eyes = eyes_now(core);
    core_screen_t screen = screen_now(core);
    if (!core->shown || !eyes_equal(eyes, core->eyes_shown)) {
        emit(out, CORE_ACT_EYES)->eyes = eyes;
        core->eyes_shown = eyes;
    }
    if (!core->shown || !screen_equal(screen, core->screen_shown)) {
        emit(out, CORE_ACT_SCREEN)->screen = screen;
        core->screen_shown = screen;
    }
    core->shown = true;
}

void core_init(core_t *core, uint64_t boot, core_out_t *out)
{
    memset(core, 0, sizeof(*core));
    core->boot = boot;
    out_reset(out);
    play(out, CORE_SOUND_GREETING);
    emit(out, CORE_ACT_EYES_WAKE);
    // После перезапуска кнопкой RST оперативная память могла сохранить звук прежних записей
    emit(out, CORE_ACT_BUFFER_ERASE);
    show(core, out);
}

// Обрыв во время записи: звук и отметки копятся в буфере, пошёл отсчёт 5 минут
static void begin_outage(core_t *core, core_out_t *out)
{
    core->offline_since_ms = core->now_ms;
    play(out, CORE_SOUND_LINK_LOST);
    emit(out, CORE_ACT_BUFFER_HOLD);
}

static void start_recording(core_t *core, core_out_t *out)
{
    core->recording = true;
    core->recorded = true;
    core->rec_id = next_id(core);
    core->rec_started_ms = core->now_ms;
    core->protocol = CORE_PROTOCOL_NONE;
    play(out, CORE_SOUND_REC_START);
    // Без связи запись начинается сразу как обрыв: отметка о начале тоже уходит в буфер
    if (!core->link) {
        begin_outage(core, out);
    }
    send(out, CORE_MSG_REC_STARTED, core->rec_id)->offline = !core->link;
    core_action_t *capture = emit(out, CORE_ACT_CAPTURE_START);
    capture->stream = (core_stream_t){.kind = CORE_STREAM_RECORDING, .id = core->rec_id};
}

static void stop_recording(core_t *core, core_stop_reason_t reason, core_out_t *out)
{
    const bool protocol = core->now_ms - core->rec_started_ms >= PROTOCOL_MIN_MS;
    // Вопрос, который ещё слушали внутри записи, закрывается до её остановки: отметки вопроса в записи
    // парные. Ответа на него не будет: так запись останавливается только без связи.
    if (core->question == CORE_QUESTION_LISTENING && core->question_in_rec) {
        send(out, CORE_MSG_QUESTION_ENDED, core->question_id)->in_recording = true;
        core->question = CORE_QUESTION_NONE;
    }
    core->recording = false;
    // Захват останавливается до отметки: в отметку о стопе модуль звука ставит номер последнего кадра
    emit(out, CORE_ACT_CAPTURE_STOP);
    send(out, CORE_MSG_REC_STOPPED, core->rec_id)->reason = reason;
    if (reason == CORE_STOP_LINK_LOST) {
        play(out, CORE_SOUND_LINK_STOP);
    } else {
        play(out, protocol ? CORE_SOUND_REC_STOP_PROTOCOL : CORE_SOUND_REC_STOP_SHORT);
    }
    core->protocol = protocol ? CORE_PROTOCOL_PREPARING : CORE_PROTOCOL_NONE;
    core->protocol_rec = core->rec_id;
}

static void check_outage_limit(core_t *core, core_out_t *out)
{
    if (core->recording && !core->link && core->now_ms - core->offline_since_ms >= OUTAGE_LIMIT_MS) {
        stop_recording(core, CORE_STOP_LINK_LOST, out);
    }
}

// Вопрос во время записи отмечается в её потоке; без записи звук вопроса идёт своим потоком,
// и только пока держат кнопку.
static void start_question(core_t *core, core_out_t *out)
{
    // Сигнал звучит сразу: реплика, начатая раньше, не звучит поверх вопроса и не попадает в его звук
    emit(out, CORE_ACT_SOUND_CUT);
    play(out, CORE_SOUND_ASK_TONE);
    core->question = CORE_QUESTION_LISTENING;
    core->question_in_rec = core->recording;
    if (core->recording) {
        core->question_id = core->rec_id;
        send(out, CORE_MSG_QUESTION_STARTED, core->question_id)->in_recording = true;
        return;
    }
    core->question_id = next_id(core);
    send(out, CORE_MSG_QUESTION_STARTED, core->question_id);
    core_action_t *capture = emit(out, CORE_ACT_CAPTURE_START);
    capture->stream = (core_stream_t){.kind = CORE_STREAM_QUESTION, .id = core->question_id};
}

static void end_question(core_t *core, core_out_t *out)
{
    if (!core->question_in_rec) {
        emit(out, CORE_ACT_CAPTURE_STOP);
    }
    send(out, CORE_MSG_QUESTION_ENDED, core->question_id)->in_recording = core->question_in_rec;
    core->question = CORE_QUESTION_THINKING;
    core->answer_deadline_ms = core->now_ms + ANSWER_WAIT_MS;
}

static bool answer_frame_ok(const core_samples_t *answer)
{
    return answer->samples != NULL && answer->count > 0 && answer->count <= CORE_ANSWER_FRAME_MAX_SAMPLES;
}

// Ответа не будет: звучащий ответ обрывается, устройство говорит, что ответить не получилось
static void fail_answer(core_t *core, core_out_t *out)
{
    if (core->question == CORE_QUESTION_ANSWERING) {
        emit(out, CORE_ACT_ANSWER_END);
    }
    play(out, CORE_SOUND_ANSWER_FAILED);
    core->question = CORE_QUESTION_NONE;
}

// 15 секунд без начала ответа или без следующего кадра: ответа не будет
static void check_answer_deadline(core_t *core, core_out_t *out)
{
    const bool waiting = core->question == CORE_QUESTION_THINKING || core->question == CORE_QUESTION_ANSWERING;
    if (waiting && core->now_ms >= core->answer_deadline_ms) {
        fail_answer(core, out);
    }
}

core_result_t core_handle(core_t *core, const core_event_t *ev, core_out_t *out)
{
    out_reset(out);
    switch (ev->type) {
    case CORE_EV_REC_PRESS:
        // Пока держат «Вопросы», запись не начинается и не останавливается посреди вопроса
        if (core->question == CORE_QUESTION_LISTENING) {
            break;
        }
        if (core->recording) {
            stop_recording(core, CORE_STOP_BUTTON, out);
        } else {
            start_recording(core, out);
        }
        break;
    case CORE_EV_ASK_PRESS:
        // Новый вопрос, пока прежний ждёт ответа или ответ звучит, не задаётся
        if (core->question == CORE_QUESTION_NONE) {
            start_question(core, out);
        }
        break;
    case CORE_EV_ASK_RELEASE:
        if (core->question == CORE_QUESTION_LISTENING) {
            end_question(core, out);
        }
        break;
    case CORE_EV_LINK_UP:
        if (core->link) {
            break;
        }
        core->link = true;
        // Буфер досылает всё, что сервер ещё не подтвердил; до первой записи досылать нечего
        if (core->recorded) {
            emit(out, CORE_ACT_BUFFER_RESEND);
        }
        break;
    case CORE_EV_LINK_DOWN:
        if (!core->link) {
            break;
        }
        core->link = false;
        if (core->recording) {
            begin_outage(core, out);
        }
        break;
    case CORE_EV_BUFFER_FULL:
        // Недосланный звук больше не помещается: запись останавливается, как после 5 минут без связи
        if (core->recording) {
            stop_recording(core, CORE_STOP_LINK_LOST, out);
        }
        break;
    case CORE_EV_SERVER_ACK:
        // Записи другого включения в буфере нет: он стирается при выключении
        if (!core->recorded || ev->ack.rec_id.boot != core->boot) {
            return CORE_REJECTED;
        }
        // Буфер удаляет по паре «запись, кадр»: позднее подтверждение прежней записи не трогает текущую
        emit(out, CORE_ACT_BUFFER_ACK)->ack = ev->ack;
        break;
    case CORE_EV_ANSWER_START:
        if (core->question != CORE_QUESTION_THINKING) {
            return CORE_REJECTED;
        }
        core->question = CORE_QUESTION_ANSWERING;
        core->answer_deadline_ms = core->now_ms + ANSWER_WAIT_MS;
        emit(out, CORE_ACT_ANSWER_START);
        break;
    case CORE_EV_ANSWER_FRAME:
        if (core->question != CORE_QUESTION_ANSWERING) {
            return CORE_REJECTED;
        }
        // Битый кадр посреди ответа обрывает весь ответ: остаток от сломанного сервера не играет
        if (!answer_frame_ok(&ev->answer)) {
            fail_answer(core, out);
            break;
        }
        core->answer_deadline_ms = core->now_ms + ANSWER_WAIT_MS;
        emit(out, CORE_ACT_ANSWER_FRAME)->answer = ev->answer;
        break;
    case CORE_EV_ANSWER_END:
        if (core->question != CORE_QUESTION_ANSWERING) {
            return CORE_REJECTED;
        }
        emit(out, CORE_ACT_ANSWER_END);
        core->question = CORE_QUESTION_NONE;
        break;
    case CORE_EV_SERVER_ERROR:
        // Кодов ошибок в обмене пока нет: ошибка принимается и ничего не меняет
        break;
    case CORE_EV_PROTOCOL_READY:
        if (core->protocol == CORE_PROTOCOL_NONE || !id_equal(ev->rec_id, core->protocol_rec)) {
            return CORE_REJECTED;
        }
        core->protocol = CORE_PROTOCOL_READY;
        break;
    case CORE_EV_TICK:
        core->now_ms += ev->elapsed_ms;
        check_outage_limit(core, out);
        check_answer_deadline(core, out);
        break;
    case CORE_EV_SOUND_DONE:
        // Реплики не накладываются: очередь держит проигрыватель. Ядру конец реплики пока ничего не меняет.
        if ((unsigned)ev->sound >= CORE_SOUND_COUNT) {
            return CORE_REJECTED;
        }
        break;
    default:
        return CORE_REJECTED;
    }
    show(core, out);
    return CORE_ACCEPTED;
}

#include "link_session.h"

#include <string.h>

void link_session_init(link_session_t *s, const link_io_t *io, const char *device_id)
{
    memset(s, 0, sizeof(*s));
    s->io = *io;
    // Недопустимый идентификатор не копируется: пустой не пройдёт кодирование приветствия
    if (contract_device_id_ok(device_id)) {
        strncpy(s->device_id, device_id, CONTRACT_DEVICE_ID_MAX);
    }
    s->state = LINK_OFFLINE;
}

static void reset_input(link_session_t *s)
{
    s->in_len = 0;
    s->in_total = 0;
    s->in_dropping = false;
    s->in_answer_frame = false;
}

static void reset_answer(link_session_t *s)
{
    s->answering = false;
    s->answer_broken = false;
    s->answer_samples = 0;
}

void link_session_connected(link_session_t *s)
{
    s->state = LINK_WAIT_CHALLENGE;
    s->wait_ms = 0;
    reset_input(s);
    reset_answer(s);
}

void link_session_disconnected(link_session_t *s)
{
    const bool was_ready = s->state == LINK_READY;
    s->state = LINK_OFFLINE;
    reset_input(s);
    reset_answer(s);
    if (was_ready) {
        const core_event_t ev = {.type = CORE_EV_LINK_DOWN};
        s->io.event(s->io.ctx, &ev);
    }
}

// Сервер нарушил рукопожатие или не уложился во время: соединение рвётся, сеть переподключится сама
static void abort_handshake(link_session_t *s)
{
    s->state = LINK_OFFLINE;
    s->io.close(s->io.ctx);
}

static void on_challenge(link_session_t *s)
{
    uint8_t proof[CONTRACT_PROOF_LEN];
    if (s->device_id[0] == '\0' || !s->io.prove(s->io.ctx, s->msg.nonce, s->device_id, proof)) {
        abort_handshake(s);
        return;
    }
    const size_t len = contract_encode_hello(s->device_id, proof, s->out, sizeof(s->out));
    memset(proof, 0, sizeof(proof));
    if (len == 0 || !s->io.send(s->io.ctx, s->out, len)) {
        abort_handshake(s);
        return;
    }
    s->state = LINK_WAIT_WELCOME;
    s->wait_ms = 0;
}

static void emit(link_session_t *s, core_event_t ev)
{
    s->io.event(s->io.ctx, &ev);
}

// Кадр ответа, который ядро сочтёт битым: ядро обрывает ответ с репликой
static void emit_broken_answer_frame(link_session_t *s)
{
    if (!s->answering || s->answer_broken) {
        return;
    }
    s->answer_broken = true;
    emit(s, (core_event_t){.type = CORE_EV_ANSWER_FRAME, .answer = {.samples = NULL, .count = 0}});
}

static void on_ready_message(link_session_t *s)
{
    const contract_server_msg_t *m = &s->msg;
    switch (m->type) {
    case CONTRACT_ACK:
        emit(s, (core_event_t){.type = CORE_EV_SERVER_ACK, .ack = {.rec_id = m->ack.rec_id, .frame = m->ack.frame}});
        break;
    case CONTRACT_ANSWER_START:
        reset_answer(s);
        s->answering = true;
        emit(s, (core_event_t){.type = CORE_EV_ANSWER_START});
        break;
    case CONTRACT_ANSWER_FRAME:
        if (!s->answering || s->answer_broken) {
            break;
        }
        if (m->sample_count > LINK_ANSWER_MAX_SAMPLES - s->answer_samples) {
            emit_broken_answer_frame(s);
            break;
        }
        s->answer_samples += (uint32_t)m->sample_count;
        emit(s, (core_event_t){.type = CORE_EV_ANSWER_FRAME,
                               .answer = {.samples = m->samples, .count = m->sample_count}});
        break;
    case CONTRACT_ANSWER_END: {
        const bool deliver = s->answering && !s->answer_broken;
        reset_answer(s);
        if (deliver) {
            emit(s, (core_event_t){.type = CORE_EV_ANSWER_END});
        }
        break;
    }
    case CONTRACT_PROTOCOL_READY:
        emit(s, (core_event_t){.type = CORE_EV_PROTOCOL_READY, .rec_id = m->rec_id});
        break;
    case CONTRACT_ERROR:
        emit(s, (core_event_t){.type = CORE_EV_SERVER_ERROR, .error_code = m->error_code});
        break;
    default:
        // Вызов и принятие после рукопожатия ничего не значат
        break;
    }
}

// Целое входящее сообщение собрано (или отброшено при сборке)
static void on_message(link_session_t *s, bool ok)
{
    ok = ok && contract_decode_server(s->in, s->in_len, &s->msg);
    switch (s->state) {
    case LINK_OFFLINE:
        break;
    case LINK_WAIT_CHALLENGE:
        if (!ok || s->msg.type != CONTRACT_CHALLENGE) {
            abort_handshake(s);
        } else {
            on_challenge(s);
        }
        break;
    case LINK_WAIT_WELCOME:
        if (!ok || s->msg.type != CONTRACT_WELCOME) {
            abort_handshake(s);
        } else {
            s->state = LINK_READY;
            emit(s, (core_event_t){.type = CORE_EV_LINK_UP});
        }
        break;
    case LINK_READY:
        if (ok) {
            on_ready_message(s);
        } else if (s->in_answer_frame) {
            // Битый кадр посреди ответа обрывает ответ; прочее битое просто отбрасывается
            emit_broken_answer_frame(s);
        }
        break;
    }
}

void link_session_receive(link_session_t *s, bool binary, const uint8_t *data, size_t len, size_t offset,
                          size_t total)
{
    if (s->state == LINK_OFFLINE) {
        return;
    }
    const bool piece_ok = data != NULL && len <= total && offset <= total - len;
    if (offset == 0) {
        reset_input(s);
        s->in_total = total;
        s->in_dropping = !binary || total > sizeof(s->in);
        s->in_answer_frame = piece_ok && binary && len >= 2 && data[0] == CONTRACT_VERSION &&
                             data[1] == CONTRACT_ANSWER_FRAME;
    } else if (offset != s->in_len || total != s->in_total) {
        // Кусок не там, где кончился прежний, или длина сообщения сменилась: сообщение не собрать
        s->in_dropping = true;
    }
    // Каждый кусок сверяется с буфером сборки сам: длина из первого куска ничего не гарантирует
    if (!piece_ok || offset + len > sizeof(s->in)) {
        s->in_dropping = true;
    }
    if (!s->in_dropping) {
        memcpy(s->in + offset, data, len);
        s->in_len = offset + len;
    }
    if (!piece_ok || offset + len >= total) {
        on_message(s, !s->in_dropping && s->in_len == total);
        reset_input(s);
    }
}

void link_session_tick(link_session_t *s, uint32_t elapsed_ms)
{
    if (s->state != LINK_WAIT_CHALLENGE && s->state != LINK_WAIT_WELCOME) {
        return;
    }
    s->wait_ms = elapsed_ms > LINK_HANDSHAKE_TIMEOUT_MS - s->wait_ms ? LINK_HANDSHAKE_TIMEOUT_MS : s->wait_ms + elapsed_ms;
    if (s->wait_ms >= LINK_HANDSHAKE_TIMEOUT_MS) {
        abort_handshake(s);
    }
}

bool link_session_ready(const link_session_t *s)
{
    return s->state == LINK_READY;
}

bool link_session_send_msg(link_session_t *s, const core_msg_t *msg, uint32_t frame)
{
    if (s->state != LINK_READY) {
        return false;
    }
    const size_t len = contract_encode_msg(msg, frame, s->out, sizeof(s->out));
    return len > 0 && s->io.send(s->io.ctx, s->out, len);
}

bool link_session_send_audio(link_session_t *s, core_id_t id, uint32_t frame, const int16_t *samples, size_t count)
{
    if (s->state != LINK_READY) {
        return false;
    }
    const size_t len = contract_encode_audio(id, frame, samples, count, s->out, sizeof(s->out));
    return len > 0 && s->io.send(s->io.ctx, s->out, len);
}

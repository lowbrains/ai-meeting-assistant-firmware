// Ядро устройства: вся логика устройства без железа и без сети.
// На вход события (кнопки, связь, сообщения сервера, время), на выход действия (реплики, глаза,
// задний экран, сообщения серверу, захват звука, ответ в динамик, буфер обрыва).
// Ядро не знает ни про плату, ни про ESP-IDF, поэтому целиком проверяется тестами на компьютере.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Кадр ответа сервера не длиннее 100 мс звука 16 кГц: длиннее ядро отбрасывает
#define CORE_ANSWER_FRAME_MAX_SAMPLES 1600
// Больше действий на одно событие ядро не выдаёт
#define CORE_OUT_MAX 16

// Идентификатор записи или отдельного потока вопроса: случайное число этого включения и порядковый номер
typedef struct {
    uint64_t boot;
    uint32_t seq;
} core_id_t;

// Подтверждение сервера: звук записи rec_id принят до кадра frame включительно
typedef struct {
    core_id_t rec_id;
    uint32_t frame;
} core_ack_t;

// Звук ответа сервера: 16 кГц, 16 бит, один канал
typedef struct {
    const int16_t *samples;
    size_t count;
} core_samples_t;

// Реплики и сигнал: заранее озвученный звук из памяти устройства
typedef enum {
    CORE_SOUND_GREETING,          // «Здравствуйте, ассистент готов к работе.»
    CORE_SOUND_REC_START,         // «Записываю. Говорите свободно.»
    CORE_SOUND_REC_STOP_PROTOCOL, // «Запись завершена. Формирую протокол.»
    CORE_SOUND_REC_STOP_SHORT,    // «Запись завершена. Она короче двух минут, протокол не нужен.»
    CORE_SOUND_LINK_LOST,         // «Потеряна связь с сервером. Запись продолжаю.»
    CORE_SOUND_LINK_STOP,         // «Связь с сервером не восстановилась. Запись остановлена.»
    CORE_SOUND_ANSWER_FAILED,     // «Не получилось ответить. Попробуйте ещё раз.»
    CORE_SOUND_ASK_TONE,          // короткий тихий сигнал при нажатии «Вопросы»
    CORE_SOUND_COUNT,             // число реплик и сигналов, не звук
} core_sound_t;

typedef enum {
    CORE_EV_REC_PRESS,      // нажата кнопка «Запись»
    CORE_EV_ASK_PRESS,      // нажата кнопка «Вопросы»
    CORE_EV_ASK_RELEASE,    // отпущена кнопка «Вопросы»
    CORE_EV_LINK_UP,        // связь с сервером установлена
    CORE_EV_LINK_DOWN,      // связь с сервером потеряна
    CORE_EV_BUFFER_FULL,    // буфер обрыва полон: больше недосланного звука не поместится
    CORE_EV_SERVER_ACK,     // сервер принял звук записи ack.rec_id до кадра ack.frame включительно
    CORE_EV_ANSWER_START,   // сервер начал ответ на вопрос
    CORE_EV_ANSWER_FRAME,   // кадр звука ответа
    CORE_EV_ANSWER_END,     // сервер закончил ответ
    CORE_EV_PROTOCOL_READY, // протокол записи rec_id готов
    CORE_EV_SERVER_ERROR,   // сервер сообщил об ошибке кодом без подробностей
    CORE_EV_TICK,           // прошло elapsed_ms миллисекунд
    CORE_EV_SOUND_DONE,     // реплика или сигнал sound доиграли
} core_event_type_t;

typedef struct {
    core_event_type_t type;
    union {
        core_ack_t ack;        // CORE_EV_SERVER_ACK
        core_samples_t answer; // CORE_EV_ANSWER_FRAME
        core_id_t rec_id;      // CORE_EV_PROTOCOL_READY
        uint32_t error_code;   // CORE_EV_SERVER_ERROR
        uint32_t elapsed_ms;   // CORE_EV_TICK
        core_sound_t sound;    // CORE_EV_SOUND_DONE
    };
} core_event_t;

typedef enum {
    CORE_LOOK_IDLE,   // моргают и оглядываются
    CORE_LOOK_LISTEN, // распахнуты: слушают вопрос
    CORE_LOOK_THINK,  // смотрят вверх и вбок: ждут ответа
    CORE_LOOK_SPEAK,  // дуги звука: устройство говорит ответ
} core_look_t;

typedef struct {
    bool red;         // красные во время записи, синие без неё
    core_look_t look;
    bool dim;         // вполсилы, пока нет связи
} core_eyes_t;

typedef enum {
    CORE_REC_LINE_NONE,               // «Записи нет»
    CORE_REC_LINE_RECORDING,          // мигающая точка и таймер ЧЧ:ММ:СС
    CORE_REC_LINE_PROTOCOL_PREPARING, // «Протокол готовится»
    CORE_REC_LINE_PROTOCOL_READY,     // «Протокол готов»
} core_rec_line_t;

typedef enum {
    CORE_ASK_LINE_NONE,
    CORE_ASK_LINE_LISTENING, // «Слушаю…»
    CORE_ASK_LINE_THINKING,  // «Думаю…»
} core_ask_line_t;

// Содержимое заднего экрана: что показать, без текста и пикселей
typedef struct {
    core_rec_line_t rec;
    uint32_t rec_seconds;    // секунды от начала записи для таймера
    bool link;               // «Сервер ✓» или «Нет связи»
    uint32_t offline_left_s; // секунды до остановки записи без связи; 0, когда отсчёта нет
    core_ask_line_t ask;
} core_screen_t;

typedef enum {
    CORE_MSG_REC_STARTED,      // запись начата: id, offline
    CORE_MSG_REC_STOPPED,      // запись остановлена: id, reason
    CORE_MSG_QUESTION_STARTED, // вопрос начат: id и in_recording
    CORE_MSG_QUESTION_ENDED,   // вопрос закончен: id и in_recording
} core_msg_type_t;

typedef enum {
    CORE_STOP_BUTTON,    // кнопкой «Запись»
    CORE_STOP_LINK_LOST, // 5 минут без связи
} core_stop_reason_t;

// Сообщение серверу. Номер кадра в отметки ставит модуль звука при отправке: только он знает точный номер.
typedef struct {
    core_msg_type_t type;
    core_id_t id;              // запись; для вопроса без записи это отдельный поток вопроса
    bool offline;              // CORE_MSG_REC_STARTED: запись начата без связи
    core_stop_reason_t reason; // CORE_MSG_REC_STOPPED
    bool in_recording;         // вопрос: отметка внутри записи или отдельный поток вопроса
} core_msg_t;

typedef enum {
    CORE_STREAM_RECORDING, // звук записи
    CORE_STREAM_QUESTION,  // звук вопроса без записи: только пока держат «Вопросы»
} core_stream_kind_t;

typedef struct {
    core_stream_kind_t kind;
    core_id_t id;
} core_stream_t;

typedef enum {
    CORE_ACT_PLAY,          // сыграть реплику или сигнал
    CORE_ACT_SOUND_CUT,     // оборвать звучащую реплику и забыть ждущие очереди
    CORE_ACT_EYES_WAKE,     // глаза просыпаются: только при включении
    CORE_ACT_EYES,          // состояние глаз
    CORE_ACT_SCREEN,        // содержимое заднего экрана
    CORE_ACT_SEND,          // сообщение серверу
    CORE_ACT_CAPTURE_START, // начать захват звука микрофонов в поток
    CORE_ACT_CAPTURE_STOP,  // остановить захват
    CORE_ACT_ANSWER_START,  // ответ сервера пойдёт в динамик
    CORE_ACT_ANSWER_FRAME,  // кадр ответа в динамик
    CORE_ACT_ANSWER_END,    // ответ закончен или оборван
    CORE_ACT_BUFFER_HOLD,   // связи нет: звук записи копится в буфере обрыва
    CORE_ACT_BUFFER_RESEND, // связь вернулась: дослать накопленное
    CORE_ACT_BUFFER_ACK,    // удалить из буфера звук записи ack.rec_id до кадра ack.frame включительно
    CORE_ACT_BUFFER_ERASE,  // стереть буфер
} core_action_type_t;

typedef struct {
    core_action_type_t type;
    union {
        core_sound_t sound;    // CORE_ACT_PLAY
        core_eyes_t eyes;      // CORE_ACT_EYES
        core_screen_t screen;  // CORE_ACT_SCREEN
        core_msg_t msg;        // CORE_ACT_SEND
        core_stream_t stream;  // CORE_ACT_CAPTURE_START
        core_samples_t answer; // CORE_ACT_ANSWER_FRAME
        core_ack_t ack;        // CORE_ACT_BUFFER_ACK
    };
} core_action_t;

// Действия на одно событие в том порядке, в каком их исполнять
typedef struct {
    core_action_t actions[CORE_OUT_MAX];
    size_t count;
    bool overflow; // действий оказалось больше CORE_OUT_MAX: ошибка ядра, лишние отброшены
} core_out_t;

typedef enum {
    CORE_ACCEPTED, // событие обработано, в том числе без действий
    CORE_REJECTED, // событие отброшено: непонятное, битое или не к месту; состояние не изменилось
} core_result_t;

typedef enum {
    CORE_QUESTION_NONE,
    CORE_QUESTION_LISTENING, // кнопку «Вопросы» держат
    CORE_QUESTION_THINKING,  // кнопку отпустили, ждём ответа
    CORE_QUESTION_ANSWERING, // ответ звучит
} core_question_t;

typedef enum {
    CORE_PROTOCOL_NONE,
    CORE_PROTOCOL_PREPARING,
    CORE_PROTOCOL_READY,
} core_protocol_t;

// Состояние ядра. Поля внутренние: снаружи с ядром работают только core_init и core_handle.
typedef struct {
    uint64_t now_ms;  // время ядра: сумма тактов с включения
    uint64_t boot;    // случайное число этого включения для идентификаторов
    uint32_t last_seq;
    bool link;
    bool recorded;    // с включения была запись: в буфере может быть что досылать

    bool recording;
    core_id_t rec_id;
    uint64_t rec_started_ms;
    uint64_t offline_since_ms; // начало обрыва во время записи

    core_protocol_t protocol; // протокол последней записи от 2 минут
    core_id_t protocol_rec;

    core_question_t question;
    bool question_in_rec;
    core_id_t question_id;
    uint64_t answer_deadline_ms; // 15 секунд без ответа

    bool shown;               // глаза и экран уже показаны хотя бы раз
    core_eyes_t eyes_shown;
    core_screen_t screen_shown;
} core_t;

// Включение питания. boot: случайное число, своё на каждое включение.
void core_init(core_t *core, uint64_t boot, core_out_t *out);

// Одно событие. Действия кладутся в out заново на каждый вызов.
core_result_t core_handle(core_t *core, const core_event_t *ev, core_out_t *out);

#ifdef __cplusplus
}
#endif

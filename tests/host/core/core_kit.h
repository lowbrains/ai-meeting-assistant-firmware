// Обвязка тестов ядра: включает ядро, подаёт события и копит выданные действия.
// Тесты смотрят только на вход и выход ядра, а не на его внутренние поля.
#pragma once

#include "device_core.h"

// Случайное число включения в тестах
#define KIT_BOOT 0xB0070001ULL

// Включение питания: ядро заново, журнал действий заново
void kit_power_on(void);

// Подать событие. Действия добавляются в журнал, глаза и экран запоминаются.
core_result_t kit_feed(core_event_t ev);
// Сколько действий выдало последнее поданное событие
size_t kit_last_feed_count(void);

core_result_t kit_rec(void);
core_result_t kit_ask_press(void);
core_result_t kit_ask_release(void);
core_result_t kit_link_up(void);
core_result_t kit_link_down(void);
core_result_t kit_buffer_full(void);
core_result_t kit_ack(core_id_t rec_id, uint32_t frame);
core_result_t kit_answer_start(void);
core_result_t kit_answer_frame(size_t count); // кадр ответа из count отсчётов тишины
core_result_t kit_answer_end(void);
core_result_t kit_protocol_ready(core_id_t rec_id);
core_result_t kit_error(uint32_t code);
// Время идёт тактами по 100 мс, как на плате
void kit_wait_ms(uint32_t ms);

// Забыть журнал действий; глаза и экран помнятся
void kit_clear(void);

// Журнал с последнего kit_clear или включения
size_t kit_total(void);
const core_action_t *kit_action(size_t i);
size_t kit_count(core_action_type_t type);
size_t kit_times_played(core_sound_t sound);
// Реплики и сигналы по порядку: сколько их и какая n-я (с нуля)
size_t kit_sounds_played(void);
core_sound_t kit_sound_at(size_t n);
// Последнее действие этого типа или NULL
const core_action_t *kit_last(core_action_type_t type);
// Последнее сообщение серверу этого типа; нет его, значит тест падает
core_msg_t kit_last_sent(core_msg_type_t type);
// Реплики и сигналы ровно такие и в таком порядке
void kit_assert_sounds(const core_sound_t *expected, size_t n);
// Сообщения серверу ровно такие и в таком порядке
void kit_assert_sent(const core_msg_type_t *expected, size_t n);
// Поток последнего начатого захвата звука; захвата не было, значит тест падает
core_stream_t kit_capture(void);

// Действия совпадают по типу и данным. Сравнение по полям: байты выравнивания между полями случайны.
bool kit_actions_equal(const core_action_t *a, const core_action_t *b);

// Что сейчас на глазах и на заднем экране
core_eyes_t kit_eyes(void);
core_screen_t kit_screen(void);

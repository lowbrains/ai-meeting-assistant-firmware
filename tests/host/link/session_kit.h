// Обвязка тестов сеанса связи: поддельные сеть, подпись и ядро, которые запоминают, что с ними делали
#pragma once

#include "link_session.h"

#define KIT_DEVICE_ID "room-1"
#define KIT_SENT_MAX 32
#define KIT_EVENTS_MAX 1024 // ответ в 60 секунд это 600 кадров

extern link_session_t session;

// Новый сеанс, журналы заново. Подпись ключом удаётся, пока не сказано обратное.
void kit_start(void);
void kit_prove_fails(void);

// Сервер прислал сообщение целиком одним куском
void kit_server(const uint8_t *data, size_t len);
// Сообщение примера из tests/contract/vectors.txt, например «server welcome»
void kit_server_vector(const char *vector);
// Кадр ответа из count отсчётов со значением value
void kit_server_answer_frame(size_t count, int16_t value);
// Соединились и прошли рукопожатие до «связь установлена»
void kit_connect_and_accept(void);

// Что сеанс отправил серверу
size_t kit_sent_count(void);
const uint8_t *kit_sent(size_t i, size_t *len);
// Сколько раз сеанс рвал соединение
size_t kit_closed(void);
// Вызов, который сеанс отдал на подпись
const uint8_t *kit_proved_nonce(void);

// События ядру по порядку; у кадров ответа число отсчётов и первый отсчёт
size_t kit_event_count(void);
core_event_t kit_event(size_t i);
int16_t kit_event_first_sample(size_t i);
size_t kit_events_of(core_event_type_t type);

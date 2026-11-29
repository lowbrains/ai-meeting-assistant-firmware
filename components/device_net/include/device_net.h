// Сеть устройства: Wi-Fi, соединение с сервером и события связи для ядра.
// Устройство только подключается к своему серверу: слушающих портов нет. Переподключение без конца.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "device_core.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Событие для ядра из задачи сети. Отсчёты кадра ответа живут только до возврата: нужны дольше, копировать.
typedef void (*device_net_event_cb_t)(const core_event_t *ev);

// Wi-Fi и соединение с сервером по настройкам устройства; события связи и сообщения сервера идут в on_event
esp_err_t device_net_start(device_net_event_cb_t on_event);

// Сообщение ядра или кадр звука серверу. false: связи с сервером нет, ничего не ушло.
bool device_net_send_msg(const core_msg_t *msg, uint32_t frame);
bool device_net_send_audio(core_id_t id, uint32_t frame, const int16_t *samples, size_t count);

#ifdef __cplusplus
}
#endif

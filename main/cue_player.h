// Проигрыватель реплик: реплики из раздела cues в динамики по очереди, без сервера.
#pragma once

#include "device_core.h"
#include "esp_err.h"

// Конец реплики уходит сюда событием ядра CORE_EV_SOUND_DONE. Зовётся из задачи проигрывателя.
typedef void (*cue_player_done_cb_t)(const core_event_t *ev);

// Открывает раздел cues и запускает задачу проигрывателя. Образ битый или раздел не прошит: ошибка,
// и устройство работает молча.
esp_err_t cue_player_start(cue_player_done_cb_t on_done);

// Поставить реплику в очередь и сразу вернуться. Следующая реплика ждёт конца текущей.
void cue_player_play(core_sound_t sound);

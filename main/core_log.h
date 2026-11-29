// Журнал ядра: события и решения ядра, строка на каждое. Пока устройство не говорит, не рисует
// и не передаёт звук, по этому журналу с порта логика проверяется на плате.
#pragma once

#include "device_core.h"

// Событие, кроме тактов времени: в журнале видно и нажатие, на которое ядро ничего не сделало
void core_log_event(const core_event_t *ev, core_result_t result);

void core_log_actions(const core_out_t *out);

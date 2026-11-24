// Плата устройства: кодек и кнопки. Единственная часть прошивки, которая знает про железо платы:
// для платы корпуса меняется только она.
#pragma once

#include "device_core.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Кнопки подают сюда события ядра. Обработчик зовётся из задачи периферии ESP-ADF.
typedef void (*device_board_event_cb_t)(const core_event_t *ev);

// Запускает кодек на запись и воспроизведение и кнопки
esp_err_t device_board_start(device_board_event_cb_t on_event);

#ifdef __cplusplus
}
#endif

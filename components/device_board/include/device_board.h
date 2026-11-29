// Плата устройства: кодек, динамики и кнопки. Единственная часть прошивки, которая знает про железо платы:
// для платы корпуса меняется только она.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "device_core.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Кнопки подают сюда события ядра. Обработчик зовётся из задачи кнопок платы.
typedef void (*device_board_event_cb_t)(const core_event_t *ev);

// Запускает кодек на запись и воспроизведение с громкостью динамиков volume (0…100), вывод звука и кнопки
esp_err_t device_board_start(device_board_event_cb_t on_event, uint8_t volume);

// Звук в динамики: 16 кГц, 16 бит, один канал, одинаково на оба динамика. Ждёт, пока отсчёты не уйдут
// в DMA; между вызовами динамики молчат. Зовёт одна задача: проигрыватель.
esp_err_t device_board_play(const int16_t *samples, size_t count);

#ifdef __cplusplus
}
#endif

// Кнопки LyraT V4.3 как события ядра: Rec это «Запись», Mode это «Вопросы» нажатием и отпусканием.
// Чистое сопоставление без ESP-IDF: проверяется тестами на компьютере (tests/host/board).
#pragma once

#include <stdbool.h>

#include "device_core.h"

#ifdef __cplusplus
extern "C" {
#endif

// Выводы кнопок на плате
#define BOARD_PIN_REC 36
#define BOARD_PIN_MODE 39

// Изменения кнопки с теми же кодами, что у periph_button из ESP-ADF (PERIPH_BUTTON_PRESSED и далее).
// Совпадение кодов и выводов с ESP-ADF проверяет сборка прошивки (device_board_lyrat.c).
#define BOARD_BUTTON_PRESSED 1
#define BOARD_BUTTON_RELEASE 2
#define BOARD_BUTTON_LONG_PRESSED 3
#define BOARD_BUTTON_LONG_RELEASE 4

// Событие ядра на изменение кнопки на выводе gpio. Нет такого события, значит false.
bool device_board_button_event(int gpio, int change, core_event_t *out);

#ifdef __cplusplus
}
#endif

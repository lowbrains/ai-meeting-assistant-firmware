// Кнопки LyraT V4.3 как события ядра. Описание: include/device_board_buttons.h.
#include "device_board_buttons.h"

bool device_board_button_event(int gpio, int change, core_event_t *out)
{
    core_event_type_t type;
    if (gpio == BOARD_PIN_REC && change == BOARD_BUTTON_PRESSED) {
        type = CORE_EV_REC_PRESS;
    } else if (gpio == BOARD_PIN_MODE && change == BOARD_BUTTON_PRESSED) {
        type = CORE_EV_ASK_PRESS;
    } else if (gpio == BOARD_PIN_MODE && (change == BOARD_BUTTON_RELEASE || change == BOARD_BUTTON_LONG_RELEASE)) {
        // Отпускание после долгого нажатия ESP-ADF присылает своим кодом: для вопроса это тоже конец
        type = CORE_EV_ASK_RELEASE;
    } else {
        return false;
    }
    *out = (core_event_t){.type = type};
    return true;
}

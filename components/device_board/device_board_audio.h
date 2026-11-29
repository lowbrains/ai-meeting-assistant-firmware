// Вывод звука платы: внутренний заголовок компонента
#pragma once

#include "esp_err.h"

// Шина I2S к кодеку: 16 кГц, 16 бит, два слота, такт MCLK для ES8388
esp_err_t device_board_audio_start(void);

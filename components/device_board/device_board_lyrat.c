// Плата LyraT V4.3: кодек ES8388 через поддержку платы ESP-ADF и кнопки Rec и Mode. Вывод звука: device_board_audio.c.
// Сенсорные кнопки не включаются: сенсор Vol− сидит на GPIO13, линии данных глаз.
#include <stdint.h>

#include "board.h"
#include "device_board.h"
#include "device_board_audio.h"
#include "device_board_buttons.h"
#include "esp_log.h"
#include "esp_peripherals.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "periph_button.h"

#define BUTTON_TASK_STACK 3072
#define BUTTON_TASK_PRIO 5

// Выводы и коды кнопок, по которым тестируется сопоставление на компьютере, должны совпадать с ESP-ADF
_Static_assert(BOARD_PIN_REC == BUTTON_REC_ID, "Rec pin differs from the ESP-ADF board definition");
_Static_assert(BOARD_PIN_MODE == BUTTON_MODE_ID, "Mode pin differs from the ESP-ADF board definition");
_Static_assert(BOARD_BUTTON_PRESSED == PERIPH_BUTTON_PRESSED, "button codes differ from ESP-ADF");
_Static_assert(BOARD_BUTTON_RELEASE == PERIPH_BUTTON_RELEASE, "button codes differ from ESP-ADF");
_Static_assert(BOARD_BUTTON_LONG_PRESSED == PERIPH_BUTTON_LONG_PRESSED, "button codes differ from ESP-ADF");
_Static_assert(BOARD_BUTTON_LONG_RELEASE == PERIPH_BUTTON_LONG_RELEASE, "button codes differ from ESP-ADF");

static const char *TAG = "board";

static device_board_event_cb_t event_cb;

// ESP-ADF кладёт события кнопок в очередь набора периферии; задача кнопок читает её и подаёт события ядру.
// Обработчик набора тут не годится: события всё равно идут и в эту очередь, а непрочитанная она переполняется.
static void button_task(void *arg)
{
    QueueHandle_t queue = arg;
    audio_event_iface_msg_t msg;
    for (;;) {
        if (xQueueReceive(queue, &msg, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        core_event_t ev;
        // Кнопка присылает номер своего вывода вместо указателя на данные
        if (msg.source_type == PERIPH_ID_BUTTON &&
            device_board_button_event((int)(intptr_t)msg.data, msg.cmd, &ev)) {
            event_cb(&ev);
        }
    }
}

static esp_err_t start_codec(uint8_t volume)
{
    // Кодек ES8388 на I2C (GPIO18, GPIO23), усилители включает вывод PA (GPIO21)
    audio_board_handle_t board = audio_board_init();
    if (board == NULL || board->audio_hal == NULL) {
        ESP_LOGE(TAG, "codec init failed");
        return ESP_FAIL;
    }
    esp_err_t err = audio_hal_ctrl_codec(board->audio_hal, AUDIO_HAL_CODEC_MODE_BOTH, AUDIO_HAL_CTRL_START);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "codec start failed: %s", esp_err_to_name(err));
        return err;
    }
    err = audio_hal_set_volume(board->audio_hal, volume > 100 ? 100 : volume);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "codec volume failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "codec ES8388 started (record + playback), speaker volume %u", (unsigned)volume);
    return ESP_OK;
}

static esp_err_t start_buttons(void)
{
    esp_periph_config_t set_cfg = DEFAULT_ESP_PERIPH_SET_CONFIG();
    esp_periph_set_handle_t set = esp_periph_set_init(&set_cfg);
    if (set == NULL) {
        ESP_LOGE(TAG, "peripheral set init failed");
        return ESP_FAIL;
    }
    periph_button_cfg_t button_cfg = {.gpio_mask = BIT64(BOARD_PIN_REC) | BIT64(BOARD_PIN_MODE)};
    esp_periph_handle_t buttons = periph_button_init(&button_cfg);
    if (buttons == NULL) {
        ESP_LOGE(TAG, "buttons init failed");
        return ESP_FAIL;
    }
    // Задача кнопок запускается раньше кнопок: первое нажатие не потеряется
    QueueHandle_t queue = esp_periph_set_get_queue(set);
    if (queue == NULL ||
        xTaskCreate(button_task, "buttons", BUTTON_TASK_STACK, queue, BUTTON_TASK_PRIO, NULL) != pdPASS) {
        ESP_LOGE(TAG, "button task start failed");
        return ESP_FAIL;
    }
    esp_err_t err = esp_periph_start(set, buttons);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "buttons start failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "buttons started: Rec GPIO%d is record, Mode GPIO%d is question", BOARD_PIN_REC, BOARD_PIN_MODE);
    return ESP_OK;
}

esp_err_t device_board_start(device_board_event_cb_t on_event, uint8_t volume)
{
    event_cb = on_event;
    esp_err_t err = start_codec(volume);
    if (err == ESP_OK) {
        err = device_board_audio_start();
    }
    if (err == ESP_OK) {
        err = start_buttons();
    }
    return err;
}

// Каркас прошивки макета: печатает сведения о чипе и запускает кодек платы.
// Логика устройства (запись, кнопки, глаза, связь с сервером) появится по спецификации.
#include <inttypes.h>
#include "esp_log.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_psram.h"
#include "esp_app_desc.h"
#include "board.h"

static const char *TAG = "main";

void app_main(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    uint32_t flash_bytes = 0;
    esp_flash_get_size(NULL, &flash_bytes);

    ESP_LOGI(TAG, "%s %s, ESP-IDF %s", app->project_name, app->version, app->idf_ver);
    ESP_LOGI(TAG, "chip %s rev %d.%d, %d cores, flash %" PRIu32 " MB, PSRAM %u KB",
             CONFIG_IDF_TARGET, chip.revision / 100, chip.revision % 100, chip.cores,
             flash_bytes / (1024 * 1024), (unsigned)(esp_psram_get_size() / 1024));

    // Плата LyraT V4.3: кодек ES8388 на I2C (GPIO18, GPIO23), усилители включает вывод PA (GPIO21)
    audio_board_handle_t board = audio_board_init();
    if (board == NULL || board->audio_hal == NULL) {
        ESP_LOGE(TAG, "codec init failed");
        return;
    }
    audio_hal_ctrl_codec(board->audio_hal, AUDIO_HAL_CODEC_MODE_BOTH, AUDIO_HAL_CTRL_START);
    ESP_LOGI(TAG, "codec ES8388 started (record + playback)");
}

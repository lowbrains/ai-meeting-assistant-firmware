// Вывод звука LyraT V4.3: I2S0 к кодеку ES8388 (MCLK GPIO0, BCLK GPIO5, WS GPIO25, данные GPIO26).
// Выводы берутся из описания платы ESP-ADF (get_i2s_pins). Кодек ведомый: частоту задаёт эта шина, MCLK 256·fs.
// Захват микрофонов (вход GPIO35) подключит модуль звука на той же шине.
#include "board_pins_config.h"
#include "device_board.h"
#include "device_board_audio.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#define CHUNK_FRAMES 256 // столько отсчётов раздваивается на два слота за раз

static const char *TAG = "board_audio";

static i2s_chan_handle_t tx;
static size_t dma_frames; // столько кадров вмещает буфер DMA

esp_err_t device_board_audio_start(void)
{
    board_i2s_pin_t pins;
    esp_err_t err = get_i2s_pins(0, &pins);
    if (err != ESP_OK) {
        return err;
    }
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true; // DMA без новых отсчётов шлёт тишину, а не повторяет хвост реплики
    i2s_chan_handle_t chan = NULL;
    err = i2s_new_channel(&chan_cfg, &chan, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2s channel failed: %s", esp_err_to_name(err));
        return err;
    }
    const i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(DEVICE_BOARD_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg =
            {
                .mclk = pins.mck_io_num,
                .bclk = pins.bck_io_num,
                .ws = pins.ws_io_num,
                .dout = pins.data_out_num,
                .din = I2S_GPIO_UNUSED,
            },
    };
    err = i2s_channel_init_std_mode(chan, &std_cfg);
    if (err == ESP_OK) {
        err = i2s_channel_enable(chan);
    }
    if (err != ESP_OK) {
        // Неработающий канал не остаётся: device_board_play отвечает «не запущено», а не пишет в него
        i2s_del_channel(chan);
        ESP_LOGE(TAG, "i2s start failed: %s", esp_err_to_name(err));
        return err;
    }
    tx = chan;
    dma_frames = (size_t)chan_cfg.dma_desc_num * chan_cfg.dma_frame_num;
    ESP_LOGI(TAG, "speaker output started: %d Hz, 16 bit", DEVICE_BOARD_RATE);
    return ESP_OK;
}

// Отсчёты одного канала на оба слота; samples NULL значит тишина
static esp_err_t write_frames(const int16_t *samples, size_t count)
{
    if (tx == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    static int16_t stereo[CHUNK_FRAMES * 2];
    while (count > 0) {
        const size_t n = count < CHUNK_FRAMES ? count : CHUNK_FRAMES;
        for (size_t i = 0; i < n; i++) {
            const int16_t v = samples != NULL ? samples[i] : 0;
            stereo[2 * i] = v;
            stereo[2 * i + 1] = v;
        }
        size_t written = 0;
        const esp_err_t err = i2s_channel_write(tx, stereo, n * 2 * sizeof(int16_t), &written, portMAX_DELAY);
        if (err != ESP_OK) {
            return err;
        }
        if (samples != NULL) {
            samples += n;
        }
        count -= n;
    }
    return ESP_OK;
}

esp_err_t device_board_play(const int16_t *samples, size_t count)
{
    return samples != NULL ? write_frames(samples, count) : ESP_ERR_INVALID_ARG;
}

void device_board_play_finish(void)
{
    // Тишина длиной во весь буфер DMA ложится, только когда прежние отсчёты ушли в кодек
    (void)write_frames(NULL, dma_frames);
}

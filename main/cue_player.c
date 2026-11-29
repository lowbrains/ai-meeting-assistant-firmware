// Проигрыватель реплик. Раздел cues отображается в память целиком, хранилище реплик читает его на месте,
// без копии в оперативной памяти. Одна задача играет реплики из очереди по одной: реплики не накладываются.
#include "cue_player.h"

#include "device_board.h"
#include "device_cues.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define CUES_SUBTYPE 0x40 // как у раздела cues в partitions.csv
#define QUEUE_LEN 8       // больше реплик подряд ядро не выдаёт
#define CHUNK 512         // отсчётов за раз: 32 мс звука
#define TASK_STACK 3072
#define TASK_PRIO 6 // выше задачи ядра: DMA не остаётся без отсчётов посреди реплики

static const char *TAG = "cues";

static cue_store_t store;
static QueueHandle_t queue;
static cue_player_done_cb_t done_cb;

static void play_one(core_sound_t sound)
{
    static int16_t chunk[CHUNK];
    cue_reader_t reader;
    cue_reader_open(&store, sound, &reader);
    size_t got;
    while ((got = cue_reader_read(&reader, chunk, CHUNK)) > 0) {
        const esp_err_t err = device_board_play(chunk, got);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "speaker write failed: %s", esp_err_to_name(err));
            break;
        }
    }
}

static void player_task(void *arg)
{
    (void)arg;
    for (;;) {
        core_sound_t sound;
        if (xQueueReceive(queue, &sound, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        play_one(sound);
        const core_event_t done = {.type = CORE_EV_SOUND_DONE, .sound = sound};
        done_cb(&done);
    }
}

esp_err_t cue_player_start(cue_player_done_cb_t on_done)
{
    done_cb = on_done;
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, CUES_SUBTYPE, "cues");
    if (part == NULL) {
        ESP_LOGE(TAG, "no cues partition");
        return ESP_ERR_NOT_FOUND;
    }
    const void *image = NULL;
    esp_partition_mmap_handle_t handle;
    esp_err_t err = esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &image, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cues partition map failed: %s", esp_err_to_name(err));
        return err;
    }
    const cues_err_t parsed = cue_store_open(&store, image, part->size);
    if (parsed != CUES_OK) {
        // Раздел остаётся отображённым: пока устройство включено, он больше никому не нужен
        ESP_LOGE(TAG, "cues image refused (error %d): device stays silent", (int)parsed);
        return ESP_ERR_INVALID_CRC;
    }
    queue = xQueueCreate(QUEUE_LEN, sizeof(core_sound_t));
    if (queue == NULL || xTaskCreate(player_task, "cues", TASK_STACK, NULL, TASK_PRIO, NULL) != pdPASS) {
        ESP_LOGE(TAG, "cue player start failed");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "cues ready: %d sounds", CORE_SOUND_COUNT);
    return ESP_OK;
}

void cue_player_play(core_sound_t sound)
{
    if (queue == NULL) {
        ESP_LOGW(TAG, "no cues, %s not played", cue_name(sound));
        return;
    }
    if (xQueueSend(queue, &sound, 0) != pdTRUE) {
        ESP_LOGW(TAG, "cue queue is full, %s dropped", cue_name(sound));
    }
}

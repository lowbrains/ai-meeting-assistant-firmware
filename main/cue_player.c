// Проигрыватель реплик. Раздел cues отображается в память целиком, хранилище реплик читает его на месте,
// без копии в оперативной памяти. Одна задача играет реплики из очереди по одной: реплики не накладываются.
// Обрыв (cue_player_cut) меняет поколение: звучащая реплика старого поколения замолкает на ближайшем куске,
// ждущие в очереди пропускаются, а реплика, поставленная после обрыва, играет как обычно.
#include "cue_player.h"

#include <stdatomic.h>

#include "device_board.h"
#include "device_cues.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

_Static_assert(DEVICE_BOARD_RATE == CUES_RATE, "cues and speaker sample rates differ");

#define CUES_SUBTYPE 0x40 // как у раздела cues в partitions.csv
// Реплик в очереди не больше: при частых нажатиях лишняя отбрасывается с предупреждением в журнале
#define QUEUE_LEN 8
#define CHUNK 512 // отсчётов за раз: 32 мс звука, столько же запаздывает обрыв
#define TASK_STACK 3072
#define TASK_PRIO 6 // выше задачи ядра: DMA не остаётся без отсчётов посреди реплики

static const char *TAG = "cues";

typedef struct {
    core_sound_t sound;
    uint32_t generation; // поколение, при котором реплику поставили в очередь
} cue_item_t;

static cue_store_t store;
static QueueHandle_t queue;
static cue_player_done_cb_t done_cb;
static _Atomic uint32_t generation;

static void play_one(const cue_item_t *item)
{
    static int16_t chunk[CHUNK];
    cue_reader_t reader;
    cue_reader_open(&store, item->sound, &reader);
    size_t got;
    while (atomic_load(&generation) == item->generation && (got = cue_reader_read(&reader, chunk, CHUNK)) > 0) {
        const esp_err_t err = device_board_play(chunk, got);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "speaker write failed: %s", esp_err_to_name(err));
            break;
        }
    }
    // Событие уходит, когда реплика прозвучала, а не когда её хвост лёг в буфер DMA
    device_board_play_finish();
}

static void player_task(void *arg)
{
    (void)arg;
    for (;;) {
        cue_item_t item;
        if (xQueueReceive(queue, &item, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (atomic_load(&generation) != item.generation) {
            continue; // реплика поставлена до обрыва: её не играют и о её конце не сообщают
        }
        play_one(&item);
        const core_event_t done = {.type = CORE_EV_SOUND_DONE, .sound = item.sound};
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
        esp_partition_munmap(handle);
        ESP_LOGE(TAG, "cues image refused: %s, device stays silent", cues_err_name(parsed));
        return ESP_FAIL;
    }
    QueueHandle_t q = xQueueCreate(QUEUE_LEN, sizeof(cue_item_t));
    if (q == NULL) {
        ESP_LOGE(TAG, "cue queue create failed");
        return ESP_ERR_NO_MEM;
    }
    queue = q; // до задачи: она сразу ждёт на очереди
    if (xTaskCreate(player_task, "cues", TASK_STACK, NULL, TASK_PRIO, NULL) != pdPASS) {
        queue = NULL; // без задачи реплики не копятся впустую: cue_player_play пишет «no cues»
        vQueueDelete(q);
        ESP_LOGE(TAG, "cue player task create failed");
        return ESP_ERR_NO_MEM;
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
    const cue_item_t item = {.sound = sound, .generation = atomic_load(&generation)};
    if (xQueueSend(queue, &item, 0) != pdTRUE) {
        ESP_LOGW(TAG, "cue queue is full, %s dropped", cue_name(sound));
    }
}

void cue_player_cut(void)
{
    atomic_fetch_add(&generation, 1);
}

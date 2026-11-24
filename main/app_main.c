// Точка входа: плата подаёт события кнопок, задача ядра решает, что делать, и исполняет действия.
// Пока исполнитель только пишет действия ядра в журнал: голос, глаза, задний экран, звук и сеть
// подключаются следующими задачами.
#include <inttypes.h>

#include "action_log.h"
#include "device_board.h"
#include "device_core.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define TICK_MS 100      // такт ядра: таймер записи, обратный отсчёт и ожидание ответа
#define EVENT_QUEUE_LEN 16
#define CORE_TASK_STACK 4096

static const char *TAG = "main";

static QueueHandle_t events;
static core_t core;

static void log_firmware(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    uint32_t flash_bytes = 0;
    esp_flash_get_size(NULL, &flash_bytes);
    ESP_LOGI(TAG, "%s %s, ESP-IDF %s", app->project_name, app->version, app->idf_ver);
    ESP_LOGI(TAG, "chip %s rev %d.%d, %d cores, flash %" PRIu32 " MB, PSRAM %u KB", CONFIG_IDF_TARGET,
             chip.revision / 100, chip.revision % 100, chip.cores, flash_bytes / (1024 * 1024),
             (unsigned)(esp_psram_get_size() / 1024));
}

// Зовётся из задачи периферии: событие только ставится в очередь, решает задача ядра
static void on_board_event(const core_event_t *ev)
{
    if (xQueueSend(events, ev, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event queue is full, button event dropped");
    }
}

static void handle(const core_event_t *ev)
{
    static core_out_t out;
    if (core_handle(&core, ev, &out) == CORE_REJECTED) {
        ESP_LOGW(TAG, "event %d rejected", (int)ev->type);
    }
    action_log(&out);
}

static void core_task(void *arg)
{
    (void)arg;
    uint64_t last_ms = (uint64_t)esp_timer_get_time() / 1000;
    for (;;) {
        core_event_t ev;
        const bool got = xQueueReceive(events, &ev, pdMS_TO_TICKS(TICK_MS)) == pdTRUE;
        // Прошедшее время подаётся до события: так событие ложится на своё время
        const uint64_t now_ms = (uint64_t)esp_timer_get_time() / 1000;
        if (now_ms > last_ms) {
            const core_event_t tick = {.type = CORE_EV_TICK, .elapsed_ms = (uint32_t)(now_ms - last_ms)};
            last_ms = now_ms;
            handle(&tick);
        }
        if (got) {
            handle(&ev);
        }
    }
}

void app_main(void)
{
    log_firmware();
    events = xQueueCreate(EVENT_QUEUE_LEN, sizeof(core_event_t));
    if (events == NULL) {
        ESP_LOGE(TAG, "event queue create failed");
        return;
    }
    if (device_board_start(on_board_event) != ESP_OK) {
        ESP_LOGE(TAG, "board start failed");
        return;
    }
    // Своё случайное число на каждое включение: идентификаторы записей не повторяются после перезапуска
    const uint64_t boot = ((uint64_t)esp_random() << 32) | esp_random();
    static core_out_t out;
    core_init(&core, boot, &out);
    action_log(&out);
    if (xTaskCreate(core_task, "core", CORE_TASK_STACK, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "core task create failed");
    }
}

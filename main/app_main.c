// Точка входа: плата подаёт события кнопок, сеть подаёт события связи и сообщения сервера, проигрыватель
// подаёт конец реплики, задача ядра решает, что делать. Все действия ядра пишутся в журнал; исполняются пока
// реплики и сигнал. Сообщения серверу несут номер кадра записи, который знает только модуль звука, поэтому
// отправлять их начнёт исполнитель вместе с ним.
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "core_log.h"
#include "cue_player.h"
#include "device_board.h"
#include "device_core.h"
#include "device_net.h"
#include "device_settings.h"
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
#define EVENT_QUEUE_LEN 32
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

// Зовётся из задачи периферии и из проигрывателя: событие только ставится в очередь, решает задача ядра
static void on_board_event(const core_event_t *ev)
{
    if (xQueueSend(events, ev, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event queue is full, device event dropped");
    }
}

// Копия отсчётов кадра ответа в событии из очереди принадлежит очереди и освобождается ровно здесь
static void event_free(const core_event_t *ev)
{
    if (ev->type == CORE_EV_ANSWER_FRAME) {
        free((void *)ev->answer.samples);
    }
}

// Зовётся из задачи сети. Отсчёты кадра ответа живут только до возврата, поэтому в очередь идёт копия;
// её освобождает задача ядра после обработки.
static void on_net_event(const core_event_t *ev)
{
    core_event_t copy = *ev;
    if (ev->type == CORE_EV_ANSWER_FRAME) {
        // Указатель в очереди всегда свой: копия или NULL. Без памяти кадр доходит до ядра битым,
        // и ядро обрывает ответ, а не играет его с дырой.
        int16_t *samples = ev->answer.count > 0 ? malloc(ev->answer.count * sizeof(int16_t)) : NULL;
        if (samples != NULL) {
            memcpy(samples, ev->answer.samples, ev->answer.count * sizeof(int16_t));
        }
        copy.answer.samples = samples;
        copy.answer.count = samples != NULL ? ev->answer.count : 0;
    }
    if (xQueueSend(events, &copy, pdMS_TO_TICKS(1000)) != pdTRUE) {
        ESP_LOGW(TAG, "event queue is full, server event dropped");
        event_free(&copy);
    }
}

// Исполнитель действий ядра: пока только реплики, сигнал и их обрыв; остальное подключат модули глаз,
// экрана и звука
static void execute(const core_out_t *out)
{
    core_log_actions(out);
    for (size_t i = 0; i < out->count; i++) {
        if (out->actions[i].type == CORE_ACT_SOUND_CUT) {
            cue_player_cut();
        } else if (out->actions[i].type == CORE_ACT_PLAY) {
            cue_player_play(out->actions[i].sound);
        }
    }
}

static void handle(const core_event_t *ev)
{
    static core_out_t out;
    const core_result_t result = core_handle(&core, ev, &out);
    core_log_event(ev, result);
    execute(&out);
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
            event_free(&ev);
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
    if (device_board_start(on_board_event, device_settings.speaker_volume) != ESP_OK) {
        ESP_LOGE(TAG, "board start failed");
        return;
    }
    // Без реплик устройство работает молча: проигрыватель сам пишет причину в журнал
    (void)cue_player_start(on_board_event);
    // Своё случайное число на каждое включение: идентификаторы записей не повторяются после перезапуска
    const uint64_t boot = ((uint64_t)esp_random() << 32) | esp_random();
    static core_out_t out;
    core_init(&core, boot, &out);
    execute(&out);
    if (xTaskCreate(core_task, "core", CORE_TASK_STACK, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "core task create failed");
        return;
    }
    // Сеть после ядра: события связи сразу находят очередь и задачу ядра
    if (device_net_start(on_net_event) != ESP_OK) {
        ESP_LOGE(TAG, "network start failed");
    }
}

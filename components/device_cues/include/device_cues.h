// Реплики устройства из раздела cues флеш-памяти: разбор образа и чтение реплики отсчётами 16 кГц.
// Чистая логика без ESP-IDF: образ приходит байтами (на плате это отображённый в память раздел),
// поэтому всё проверяется тестами на компьютере. Образ собирает scripts/cues.py.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "audio_adpcm.h"
#include "device_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CUES_RATE 16000

typedef enum {
    CUES_OK,
    CUES_ERR_HEADER,  // не образ реплик этой версии: например, раздел ещё не прошит
    CUES_ERR_SIZE,    // образ больше того, что прочитано, или меньше заголовка
    CUES_ERR_CRC,     // контрольная сумма не сходится: образ повреждён
    CUES_ERR_ENTRY,   // запись реплики выходит за образ или не сходится сама с собой
    CUES_ERR_MISSING, // в образе нет реплики, которую может попросить ядро
} cues_err_t;

typedef struct {
    struct {
        const uint8_t *data;
        uint32_t bytes;
        uint32_t samples;
    } sounds[CORE_SOUND_COUNT];
} cue_store_t;

// Разобрать образ из avail байтов. Хранилище ссылается на образ: он должен жить, пока читаются реплики.
// Не CUES_OK, значит хранилищем пользоваться нельзя.
cues_err_t cue_store_open(cue_store_t *store, const uint8_t *image, size_t avail);

// Длина реплики в отсчётах
uint32_t cue_store_samples(const cue_store_t *store, core_sound_t sound);

// Чтение одной реплики с начала
typedef struct {
    const uint8_t *next;
    uint32_t left;
    audio_adpcm_t adpcm;
} cue_reader_t;

void cue_reader_open(const cue_store_t *store, core_sound_t sound, cue_reader_t *reader);

// Следующие отсчёты, не больше max (max от 2); 0, когда реплика кончилась
size_t cue_reader_read(cue_reader_t *reader, int16_t *out, size_t max);

// Имя реплики для журнала и образа; для чужого значения «unknown»
const char *cue_name(core_sound_t sound);

// Причина отказа образа для журнала; для чужого значения «unknown»
const char *cues_err_name(cues_err_t err);

#ifdef __cplusplus
}
#endif

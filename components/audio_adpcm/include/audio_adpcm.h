// Кодек IMA ADPCM 4:1: 16-битный отсчёт в полубайт, младший полубайт байта раньше. Чистая логика без
// ESP-IDF: так же сжимает упаковщик реплик (scripts/cues.py), проверяется тестами на компьютере.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Состояние кодека между вызовами: предсказанный отсчёт и номер шага
typedef struct {
    int32_t predictor;
    uint8_t index;
} audio_adpcm_t;

// Начало звука: отсчёт 0 и самый малый шаг
void audio_adpcm_reset(audio_adpcm_t *st);

// Разжать bytes байтов в 2 * bytes отсчётов out
void audio_adpcm_decode(audio_adpcm_t *st, const uint8_t *in, size_t bytes, int16_t *out);

#ifdef __cplusplus
}
#endif

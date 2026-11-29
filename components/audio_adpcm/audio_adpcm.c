// Кодек IMA ADPCM: таблицы шагов и разжатие. Вход и выход: include/audio_adpcm.h.
#include "audio_adpcm.h"

static const int16_t steps[] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
    130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
    544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
    9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
};
#define STEP_LAST ((int)(sizeof(steps) / sizeof(steps[0])) - 1)

static const int8_t index_shift[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

void audio_adpcm_reset(audio_adpcm_t *st)
{
    st->predictor = 0;
    st->index = 0;
}

static int16_t decode_nibble(audio_adpcm_t *st, uint8_t nibble)
{
    const int32_t step = steps[st->index];
    int32_t diff = step >> 3;
    if (nibble & 4) {
        diff += step;
    }
    if (nibble & 2) {
        diff += step >> 1;
    }
    if (nibble & 1) {
        diff += step >> 2;
    }
    int32_t p = (nibble & 8) ? st->predictor - diff : st->predictor + diff;
    p = p > INT16_MAX ? INT16_MAX : (p < INT16_MIN ? INT16_MIN : p);
    st->predictor = p;
    int index = st->index + index_shift[nibble & 7];
    st->index = (uint8_t)(index < 0 ? 0 : (index > STEP_LAST ? STEP_LAST : index));
    return (int16_t)p;
}

void audio_adpcm_decode(audio_adpcm_t *st, const uint8_t *in, size_t bytes, int16_t *out)
{
    for (size_t i = 0; i < bytes; i++) {
        *out++ = decode_nibble(st, in[i] & 0x0F);
        *out++ = decode_nibble(st, in[i] >> 4);
    }
}

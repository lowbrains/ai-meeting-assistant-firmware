// Образ раздела реплик: заголовок, записи по репликам, сжатый звук. Раскладка та же, что пишет
// scripts/cues.py; числа little-endian. Вход и выход: include/device_cues.h.
#include "device_cues.h"

#include <string.h>

#define HEADER_SIZE 20
#define ENTRY_SIZE 36
#define NAME_SIZE 24
#define VERSION 1

// Имена реплик в образе по звукам ядра
static const char *const names[CORE_SOUND_COUNT] = {
    [CORE_SOUND_GREETING] = "greeting",
    [CORE_SOUND_REC_START] = "rec_start",
    [CORE_SOUND_REC_STOP_PROTOCOL] = "rec_stop_protocol",
    [CORE_SOUND_REC_STOP_SHORT] = "rec_stop_short",
    [CORE_SOUND_LINK_LOST] = "link_lost",
    [CORE_SOUND_LINK_STOP] = "link_stop",
    [CORE_SOUND_ANSWER_FAILED] = "answer_failed",
    [CORE_SOUND_ASK_TONE] = "ask_tone",
};

const char *cue_name(core_sound_t sound)
{
    return (unsigned)sound < CORE_SOUND_COUNT ? names[sound] : "unknown";
}

static const char *const err_names[] = {
    [CUES_OK] = "ok",
    [CUES_ERR_HEADER] = "not a cues image",
    [CUES_ERR_SIZE] = "size mismatch",
    [CUES_ERR_CRC] = "checksum mismatch",
    [CUES_ERR_ENTRY] = "cue entry outside the image",
    [CUES_ERR_MISSING] = "cue missing",
};

const char *cues_err_name(cues_err_t err)
{
    return (unsigned)err < sizeof(err_names) / sizeof(err_names[0]) ? err_names[err] : "unknown";
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t crc32(const uint8_t *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

// Звук ядра по имени записи; имя без нуля в своём поле или чужое даёт CORE_SOUND_COUNT
static core_sound_t sound_by_name(const uint8_t *field)
{
    if (memchr(field, 0, NAME_SIZE) == NULL) {
        return CORE_SOUND_COUNT;
    }
    for (int s = 0; s < CORE_SOUND_COUNT; s++) {
        if (strcmp((const char *)field, names[s]) == 0) {
            return (core_sound_t)s;
        }
    }
    return CORE_SOUND_COUNT;
}

cues_err_t cue_store_open(cue_store_t *store, const uint8_t *image, size_t avail)
{
    memset(store, 0, sizeof(*store));
    if (avail < HEADER_SIZE) {
        return CUES_ERR_SIZE;
    }
    if (memcmp(image, "CUES", 4) != 0 || image[4] != VERSION || get32(image + 8) != CUES_RATE) {
        return CUES_ERR_HEADER;
    }
    const uint32_t count = image[5];
    const uint32_t size = get32(image + 12);
    const uint32_t table_end = HEADER_SIZE + ENTRY_SIZE * count;
    if (size > avail || size < table_end) {
        return CUES_ERR_SIZE;
    }
    if (crc32(image + HEADER_SIZE, size - HEADER_SIZE) != get32(image + 16)) {
        return CUES_ERR_CRC;
    }
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *entry = image + HEADER_SIZE + ENTRY_SIZE * i;
        const uint32_t offset = get32(entry + NAME_SIZE);
        const uint32_t bytes = get32(entry + NAME_SIZE + 4);
        const uint32_t samples = get32(entry + NAME_SIZE + 8);
        // Сравнения без сложения смещения и длины: сумма не переполнится ни на каких числах образа
        if (offset < table_end || offset > size || bytes > size - offset || samples == 0 ||
            bytes != samples / 2 + samples % 2) {
            memset(store, 0, sizeof(*store));
            return CUES_ERR_ENTRY;
        }
        const core_sound_t sound = sound_by_name(entry);
        if (sound == CORE_SOUND_COUNT) {
            continue; // реплика, которую эта прошивка не знает
        }
        store->sounds[sound].data = image + offset;
        store->sounds[sound].bytes = bytes;
        store->sounds[sound].samples = samples;
    }
    for (int s = 0; s < CORE_SOUND_COUNT; s++) {
        if (store->sounds[s].data == NULL) {
            memset(store, 0, sizeof(*store));
            return CUES_ERR_MISSING;
        }
    }
    return CUES_OK;
}

uint32_t cue_store_samples(const cue_store_t *store, core_sound_t sound)
{
    return (unsigned)sound < CORE_SOUND_COUNT ? store->sounds[sound].samples : 0;
}

void cue_reader_open(const cue_store_t *store, core_sound_t sound, cue_reader_t *reader)
{
    memset(reader, 0, sizeof(*reader));
    audio_adpcm_reset(&reader->adpcm);
    if ((unsigned)sound < CORE_SOUND_COUNT) {
        reader->next = store->sounds[sound].data;
        reader->left = store->sounds[sound].samples;
    }
}

size_t cue_reader_read(cue_reader_t *reader, int16_t *out, size_t max)
{
    // Байт несёт два отсчёта; последний байт нечётной реплики несёт один, второй отбрасывается
    size_t bytes = max / 2;
    const size_t left_bytes = reader->left / 2 + reader->left % 2;
    if (bytes > left_bytes) {
        bytes = left_bytes;
    }
    audio_adpcm_decode(&reader->adpcm, reader->next, bytes, out);
    reader->next += bytes;
    size_t got = bytes * 2;
    if (got > reader->left) {
        got = reader->left;
    }
    reader->left -= (uint32_t)got;
    return got;
}

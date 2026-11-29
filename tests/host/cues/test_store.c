// Хранилище реплик: образ раздела cues из репозитория и испорченные образы. Тест смотрит только на вход
// (байты образа) и выход (ошибка разбора, длина и отсчёты реплики).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "device_cues.h"
#include "unity.h"

#define RATE 16000
#define HEADER 20
#define ENTRY 36
// Поля первой записи реплики: имя 24 байта, затем смещение звука, байты звука, отсчёты
#define FIRST_NAME HEADER
#define FIRST_OFFSET (HEADER + 24)
#define FIRST_BYTES (HEADER + 28)
#define FIRST_SAMPLES (HEADER + 32)

static uint8_t *image;
static size_t image_size;

void setUp(void)
{
    FILE *file = fopen(CUES_IMAGE, "rb");
    TEST_ASSERT_NOT_NULL_MESSAGE(file, "no cues image in the repository");
    TEST_ASSERT_EQUAL(0, fseek(file, 0, SEEK_END));
    const long size = ftell(file);
    TEST_ASSERT_TRUE_MESSAGE(size > HEADER, "cues image is too short");
    image_size = (size_t)size;
    TEST_ASSERT_EQUAL(0, fseek(file, 0, SEEK_SET));
    image = malloc(image_size);
    TEST_ASSERT_NOT_NULL(image);
    TEST_ASSERT_EQUAL_size_t(image_size, fread(image, 1, image_size, file));
    fclose(file);
}

void tearDown(void)
{
    free(image);
}

// CRC32 образа (как zlib), своя копия теста; проверена на известном значении для «123456789»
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

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// Пересчитать контрольную сумму после правки: так проверяются правила глубже суммы
static void reseal(uint8_t *img)
{
    put32(img + 16, crc32(img + HEADER, get32(img + 12) - HEADER));
}

static void test_own_crc_matches_known_value(void)
{
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, crc32((const uint8_t *)"123456789", 9));
}

static void test_repository_image_holds_every_sound_of_the_core(void)
{
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_OK, cue_store_open(&store, image, image_size));
    for (int s = 0; s < CORE_SOUND_COUNT; s++) {
        const uint32_t samples = cue_store_samples(&store, (core_sound_t)s);
        TEST_ASSERT_TRUE_MESSAGE(samples >= RATE / 20 && samples <= 10 * RATE, cue_name((core_sound_t)s));
    }
    TEST_ASSERT_LESS_THAN_UINT32(RATE / 2, cue_store_samples(&store, CORE_SOUND_ASK_TONE)); // сигнал короткий
    TEST_ASSERT_GREATER_THAN_UINT32(RATE, cue_store_samples(&store, CORE_SOUND_GREETING));
}

static void test_cue_reads_to_its_exact_length_then_ends(void)
{
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_OK, cue_store_open(&store, image, image_size));
    cue_reader_t reader;
    cue_reader_open(&store, CORE_SOUND_LINK_STOP, &reader);
    int16_t chunk[512];
    size_t total = 0, got;
    while ((got = cue_reader_read(&reader, chunk, 512)) > 0) {
        total += got;
    }
    TEST_ASSERT_EQUAL_UINT32(cue_store_samples(&store, CORE_SOUND_LINK_STOP), total);
    TEST_ASSERT_EQUAL_size_t(0, cue_reader_read(&reader, chunk, 512));
}

// Кусками любой длины выходят те же отсчёты, что одним куском
static void test_reading_in_uneven_chunks_gives_the_same_sound(void)
{
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_OK, cue_store_open(&store, image, image_size));
    const uint32_t n = cue_store_samples(&store, CORE_SOUND_ANSWER_FAILED);
    int16_t *whole = calloc(n + 2, sizeof(int16_t));
    int16_t *parts = calloc(n + 2, sizeof(int16_t));
    cue_reader_t reader;
    cue_reader_open(&store, CORE_SOUND_ANSWER_FAILED, &reader);
    TEST_ASSERT_EQUAL_size_t(n, cue_reader_read(&reader, whole, n + 2));
    cue_reader_open(&store, CORE_SOUND_ANSWER_FAILED, &reader);
    const size_t sizes[] = {2, 3, 7, 160, 1001};
    size_t at = 0, got, k = 0;
    while ((got = cue_reader_read(&reader, parts + at, sizes[k++ % 5])) > 0) {
        at += got;
    }
    TEST_ASSERT_EQUAL_size_t(n, at);
    TEST_ASSERT_EQUAL_INT16_ARRAY(whole, parts, n);
    free(whole);
    free(parts);
}

static void test_erased_partition_is_refused(void)
{
    memset(image, 0xFF, image_size);
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_ERR_HEADER, cue_store_open(&store, image, image_size));
}

static void test_image_larger_than_what_was_read_is_refused(void)
{
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_ERR_SIZE, cue_store_open(&store, image, image_size - 1));
    TEST_ASSERT_EQUAL(CUES_ERR_SIZE, cue_store_open(&store, image, HEADER - 1));
}

static void test_flipped_byte_is_refused(void)
{
    image[image_size - 1] ^= 0xFF;
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_ERR_CRC, cue_store_open(&store, image, image_size));
}

static void test_sound_outside_the_image_is_refused(void)
{
    // Первая реплика: смещение звука почти в конец образа, длина прежняя
    put32(image + FIRST_OFFSET, (uint32_t)image_size - 1);
    reseal(image);
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_ERR_ENTRY, cue_store_open(&store, image, image_size));
}

static void test_wrong_byte_count_for_samples_is_refused(void)
{
    put32(image + FIRST_SAMPLES, get32(image + FIRST_SAMPLES) + 10); // отсчётов больше, чем байтов звука
    reseal(image);
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_ERR_ENTRY, cue_store_open(&store, image, image_size));
}

static void test_sound_inside_the_entry_table_is_refused(void)
{
    put32(image + FIRST_OFFSET, HEADER); // звук поверх самих записей
    reseal(image);
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_ERR_ENTRY, cue_store_open(&store, image, image_size));
}

static void test_sound_without_samples_is_refused(void)
{
    put32(image + FIRST_BYTES, 0);
    put32(image + FIRST_SAMPLES, 0);
    reseal(image);
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_ERR_ENTRY, cue_store_open(&store, image, image_size));
}

// Реплику, которой эта прошивка не знает, образ может нести: она пропускается, а без своей реплики нельзя
static void test_unknown_cue_name_is_skipped_but_its_sound_is_missing(void)
{
    char name[24] = "farewell";
    TEST_ASSERT_EQUAL_STRING("greeting", (const char *)image + FIRST_NAME); // первая запись в образе
    memcpy(image + FIRST_NAME, name, sizeof(name));
    reseal(image);
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_ERR_MISSING, cue_store_open(&store, image, image_size));
}

static void test_name_without_terminating_zero_is_not_a_cue(void)
{
    memset(image + FIRST_NAME, 'g', 24);
    reseal(image);
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_ERR_MISSING, cue_store_open(&store, image, image_size));
}

static void test_image_without_a_sound_of_the_core_is_refused(void)
{
    // Одна реплика из восьми: заголовок говорит «одна», остальные записи становятся частью звука
    image[5] = 1;
    reseal(image);
    cue_store_t store;
    TEST_ASSERT_EQUAL(CUES_ERR_MISSING, cue_store_open(&store, image, image_size));
}

static void test_every_sound_has_a_name_for_the_log(void)
{
    for (int s = 0; s < CORE_SOUND_COUNT; s++) {
        TEST_ASSERT_NOT_NULL(cue_name((core_sound_t)s));
    }
    TEST_ASSERT_EQUAL_STRING("rec_stop_protocol", cue_name(CORE_SOUND_REC_STOP_PROTOCOL));
    TEST_ASSERT_EQUAL_STRING("unknown", cue_name(CORE_SOUND_COUNT));
}

static void test_every_refusal_has_its_own_name_for_the_log(void)
{
    const cues_err_t errors[] = {CUES_ERR_HEADER, CUES_ERR_SIZE, CUES_ERR_CRC, CUES_ERR_ENTRY, CUES_ERR_MISSING};
    for (size_t i = 0; i < 5; i++) {
        for (size_t j = i + 1; j < 5; j++) {
            TEST_ASSERT_TRUE(strcmp(cues_err_name(errors[i]), cues_err_name(errors[j])) != 0);
        }
    }
    TEST_ASSERT_EQUAL_STRING("checksum mismatch", cues_err_name(CUES_ERR_CRC));
    TEST_ASSERT_EQUAL_STRING("unknown", cues_err_name((cues_err_t)99));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_own_crc_matches_known_value);
    RUN_TEST(test_repository_image_holds_every_sound_of_the_core);
    RUN_TEST(test_cue_reads_to_its_exact_length_then_ends);
    RUN_TEST(test_reading_in_uneven_chunks_gives_the_same_sound);
    RUN_TEST(test_erased_partition_is_refused);
    RUN_TEST(test_image_larger_than_what_was_read_is_refused);
    RUN_TEST(test_flipped_byte_is_refused);
    RUN_TEST(test_sound_outside_the_image_is_refused);
    RUN_TEST(test_wrong_byte_count_for_samples_is_refused);
    RUN_TEST(test_sound_inside_the_entry_table_is_refused);
    RUN_TEST(test_sound_without_samples_is_refused);
    RUN_TEST(test_unknown_cue_name_is_skipped_but_its_sound_is_missing);
    RUN_TEST(test_name_without_terminating_zero_is_not_a_cue);
    RUN_TEST(test_image_without_a_sound_of_the_core_is_refused);
    RUN_TEST(test_every_sound_has_a_name_for_the_log);
    RUN_TEST(test_every_refusal_has_its_own_name_for_the_log);
    return UNITY_END();
}

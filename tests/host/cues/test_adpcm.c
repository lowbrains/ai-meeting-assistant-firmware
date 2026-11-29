// Декодер IMA ADPCM: те же байты и отсчёты, что у упаковщика реплик. Ожидаемое посчитано вручную по таблицам IMA.
#include "audio_adpcm.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

// Пять отсчётов из трёх байтов, младший полубайт раньше: рост, рост, спад, малый шаг, рост
static void test_decode_matches_hand_worked_example(void)
{
    const uint8_t data[] = {0x77, 0x0F, 0x03};
    const int16_t expected[] = {11, 41, -22, -13, 44};
    int16_t out[6] = {0};
    audio_adpcm_t st;
    audio_adpcm_reset(&st);
    audio_adpcm_decode(&st, data, 2, out);     // два байта: четыре отсчёта
    audio_adpcm_decode(&st, data + 2, 1, out + 4); // состояние переходит через вызовы
    TEST_ASSERT_EQUAL_INT16_ARRAY(expected, out, 5);
}

static void test_long_rise_saturates_at_int16_max(void)
{
    uint8_t data[20];
    for (size_t i = 0; i < sizeof(data); i++) {
        data[i] = 0x77;
    }
    int16_t out[40];
    audio_adpcm_t st;
    audio_adpcm_reset(&st);
    audio_adpcm_decode(&st, data, sizeof(data), out);
    TEST_ASSERT_EQUAL_INT16(32767, out[39]);
}

static void test_long_fall_saturates_at_int16_min(void)
{
    uint8_t data[20];
    for (size_t i = 0; i < sizeof(data); i++) {
        data[i] = 0xFF;
    }
    int16_t out[40];
    audio_adpcm_t st;
    audio_adpcm_reset(&st);
    audio_adpcm_decode(&st, data, sizeof(data), out);
    TEST_ASSERT_EQUAL_INT16(-32768, out[39]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_decode_matches_hand_worked_example);
    RUN_TEST(test_long_rise_saturates_at_int16_max);
    RUN_TEST(test_long_fall_saturates_at_int16_min);
    return UNITY_END();
}

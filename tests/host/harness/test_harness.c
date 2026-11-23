// Проверочный тест обвязки: тесты на C собираются с проверкой памяти (AddressSanitizer).
// Без неё выход за границу буфера в логике устройства проявился бы только на плате.
#include "unity.h"

#if defined(__SANITIZE_ADDRESS__)
#define MEMORY_CHECK_ON 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define MEMORY_CHECK_ON 1
#endif
#endif
#ifndef MEMORY_CHECK_ON
#define MEMORY_CHECK_ON 0
#endif

void setUp(void) {}
void tearDown(void) {}

static void test_tests_are_built_with_memory_check(void)
{
    TEST_ASSERT_TRUE_MESSAGE(MEMORY_CHECK_ON, "tests are built without AddressSanitizer");
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_tests_are_built_with_memory_check);
    return UNITY_END();
}

// Примеры байтов контракта из tests/contract/vectors.txt: те же, что проверяют тесты приёмника на Python
#pragma once

#include <stddef.h>
#include <stdint.h>

#define VECTOR_MAX 256

// Байты примера «направление сообщение», например «server ack». Нет примера, значит тест падает.
size_t vector_bytes(const char *name, uint8_t *out, size_t cap);

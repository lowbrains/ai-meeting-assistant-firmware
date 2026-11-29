#include "vectors.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return -1;
}

size_t vector_bytes(const char *name, uint8_t *out, size_t cap)
{
    FILE *file = fopen(CONTRACT_VECTORS, "r");
    TEST_ASSERT_NOT_NULL_MESSAGE(file, "no contract vectors file");
    char line[1024];
    const size_t name_len = strlen(name);
    size_t count = 0;
    bool found = false;
    while (!found && fgets(line, sizeof(line), file) != NULL) {
        if (line[0] == '#' || strncmp(line, name, name_len) != 0 || line[name_len] != ' ') {
            continue;
        }
        found = true;
        for (const char *p = line + name_len + 1; hex_digit(p[0]) >= 0; p += 2) {
            TEST_ASSERT_TRUE_MESSAGE(hex_digit(p[1]) >= 0, "odd hex in contract vector");
            TEST_ASSERT_TRUE_MESSAGE(count < cap, "contract vector too long");
            out[count++] = (uint8_t)(hex_digit(p[0]) * 16 + hex_digit(p[1]));
        }
    }
    fclose(file);
    TEST_ASSERT_TRUE_MESSAGE(found, name);
    return count;
}

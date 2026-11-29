# Тесты реплик: кодек IMA ADPCM и образ раздела реплик, без ESP-IDF. Образ из репозитория тот же, что
# сборка прошивает в раздел cues; тот же ручной пример ADPCM проверяет упаковщик (tests/scripts/test_cues.py).
set(components "${CMAKE_CURRENT_SOURCE_DIR}/../../../components")
include_directories("${components}/audio_adpcm/include" "${components}/device_cues/include"
                    "${components}/device_core/include")
add_compile_definitions(CUES_IMAGE="${components}/device_cues/cues.bin")

host_test(test_adpcm.c SOURCES "${components}/audio_adpcm/audio_adpcm.c")
host_test(test_store.c SOURCES "${components}/device_cues/device_cues.c" "${components}/audio_adpcm/audio_adpcm.c")

# Реплики устройства: разбор образа раздела cues и чтение реплик, без ESP-IDF. Сам образ (cues.bin, собирает
# scripts/cues.py) прошивается в раздел cues той же командой, что и приложение: он попадает в flash_args.
idf_component_register(SRCS "device_cues.c"
                       INCLUDE_DIRS "include"
                       REQUIRES audio_adpcm device_core)

esptool_py_flash_to_partition(flash "cues" "${CMAKE_CURRENT_LIST_DIR}/cues.bin")

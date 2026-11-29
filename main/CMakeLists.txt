# Без списка зависимостей main видит все компоненты, как в примерах ESP-ADF. Заголовки платы ADF, которые
# подключают driver и esp_peripherals, не объявляя их, берёт только device_board: там зависимости перечислены явно.
idf_component_register(SRCS "app_main.c" "core_log.c" "cue_player.c")

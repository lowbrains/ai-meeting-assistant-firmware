# Без списка зависимостей main видит все компоненты, как в примерах ESP-ADF:
# заголовки платы ADF подключают заголовки driver и esp_peripherals, не объявляя их
idf_component_register(SRCS "app_main.c")

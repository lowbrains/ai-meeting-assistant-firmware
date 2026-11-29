# Сеть устройства: Wi-Fi только с паролем, одно соединение WebSocket поверх TLS со сверкой отпечатка
# сертификата сервера, подпись ключом устройства. Логику сеанса держит server_link, здесь только ESP-IDF.
idf_component_register(SRCS "device_net.c"
                       INCLUDE_DIRS "include"
                       REQUIRES device_core
                       PRIV_REQUIRES server_link device_settings esp_wifi esp_netif esp_event nvs_flash mbedtls
                                     esp_timer tcp_transport espressif__esp_websocket_client)

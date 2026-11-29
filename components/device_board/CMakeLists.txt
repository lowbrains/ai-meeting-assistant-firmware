# Плата LyraT V4.3: кодек, вывод звука и кнопки. Единственная часть прошивки, которая знает про железо платы.
# Заголовок платы ESP-ADF (board.h) подключает заголовки audio_hal, esp_peripherals, display_service и driver,
# не объявляя их у себя публично, поэтому они перечислены здесь.
idf_component_register(SRCS "device_board_lyrat.c" "device_board_audio.c" "device_board_buttons.c"
                       INCLUDE_DIRS "include"
                       REQUIRES device_core
                       PRIV_REQUIRES audio_board audio_hal audio_sal esp_peripherals display_service driver esp_driver_i2s)

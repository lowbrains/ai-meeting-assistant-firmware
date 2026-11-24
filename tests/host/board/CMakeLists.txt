# Тесты кнопок платы: сопоставление кнопок LyraT с событиями ядра, без ESP-IDF
set(components "${CMAKE_CURRENT_SOURCE_DIR}/../../../components")
include_directories("${components}/device_board/include" "${components}/device_core/include")

host_test(test_buttons.c SOURCES "${components}/device_board/device_board_buttons.c")

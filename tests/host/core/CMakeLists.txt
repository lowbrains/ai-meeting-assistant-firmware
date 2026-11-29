# Тесты ядра устройства: исходники компонента прошивки, собранные обычным компилятором компьютера
set(core "${CMAKE_CURRENT_SOURCE_DIR}/../../../components/device_core")
include_directories("${core}/include")
set(core_sources "${core}/device_core.c" core_kit.c)

host_test(test_power.c SOURCES ${core_sources})
host_test(test_recording.c SOURCES ${core_sources})
host_test(test_questions.c SOURCES ${core_sources})
host_test(test_link.c SOURCES ${core_sources})
host_test(test_server.c SOURCES ${core_sources})
host_test(test_scenarios.c SOURCES ${core_sources})
host_test(test_sounds.c SOURCES ${core_sources})

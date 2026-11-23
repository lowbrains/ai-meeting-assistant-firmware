# Тесты логики прошивки на компьютере, без платы. Запуск вместе с остальными тестами: scripts/test.sh.
# Unity берётся из ESP-IDF (та же версия, что у прошивки), компилятор обычный компьютерный.
# Каждая папка tests/host/<модуль> со своим CMakeLists.txt подключается сама; тесты в ней
# объявляет функция host_test, по программе на файл теста.
cmake_minimum_required(VERSION 3.16)
project(firmware_host_tests C)

set(unity_dir "$ENV{IDF_PATH}/components/unity/unity/src")
if(NOT EXISTS "${unity_dir}/unity.c")
    message(FATAL_ERROR "Нет Unity из ESP-IDF (${unity_dir}): окружение ESP-IDF не включено")
endif()

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Проверка памяти и неопределённого поведения: выход за границу буфера в логике виден до прошивки
add_compile_options(-Wall -Wextra -Werror -g -fno-omit-frame-pointer
                    -fsanitize=address,undefined -fno-sanitize-recover=all)
add_link_options(-fsanitize=address,undefined)

add_library(unity STATIC "${unity_dir}/unity.c")
target_include_directories(unity PUBLIC "${unity_dir}")
# Unity чужой код: его предупреждения сборку тестов не роняют
target_compile_options(unity PRIVATE -w)

enable_testing()

# host_test(<файл теста> [SOURCES <исходники проверяемого модуля>...])
function(host_test test_file)
    cmake_parse_arguments(arg "" "" "SOURCES" ${ARGN})
    get_filename_component(module "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
    get_filename_component(name "${test_file}" NAME_WE)
    set(target "${module}_${name}")
    add_executable(${target} "${test_file}" ${arg_SOURCES})
    target_link_libraries(${target} PRIVATE unity)
    add_test(NAME "${module}/${name}" COMMAND ${target})
    # Пропущенный тест (TEST_IGNORE) Unity в код выхода не считает: по итоговой строке Unity его роняет ctest.
    set_tests_properties("${module}/${name}" PROPERTIES FAIL_REGULAR_EXPRESSION "[1-9][0-9]* Ignored")
endfunction()

file(GLOB modules LIST_DIRECTORIES true CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*")
foreach(module ${modules})
    if(EXISTS "${module}/CMakeLists.txt")
        add_subdirectory("${module}")
    endif()
endforeach()

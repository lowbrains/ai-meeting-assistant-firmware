# Прошивка макета ИИ-ассистента встреч. Сборка: idf.py build (окружение: . ~/esp/esp-adf/export.sh)
cmake_minimum_required(VERSION 3.16)

set(PROJECT_VER "0.1.0")

# Компоненты ESP-ADF (поддержка платы LyraT, кодек ES8388) подключаются до project.cmake
include($ENV{ADF_PATH}/CMakeLists.txt)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(ai_meeting_assistant)

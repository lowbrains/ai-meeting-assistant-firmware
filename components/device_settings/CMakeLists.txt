# Настройки устройства из файла вне репозитория (scripts/settings.py). Исходник со значениями создаётся
# в папке сборки на каждой сборке и переписывается, только когда настройки поменялись. Нет настроек
# или они плохие: сборка останавливается с объяснением, что не так.
set(generated "${CMAKE_CURRENT_BINARY_DIR}/device_settings.c")
idf_component_register(SRCS "${generated}" INCLUDE_DIRS "include")

idf_build_get_property(python PYTHON)
add_custom_target(device_settings_source
                  COMMAND "${python}" "${CMAKE_CURRENT_LIST_DIR}/../../scripts/settings.py" generate --out "${generated}"
                  BYPRODUCTS "${generated}"
                  COMMENT "Device settings from outside the repository"
                  VERBATIM)
add_dependencies(${COMPONENT_LIB} device_settings_source)

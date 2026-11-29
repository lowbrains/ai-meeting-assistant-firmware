# Тесты обмена с сервером: кодек контракта и сеанс связи, без сети и без ESP-IDF.
# Примеры байтов контракта общие с тестами приёмника на Python (tests/contract/vectors.txt).
set(components "${CMAKE_CURRENT_SOURCE_DIR}/../../../components")
include_directories("${components}/server_link/include" "${components}/device_core/include")
add_compile_definitions(CONTRACT_VECTORS="${CMAKE_CURRENT_SOURCE_DIR}/../../contract/vectors.txt")
set(contract_sources "${components}/server_link/server_contract.c" vectors.c)

host_test(test_contract.c SOURCES ${contract_sources})
set(session_sources ${contract_sources} "${components}/server_link/link_session.c" session_kit.c)
host_test(test_handshake.c SOURCES ${session_sources})
host_test(test_messages.c SOURCES ${session_sources})

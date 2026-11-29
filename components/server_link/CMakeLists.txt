# Обмен с сервером без сети и без железа: кодек контракта и сеанс связи, проверяются тестами на компьютере
# (tests/host/link). Сеть, TLS и ключ устройства подключает components/device_net.
idf_component_register(SRCS "server_contract.c" "link_session.c"
                       INCLUDE_DIRS "include"
                       REQUIRES device_core)

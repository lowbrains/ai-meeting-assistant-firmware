<h2 align="center">Прошивка ИИ-ассистента встреч: устройство для переговорных, которое записывает встречу</h2>

<p align="center">
  <a href="CMakeLists.txt"><img src="https://img.shields.io/badge/ESP--IDF-5.5.3-E7352C?logo=espressif&logoColor=white" alt="ESP-IDF 5.5.3"></a>
  <a href="CMakeLists.txt"><img src="https://img.shields.io/badge/ESP--ADF-2.8-E7352C?logo=espressif&logoColor=white" alt="ESP-ADF 2.8"></a>
  <a href="sdkconfig.defaults"><img src="https://img.shields.io/badge/%D0%BF%D0%BB%D0%B0%D1%82%D0%B0-ESP32--LyraT%20V4.3-555555" alt="Плата ESP32-LyraT V4.3"></a>
</p>

Устройство стоит в переговорной: записывает встречу, передаёт звук по Wi-Fi на сервер заказчика и отвечает голосом на кнопки. Протокол встречи готовит сервер, устройство его не хранит. Сейчас прошивка собирается под макет на отладочной плате ESP32-LyraT V4.3; плата корпуса (XIAO ESP32S3 на ReSpeaker XVF3800) появится позже.

---

## ✨ Возможности

Пока это каркас: прошивка печатает версию, чип, флеш и PSRAM и запускает аудиокодек ES8388 платы. Запись, кнопки, экраны и передача звука добавляются задачами из [GitHub Issues](https://github.com/lowbrains/ai-meeting-assistant-firmware/issues).

---

## 🚀 Быстрый старт

### Окружение

macOS, ESP-ADF v2.8 со встроенным ESP-IDF v5.5.3, инструменты только для `esp32`:

```bash
mkdir -p ~/esp && cd ~/esp
git clone --branch v2.8 --depth 1 https://github.com/espressif/esp-adf.git esp-adf
cd esp-adf && git submodule update --init --recursive --depth 1
cd esp-idf && ./install.sh esp32 && python3 tools/idf_tools.py install cmake ninja
```

### Сборка

```bash
. ~/esp/esp-adf/export.sh
idf.py build
```

`export.sh` из ESP-ADF включает окружение ESP-IDF и накладывает на него патчи ADF. Если репозиторий лежит в папке, которая синхронизируется с iCloud, сборку стоит вывести из синхронизации до первого запуска: `mkdir build.nosync && ln -s build.nosync build`.

---

## 🧭 Как устроено

| Часть | Что делает |
|---|---|
| `main/app_main.c` | точка входа: сведения о прошивке и чипе, запуск кодека платы |
| `CMakeLists.txt` | подключает компоненты ESP-ADF до сборки ESP-IDF |
| `sdkconfig.defaults` | плата LyraT V4.3, PSRAM, флеш 4 МБ, такт FreeRTOS 1 мс |
| `dependencies.lock` | закреплённые версии компонентов из реестра Espressif |

Плату обслуживает компонент ESP-ADF `audio_board`: кодек ES8388 на I2C, усилители NS4150, кнопки. Компонент `main` собирается без списка зависимостей, как примеры ADF: заголовки платы подключают `driver`, `audio_sal` и `esp_peripherals`, не объявляя их.

---

## 🔧 Настройка

Настройки сборки лежат в `sdkconfig.defaults`; `sdkconfig` генерируется из них и в git не хранится. Пароли Wi-Fi и адреса серверов в репозиторий не попадают.

### Подключение к LyraT V4.3

| Деталь | Выводы платы |
|---|---|
| Глаза GC9A01 ×2, параллельно | разъём JTAG: такт GPIO14, данные GPIO13, DC GPIO15; RES и BLK на 3,3 В, CS на GND |
| OLED 1,3″ SH1106, режим I2C | разъём I2C: SDA GPIO18, SCL GPIO23; вывод D/C на GND (адрес 0x3C) |
| Динамик 4 Ом, 3 Вт | разъём динамика JST PH 2,0 |
| Кнопки | Rec GPIO36, Mode GPIO39, сенсорная Play GPIO33 |
| Звук (занято платой) | I2S: MCLK GPIO0, BCK GPIO5, WS GPIO25, выход GPIO26, вход GPIO35; усилители GPIO21 |

- Переключатели DIP 3…6 ставятся в ON (режим JTAG): тогда GPIO12…15 идут на разъём глаз.
- GPIO12 оставляется свободным: высокий уровень на нём при включении не даёт плате загрузиться.
- Сенсорная кнопка Vol− сидит на GPIO13, это линия данных глаз: вместе с глазами она не работает.
- Кодек (0x10) и OLED (0x3C) делят шину I2C без конфликта адресов.

---

## 🚢 Развёртывание

Плата подключается обоими micro-USB: питание и UART (мост CP210x, драйвер встроен в macOS). Питание включается переключателем на плате.

```bash
ls /dev/cu.usbserial-*
idf.py -p /dev/cu.usbserial-XXXX flash monitor
```

Выход из монитора: Ctrl+]. Если плата не перешла в режим прошивки сама: держать Boot, нажать Reset, отпустить Boot.

---

## 🚧 Ограничения

- Прошивка собирается только под ESP32-LyraT V4.3; для платы корпуса понадобится свой модуль платы.
- Глаза и карта microSD делят выводы GPIO12…15, поэтому вместе не работают.
- ESP-ADF 2.x получает только исправления; ветка 3.0 с ней несовместима.
- На плате прошивка пока не проверялась.

---

## 📄 Лицензия

Все права защищены. Открытой лицензии у кода нет: использовать и распространять его можно только с разрешения правообладателя.

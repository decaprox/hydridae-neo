# ESP32

Две прошивки:

- **`hyserial/hylink.h`** — рантайм для узлов `esp32`, `esp32s3`, `blackpill` и `pico2` (ESP32 на
  USB-последовательном порту; ESP32-S3 на своём USB или UART0; Black Pill STM32F411 на собственном
  USB, ветка `ARDUINO_ARCH_STM32`; Pico 2 RP2350 на собственном USB, ветка `ARDUINO_ARCH_RP2040`). Прошивку
  генерирует и заливает сам движок из конструктора в редакторе (средняя кнопка по узлу); файл
  встраивается в движок при сборке. Протокол — `src/esp32/include/hy/esp32/wire.hpp`,
  описание — `docs/qt-rewrite/07-python-plugins-devices.md` §4.2. Руками его подключать не нужно.
- **`HydridaeLink/`** — Arduino-библиотека для платы по Wi-Fi (OSC по UDP), ниже.

# ESP32: HydridaeLink

Arduino-библиотека для ESP32: плата обменивается с движком Hydridae OSC-сообщениями по UDP и
находит его через mDNS.

- Плата объявляет себя как `<имя>._osc._udp.local` (TXT `role=device`).
- Движок находит по `_hydridae._udp` (в патче — `mdns.advertise _hydridae._udp hydridae 9000`).
- `hy.send("/adc", value)` уходит в движок как `/<имя>/adc value`, разбирать — `route /sensor-1/adc`.
- `hy.on("/led", handler)` вызывается на входящее `/led …` (или `/<имя>/led …`).
- Без мультикаста в сети: `hy.setEngine(IPAddress(…), 9000)`.

Установка: скопировать `HydridaeLink/` в `~/Arduino/libraries/` (или `lib/` проекта PlatformIO).
Пример: `HydridaeLink/examples/Sensor`, парный патч — `examples/esp32.hyp`.

## Проверка без платы
OSC-кодек и типы класса проверяются на хосте (заглушки API ядра ESP32 3.x в `test/`):

```bash
make firmware-test
```

На реальной ESP32 библиотека пока **не собиралась** (в окружении разработки нет toolchain).

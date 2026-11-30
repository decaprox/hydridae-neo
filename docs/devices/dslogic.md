# DreamSourceLab DSLogic Plus (логический анализатор)

Узел: `sigrok.capture @driver dreamsourcelab-dslogic` (крейт `hy-io-sigrok`, нужен `sigrok-cli`).

## Подготовка
1. `sigrok-cli` (Debian/Ubuntu: пакет `sigrok-cli`).
2. Прошивка и битстримы FPGA DreamSourceLab — не входят в sigrok. Их извлекают из DSView скриптом
   `sigrok-fwextract-dreamsourcelab-dslogic` (репозиторий sigrok-util) и кладут в
   `/usr/share/sigrok-firmware/` (или `~/.local/share/sigrok-firmware/`). Нужны файлы
   `dreamsourcelab-dslogic-plus-fx2.fw` и `dreamsourcelab-dslogic-plus-fpga.fw`.
3. Доступ к USB без root: udev-правило из пакета `libsigrok` (`60-libsigrok.rules`), пользователь
   в группе `plugdev`.
4. Проверка: `sigrok-cli --scan` должен показать `dreamsourcelab-dslogic - DreamSourceLab DSLogic Plus …`.

## Пример
```
sigrok.capture @driver dreamsourcelab-dslogic @channels D0,D1 @samplerate 10m @samples 100000
               @trigger D0=f @config voltage_threshold=1.6-1.6 @decoder i2c:scl=D0:sda=D1
```
Выход 0 — захват (`Digital`, 2 байта на отсчёт для 16 каналов) → узел `logic`;
выход 1 — строки декодера → `table`/`textlog`.

Без прибора то же самое работает с `@driver demo` (`examples/logic.hyp`).

# 01. Архитектура C++/Qt-реализации

Разделы: 1 принципы · 2 процессы и потоки · 3 модули · 4 Qt: что можно · 5 сторонние библиотеки ·
6 владение и ошибки · 7 сборка · 8 стиль · 9 CI · 10 нефункциональные требования.

## 1. Принципы (наследуются без изменений)

1. **Движок и редактор — разные процессы, связанные только сетью** (ADR-0001). Редактор не исполняет
   узлы и не держит состояния виджетов; клиент подключается по WebSocket даже к `localhost`.
2. **Один поток-планировщик** владеет графом и всеми экземплярами узлов (ADR-0002). Узлам не нужны
   блокировки. Всё внешнее попадает в планировщик через входящую очередь.
3. **Обработчик узла не блокируется и не делает IO.** IO — в IO-потоке или собственном потоке узла,
   результат возвращается событием.
4. **Детерминизм.** Одинаковый вход и логическое время дают одинаковый выход; проверяется на
   виртуальных часах без сна.
5. Пути к файлам относятся к машине движка; клиент не предполагает, что он на ней же.

## 2. Процессы и потоки

```
┌───────────────────────────── hyd (процесс) ──────────────────────────────────┐
│ Поток планировщика (std::thread, владеет Engine и всеми Node)                │
│   inbox (MPSC) ◄── NodeSender::send / EngineHandle::send / ::call            │
│   очередь событий (time, seq), каскады depth-first                           │
│                                                                              │
│ IO-поток (QThread + QEventLoop)  ── QtIoRuntime ──┐                          │
│   QWebSocketServer (сессии клиентов)               │ IoTask::start/stop       │
│   QSerialPort, QUdpSocket, QTcpSocket, QWebSocket, │                          │
│   QNetworkAccessManager, QLowEnergyController      │                          │
│                                                                              │
│ Потоки узлов (std::jthread): чтение подпроцессов (sigrok, gst), кодирование  │
│   JPEG, CV-операции, libmodbus, libgpiod, USBTMC, mosquitto-loop             │
│ Python-воркер (один поток, GIL) для @async-узлов                             │
└──────────────────────────────────────────────────────────────────────────────┘
                         │ WebSocket (бинарные кадры postcard)
┌───────────────────────────── hy-editor (процесс) ────────────────────────────┐
│ Главный поток Qt: GUI, QWebSocket клиента, hy::client::Session               │
└──────────────────────────────────────────────────────────────────────────────┘
```

Правила потоков (**ДОЛЖНЫ** соблюдаться; проверяются TSan и ревью):

- **T1.** `Engine`, `Node`, `Ctx`, `Hub` трогает только поток планировщика. Исключения — потокобезопасные
  точки входа: `EngineHandle::send`, `EngineHandle::call`, `NodeSender::send`, `IoRuntime::post`.
- **T2.** Из потока планировщика нельзя вызывать блокирующие системные вызовы и ждать другие потоки.
  Единственное допустимое ожидание — `condition_variable` планировщика на пустой очереди.
- **T3.** Сообщение из любого потока в узел — только `NodeSender` (несёт `generation` узла; опоздавшие
  сообщения отбрасываются движком).
- **T4.** Qt-объекты создаются и живут в одном потоке. Между потоками — только `QMetaObject::invokeMethod`
  с `Qt::QueuedConnection` или `IoRuntime::post`. Qt-объекты IO-узлов создаются в IO-потоке (в `IoTask::start`).
- **T5.** Данные между потоками — неизменяемые `Value` (`shared_ptr<const T>`) или перемещаемые сообщения.
  Разделяемого изменяемого состояния нет, кроме перечисленного в T1.
- **T6.** Остановка: сначала сервер перестаёт принимать клиентов, затем останавливается планировщик
  (`on_stop` всех узлов, отмена `IoTask`), затем IO-поток, затем Python (`Py_Finalize` не вызывать,
  если есть живые потоки Python — завершить воркер заранее).
- **T7.** Любое исключение, вылетевшее из обработчика узла, перехватывается на границе вызова в
  планировщике и превращается в ошибку узла (`ctx.error(what())`); планировщик продолжает работать.

**Отличие от Rust (X-04, X-47).** Реальное время на ядре PREEMPT_RT (`hy::sys`, `rt.hpp`). `hyd run|serve --rt MODE`
(также `HYD_RT`): `auto` (по умолчанию) — включено, если ядро PREEMPT_RT (`/sys/kernel/realtime` = `1`, иначе
`PREEMPT_RT` в `uname -v`: в основной ветке ядра с 6.12 файла нет); `on` — на любом ядре; `off` — никогда.
Включено — значит: поток планировщика в `SCHED_FIFO | SCHED_RESET_ON_FORK` с приоритетом `--rt-prio N`
(1..98, по умолчанию 49 — ниже потоков прерываний ядра RT (50), от которых зависит IO устройств; `--rt-prio`
без `--rt` и `HYD_RT` означает `on`), по `--rt-cpu N` — привязка к ядру процессора (например, отделённому
`isolcpus`), стек планировщика заранее тронут на 256 КБ; память процесса заперта
`mlockall(MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT)` (страницы — по мере касания: стеки потоков не
заполняются целиком), `malloc` glibc не отдаёт ядру освобождённое до 64 МБ, блоки от 8 МБ — через `mmap`
(`--mlock` / `--no-mlock` — независимо от режима; при конечном `RLIMIT_MEMLOCK` не у root память не
запирается вовсе — иначе позже стали бы отказывать выделения). Потоки, которые запускает сам планировщик
(Python, устройства), из-за `RESET_ON_FORK` получают обычную политику; потоки IO, Qt, наблюдатель библиотек
запускаются до него и тоже обычные. Замки, которые поток планировщика делит с потоками обычного приоритета
(inbox, очереди `QtIoRuntime` и `Mailbox`, исходящая очередь сервера), — `hy::sys::PiMutex` с наследованием
приоритета (`PTHREAD_PRIO_INHERIT`; условная переменная `PiCondition` на `CLOCK_MONOTONIC`): держатель
замка обычного приоритета дорабатывает под приоритетом планировщика. Отказ системы (нет `RLIMIT_RTPRIO` /
`CAP_SYS_NICE`, мал `RLIMIT_MEMLOCK`) — предупреждение с подсказкой, не отказ: движок работает с обычным
приоритетом. Итог — строка журнала `realtime: …` (`serve` — всегда, `run` — при отказе и в `--stats`).
Служба `.deb` даёт `LimitRTPRIO=98`, `LimitMEMLOCK=infinity` и `HYD_RT=auto` в `/etc/default/hydridae`.

### 2.1. IoRuntime — граница движка и Qt

Движок не знает про Qt. Узлы с IO получают абстракцию:

```cpp
namespace hy {
// Задача ввода-вывода узла. start() и stop() вызываются в IO-потоке; деструктор — тоже там.
class IoTask {
 public:
  virtual ~IoTask() = default;
  virtual void start(NodeSender out) = 0;   // создать сокеты/таймеры, начать читать
  virtual void stop() = 0;                  // идемпотентно; после stop() out.send() ничего не делает
};

class IoRuntime {
 public:
  virtual ~IoRuntime() = default;
  // Передаёт задачу IO-потоку. Возвращает handle отмены, потокобезопасный.
  virtual IoHandle run(std::unique_ptr<IoTask> task) = 0;
  virtual void post(std::move_only_function<void()> fn) = 0;   // в IO-поток
};
}
```

- `Ctx::spawn(std::unique_ptr<IoTask>)` отдаёт задачу `IoRuntime` и запоминает `IoHandle`; при удалении
  или пересоздании узла движок вызывает `IoHandle::cancel()` (ставит `stop()` в очередь IO-потока).
  Это аналог `tokio::AbortHandle`.
- `hy::io_runtime` (Qt) реализует `QtIoRuntime`; для тестов — `ManualIoRuntime` (выполняет задачи на
  вызывающем потоке по команде теста) и `NullIoRuntime` (ошибка «engine has no async runtime»,
  как в Rust, `ctx.spawn` возвращает `false`).
- Узлы, которым Qt не нужен (подпроцессы, `libmodbus`, `libgpiod`), используют `std::jthread` и
  `NodeSender` напрямую; `IoRuntime` им не нужен.

## 3. Модули

Размещение (Q-F, владелец 2026-11-30): корень нового репозитория `hydridae-neo` — только C++, без каталога `cpp/`. Rust-оракул остаётся в прежнем репозитории на коммите `485399e` ([09 §1](09-roadmap.md)); пути ниже даны относительно корня.
Namespace — `hy`; цели CMake — `hy::<имя>`.

```
CMakeLists.txt  CMakePresets.json  cmake/  Makefile (обёртка над пресетами)
src/<модуль>/include/hy/<модуль>/*.hpp   src/<модуль>/*.cpp   src/<модуль>/tests/*.cpp
third_party/            # вендорные заголовки, закреплены хэшами (nlohmann/json, Catch2, pocketfft…)
python/hydridae/        # SDK: перенесён из Rust-репозитория без изменений (D6)
libs/ examples/ docs/ firmware/   # перенесены из Rust-репозитория без изменений (firmware/ — решение M0-01)
tests/conformance/      # золотые трассы и корпус патчей (см. 08)
```

| Цель CMake | Аналог в Rust | Qt | Зависимости | Содержание |
|---|---|---|---|---|
| `hy::sys` | — | нет | — | `Subprocess` (posix_spawn + пайпы), `FileWatcher` (опрос 1 с), `DynLib` (dlopen), пути, окружение |
| `hy::core` | `hy-core` | нет | `sys`, nlohmann/json (только разбор) | `Symbol`, `Value`, `PortType`, `Policy`, `Ports`, `NodeDoc`, `Graph`, `Patch` (чтение/запись, миграции), текст бокса, подпатчи (`Subst`, `encapsulate`) |
| `hy::expr` | `hy-expr` | нет | — | лексер, парсер, компилятор формул в замыкания |
| `hy::engine` | `hy-engine` | нет | `core` | `Scheduler`, `Engine`, `Node`, `Ctx`, `Registry`, `Library` manager, `testing::Harness`, метрики |
| `hy::protocol` | `hy-protocol` | нет | `core` | типы сообщений, кодек postcard, `Snapshot::diff/apply` |
| `hy::hub` | `hy-server/hub.rs` | нет | `engine`, `protocol` | `Hub`: клиенты, замок редактора, undo/redo, области, подписки, потоки значений |
| `hy::client` | `hy-editor/session.rs` | нет | `protocol` | `Session` (зеркало состояния), абстрактный `Transport` |
| `hy::nodes_std` | `hy-nodes-std` | нет | `engine`, `expr`, pocketfft, libjpeg-turbo | все стандартные узлы категорий io, time, math, flow, store, array, structure, ui, bus |
| `hy::esp32` | — | нет | `core`, nlohmann/json | прошивка узла `esp32`: карта платы, конфигурация (JSON), двоичный протокол, генератор проекта PlatformIO (07 §4.2); его модель — и для конструктора в редакторе |
| `hy::io_runtime` | tokio | Core | `engine` | `QtIoRuntime` + вспомогательный `QtTask` |
| `hy::server` | `hy-server/lib.rs` | Core, Network, WebSockets | `hub`, `io_runtime` | `QWebSocketServer`, очередь отправки с приоритетами |
| `hy::client_qt` | `hy-editor/net.rs` | Core, WebSockets | `client` | `QWebSocket`-транспорт |
| `hy::python` | `hy-python` | нет | `engine`, pybind11, CPython 3.14 | узел `py`, библиотеки `.py`, конвертеры значений |
| `hy::plugin_api` | `hy-plugin-api` | нет | `engine`, `sys` | `hy_plugin.h` (C), загрузчик, C++ SDK (`hy/plugin_sdk.hpp`) |
| `hy::io_serial/osc/net/scpi` | `hy-io-*` | Core, Network, SerialPort, WebSockets | `io_runtime`, `nodes_std` | узлы устройств (см. 07) |
| `hy::io_esp32` | — | Core, SerialPort | `esp32`, `io_runtime`, `nodes_std` | узел `esp32`: порт и процесс PlatformIO в IO-потоке (07 §4.2) |
| `hy::io_midi` | `hy-io-midi` | нет | RtMidi | |
| `hy::io_mqtt` | `hy-io-mqtt` | нет | libmosquitto | |
| `hy::io_ble` | `hy-io-ble` | Core, Bluetooth | `io_runtime` | BLE-сканирование, `ow18b` |
| `hy::io_modbus` | `hy-io-modbus` | нет | libmodbus | |
| `hy::io_gpio` | `hy-io-gpio` | нет | libgpiod ≥ 2 | |
| `hy::io_sigrok` | `hy-io-sigrok` | нет | `sys` | подпроцесс `sigrok-cli` |
| `hy::cv` | `hy-cv` | нет | `sys`, libjpeg-turbo, libpng, OpenCV | `camera`, `cv.*`, `image.*`, `video` |
| `hy-editor` (исполняемый) | `hy-editor` | Widgets, Gui, Core | `client_qt`, `client` | редактор |
| `hyd` (исполняемый) | `hyd` | Core (опц.) | всё выше по флагам | демон и CLI |
| `hy-plugin-example` | `hy-plugin-example` | нет | `plugin_api` | пример плагина на C++ |

Правила зависимостей (**ДОЛЖНЫ** выполняться, CI проверяет):

- Зависимости идут вниз по таблице; циклов нет; `hy::core`, `expr`, `engine`, `protocol`, `hub`, `client`,
  `nodes_std`, `python`, `plugin_api`, `cv`, `io_midi/mqtt/modbus/gpio/sigrok` **не линкуются с Qt**.
- Сборка с `-DHY_QT=OFF` даёт `hyd` с командами `run/check/fmt/list-nodes/docs/libs` и без `serve`
  и Qt-устройств. Эта конфигурация — обязательное задание CI.
- Устройства включаются CMake-опциями, как cargo-фичи `hyd`: `HY_WITH_BLE`, `_MIDI`, `_SIGROK`, `_OSC`,
  `_SERIAL`, `_MQTT`, `_NET`, `_SCPI`, `_MODBUS`, `_GPIO`, `_CV`, `_PYTHON`, `_PLUGINS`; по умолчанию
  включены все, у которых найдены зависимости (`find_package` с `QUIET`, понятное сообщение
  «отключено: нет libdbus»).

## 4. Qt: что используем

Минимум — **Qt 6.8 LTS** (поддержка до 2029-10); целевая — текущая LTS; CI собирает на 6.8 и на новейшей
LTS (на конец ноября 2026 — 6.12). См. [Qt Releases](https://doc.qt.io/qt-6/qt-releases.html) и
[сообщение о выходе Qt 6.12](https://www.phoronix.com/news/qt-6.12-lts-released).

| Модуль Qt | Лицензия | Где |
|---|---|---|
| Core, Gui, Widgets | LGPL | редактор; Core — в IO |
| Network, WebSockets | LGPL | сервер, клиент, `http.*`, `ws.client`, `osc.*`, `scpi` (TCP) |
| SerialPort | LGPL | `serial` |
| Bluetooth | LGPL | `ble.scan`, `ow18b` |
| Test | LGPL | тесты редактора |
| **Не используем**: MQTT, Charts, Graphs, Data Visualization, HTTP Server | GPLv3/коммерческая | см. таблицу ниже |

Согласно официальному списку модулей [Qt Modules](https://doc.qt.io/Qt-6/qtmodules.html), Qt MQTT и Qt Charts
отнесены к дополнениям под коммерческой лицензией или GPLv3; Qt HTTP Server там же числится как
технологическое превью. Лицензию Qt Serial Bus проверить по
[Qt Licensing](https://doc.qt.io/qt-6/licensing.html) перед использованием — в спецификации он не нужен
(Modbus через `libmodbus`). Правило: **любой новый модуль Qt проверяется по таблице лицензий до
добавления в `find_package`**; CI-скрипт `scripts/check_qt_modules.py` падает, если в `CMakeLists`
встретился модуль не из белого списка.

Что даёт Qt вместо Rust-крейтов: `QWebSocketServer/QWebSocket` ← tokio-tungstenite; `QSerialPort` ← serialport;
`QUdpSocket` + свой OSC-кодек ← rosc; `QNetworkAccessManager` ← ureq; `QLowEnergyController` ← btleplug;
`QPainter` ← iced `canvas`; `QMainWindow/QDockWidget/QMenuBar` ← `pane_grid` и самодельное меню.

## 5. Сторонние библиотеки

| Назначение | Выбор | Лицензия | Подключение | Замена |
|---|---|---|---|---|
| JSON (только разбор) | nlohmann/json 3.x | MIT | вендор | simdjson |
| Тесты ядра | Catch2 v3 | BSL-1.0 | вендор/FetchContent | doctest |
| Тесты GUI | QtTest | LGPL | Qt | — |
| FFT | pocketfft (C++ header-only) | BSD-3 | вендор | KissFFT |
| JPEG | libjpeg-turbo (TurboJPEG API) | BSD/IJG | система | stb_image_write |
| PNG | libpng | libpng | система | lodepng |
| Python | CPython 3.14 + pybind11 ≥ 3.0 | PSF / BSD | система + FetchContent | — |
| MIDI | RtMidi | MIT-подобная | система/вендор | прямой ALSA seq |
| MQTT | libmosquitto (клиент) | EPL-2.0/EDL-1.0 | система | Eclipse Paho C |
| Modbus | libmodbus | LGPL-2.1+ | система | свой RTU/TCP-кодек |
| GPIO | libgpiod ≥ 2.0 | LGPL-2.1+ | система | ioctl chardev v2 напрямую |
| mDNS | Avahi (client) | LGPL-2.1+ | система | минимальный RFC 6762 на `QUdpSocket` |
| Логический анализатор | `sigrok-cli` (подпроцесс) | GPL, **не линкуется** | рантайм | — |
| Камеры | `gst-launch-1.0` (подпроцесс) | LGPL, не линкуется | рантайм | GStreamer API + appsink |
| CV | OpenCV ≥ 4.6 (обязательно, Q-E) | Apache-2.0 | система | — |
| TOML (`hylib.toml`) | toml++ | MIT | вендор | свой разбор подмножества |
| Формат строк | `std::format` | — | C++20 | — |

Принцип выбора: библиотека должна быть в Debian/Raspberry Pi OS, иметь лицензию, допускающую
распространение под MIT/Apache-2.0/LGPL, и не требовать FFI-обёрток. Версии вендорных заголовков
закрепляются в `third_party/VERSIONS.md` вместе с хэшем.

## 6. Владение, ошибки, память

**Значения.** `Value` неизменяем и копируется за O(1): тяжёлые типы лежат в `std::shared_ptr<const T>`.
Изменение — «копирование при записи» через `make_mut(shared_ptr<const T>&)`: если `use_count() == 1`, изменить на
месте (с `const_cast`, спрятанным в этом одном хелпере), иначе скопировать. Указатели и ссылки на внутренности
`Value` не переживают вызова обработчика.

**Узлы.** `std::unique_ptr<Node>` принадлежит `Slot` в `Engine`. Никто, кроме `Engine`, не хранит `Node*`.
Асинхронные задачи узла хранят `NodeSender` (id + generation + weak-ссылка на inbox), а не `Node*`.

**Ошибки.**
- Возврат ошибки — `std::expected<T, std::string>` (фабрики узлов, разбор патча, загрузка библиотек).
- Исключения допустимы для ошибок программиста и `std::bad_alloc`; **ни одно исключение не покидает**:
  обработчик узла, колбэк Qt, колбэк C-библиотеки, функцию, экспортируемую плагином, поток. На каждой такой
  границе стоит `try { … } catch (...) { … }`; в планировщике это даёт `ctx.error()`.
- Ошибка узла — `ctx.error(msg)` (статус на узле), а не исключение, и не `assert`.
- `HY_ASSERT(cond)` — для инвариантов; в Release превращается в лог + ошибку узла, а не в `abort`,
  кроме инвариантов планировщика (там `abort` с дампом состояния).

**Запрещено:** `new`/`delete` вручную, `std::shared_ptr` для владения узлом, `static` изменяемое состояние
(кроме интернера `Symbol` и реестра `Value`-типов), `std::thread::detach`, `QObject` с родителем из другого
потока, `reinterpret_cast` вне FFI-слоя `plugin_api`/`python`.

**Числа.** Все преобразования `double → int64` — через явную функцию `to_i64_saturating` с поведением
Rust-оператора `as` (NaN → 0, насыщение на границах): иначе в C++ это неопределённое поведение. Это важно
для `to_i64_lossy`, индексов `array.get` и счётчиков.

## 7. Сборка

```bash
cmake --preset dev && cmake --build --preset dev && ctest --preset dev    # make check делает это же
```

Пресеты: `dev` (Debug, ASan+UBSan), `tsan`, `release` (`-O2 -g`), `rpi` (aarch64, нативная сборка на Pi или
кросс-тулчейн), `core-only` (`HY_QT=OFF`), `coverage`.

- Стандарт: `CMAKE_CXX_STANDARD 23`, расширения выключены. Предупреждения: `-Wall -Wextra -Wpedantic
  -Wconversion -Wshadow -Werror` (для вендорного кода — `SYSTEM`).
- `make check` (обёртка): `clang-format --dry-run -Werror`, сборка `dev`, `ctest`, затем `core-only`. Обязателен перед коммитом.
- Установка: `cmake --install` кладёт `hyd`, `hy-editor`, `python/hydridae`, `libs/`, `docs/` в префикс; пакеты `.deb`
  через CPack — этап M11.
- Пакет сервера (X-14, сделан раньше M11 по просьбе владельца, 2026-12-05): `cmake/HyPackaging.cmake` + `packaging/deb/`.
  На Pi: `cmake --preset rpi -DHY_PACKAGE_VERSION=…`, `cmake --build build/rpi --target hyd`, `cd build/rpi && cpack`
  → `hydridae_<версия>_arm64.deb` (зависимости — `dpkg-shlibdeps`). В пакете: `/usr/bin/hyd`, `hydridae.service`
  (включается и стартует при установке), `/etc/default/hydridae` (conffile), обёртка `/usr/lib/hydridae/hyd-service`.
  Служба по умолчанию работает от `root`; `HYD_USER=<имя>` в `/etc/default/hydridae` — от другого пользователя
  (обёртка сбрасывает права через `setpriv` с его группами и `HOME`). Слушает `0.0.0.0:7477`, корень патчей
  `/var/lib/hydridae`; токен делает `postinst` в `/etc/hydridae/token` (только root), `HYD_TOKEN_FILE=` — без токена;
  `HYD_TRUST="loopback 192.168.1.0/24"` — откуда входят без токена (X-44; пусто — токен нужен всем).
  Python в пакете для trixie нет (там Python 3.13, нужен 3.14).
- Генерация справки: `make docs` = `hyd docs --out docs/nodes.md --patches examples/help`; CI проверяет, что
  результат не меняет git-дерево (так узел без справки ловится сразу).

## 8. Стиль кода

- `clang-format` (форматирование в стиле Qt: база LLVM, 100 колонок, `IndentWidth: 4`, фигурные скобки функций и классов на отдельной строке (имена — по `.clang-tidy`, не Qt)), `clang-tidy` (`bugprone-*`,
  `performance-*`, `modernize-*`, `cppcoreguidelines-*` без шума: список в `.clang-tidy`).
- Типы `PascalCase`, функции и переменные `snake_case`, поля с суффиксом `_`, константы `kConstant`, макросы
  `HY_…`. Заголовки `.hpp`, реализации `.cpp`; публичные заголовки модуля — `include/hy/<модуль>/`.
- Имена публичных функций повторяют Rust-версию (`apply_graph`, `schedule_at`, `local_path`, `visible_id`,
  `take_ui_updates`…): это нормативно — по ним ищут соответствие при ревью.
- Один тип узла — одна функция `register_*` и один `NodeDoc`; у каждого узла стандартной библиотеки есть
  описание, документация портов, пример (help-патч) и тест — требование `CLAUDE.md` сохраняется.
- Комментарии — только там, где «почему» неочевидно; документация модулей — в `docs/`.

## 9. CI

Задания (все **ДОЛЖНЫ** быть зелёными для слияния):

1. `build-dev` (ASan+UBSan) + `ctest`.
2. `build-tsan` + подмножество `ctest -L concurrency` (планировщик, hub, сервер, python-воркер, плагины).
3. `core-only`: сборка без Qt и без устройств, `ctest -L core`.
4. `format-tidy`: clang-format и clang-tidy на изменённых файлах.
5. `conformance`: прогон золотых трасс против оракула ([08](08-testing-conformance.md)).
6. `docs-in-sync`: `hyd docs` не меняет дерево; генерируемая справка совпадает с эталонной.
7. `aarch64`: нативная сборка и `ctest` на Raspberry Pi (ночная; для PR — кросс-сборка без запуска).
8. `qt-modules`: проверка белого списка модулей Qt.

Реализация: `bitbucket-pipelines.yml` (Bitbucket Pipelines) и `scripts/ci/`. Ночное задание 7 — `custom`-конвейер `aarch64-nightly` на самохостном раннере `linux.arm64`; расписание и раннер настраиваются в Bitbucket, не в файле.

## 10. Нефункциональные требования

Целевые значения; baseline снимается на M0 бенчмарками на Rust-оракуле, затем «не хуже оракула»:

| Показатель | Цель |
|---|---|
| Джиттер `metro 1` без нагрузки (Linux, обычный приоритет) | p99 ≤ 1 мс, max ≤ 5 мс; с `--rt-prio` p99 ≤ 200 мкс (`hy-bench metro-jitter --rt-prio N`) |
| Пропускная способность каскада | ≥ 5·10⁶ доставок/с на одном ядре (цепочка `+ 1`) |
| Каскад из 10 000 узлов | ≤ 10 мс |
| Задержка «ползунок → индикатор» по localhost | ≤ 50 мс p95 |
| Редактор: панорама и масштаб, 500 узлов | ≥ 60 кадров/с на ноутбуке, ≥ 20 на Raspberry Pi 5 |
| `hyd serve` на Raspberry Pi 4: простой патч, один клиент | ≤ 15 % одного ядра, ≤ 80 МБ RSS |
| Память на узел (без состояния узла) | ≤ 512 байт |
| Старт `hyd run examples/hello.hyp` | ≤ 100 мс (без Python) |

# 07. Python, плагины, устройства, камеры

Эталон: `rust:crates/hy-python`, `rust:crates/hy-plugin-api`, `rust:crates/hy-io-*`, `rust:crates/hy-cv`, ADR-0005, 0006, 0007, 0010, 0011, `docs/devices/*.md`.

Разделы: 1 Python · 2 плагины (C ABI) · 3 общие правила узлов устройств · 4 устройства по одному · 5 sigrok · 6 камеры, `video`, CV · 7 тестирование без железа.

## 1. Python (`hy::python`, цель `HY_WITH_PYTHON`)

### 1.1. Встраивание

- CPython 3.14 (минимальная и целевая, в том числе free-threaded; Q-H); обёртка — **pybind11 ≥ 3.0** (`pybind11/embed.h`). Интерпретатор создаётся лениво при первом обращении (`hy::python::init()`, идемпотентно, потокобезопасно) и **не финализируется** при выходе,
  пока живы Python-потоки (воркер останавливается заранее, T6).
- **SDK** — файл `python/hydridae/__init__.py` без изменений. CMake встраивает его в бинарник как строку (`file(READ)` → генерируемый `.cpp`); при старте SDK выполняется как модуль `hydridae` (`exec(compile(src, "hydridae/__init__.py", "exec"))` в новом
  `types.ModuleType`, затем `sys.modules["hydridae"] = module`), вызывается `module._install_stdout()` (печать внутри вызова узла уходит в консоль движка). `numpy` импортируется, если есть; иначе массивы приходят `hydridae.Array` (список с видом элементов) и уходят обратно массивами.
  Пересборка `hy::python` обязательна после правки SDK.
- Работа с интерпретатором — только под `py::gil_scoped_acquire`. На сборках с GIL синхронный вызов Python делит время с планировщиком (джиттер); на free-threaded CPython воркеры идут параллельно без изменения модели.

- **venv для пакетов узлов** (владелец, 2026-12-03): `hyd --python-venv DIR`, иначе `HYDRIDAE_VENV`, иначе активированный `VIRTUAL_ENV`. Перед запуском интерпретатора venv проверяется: есть `pyvenv.cfg`, `version` в нём совпадает с встроенным Python по major.minor, есть `lib/pythonX.Y/site-packages` (иначе с флагом — ошибка и выход с кодом 2, из переменной — предупреждение, venv не используется). При запуске его `site-packages` (с `.pth`) встаёт первым в `sys.path`, `sys.prefix` — venv; venv без `--system-site-packages` убирает из пути системные `site-packages`/`dist-packages` (в том числе пользовательские). Пакеты ставятся его `pip`: `python3 -m venv DIR; DIR/bin/pip install …`. Языковой сервер, который движок запускает для автодополнения редактора (X-34), берёт тот же venv.
- **Настройки движка** (X-35, владелец, 2026-12-04): `hyd` читает `$XDG_CONFIG_HOME/hydridae/hyd.json` (`$HYD_SETTINGS` — другой путь): `{"python_venv": "", "python_timeout_ms": 0, "lsp_command": "", "lib_dirs": []}`; битый файл — умолчания. `lib_dirs` — папки библиотек после `--lib` (или `./libs`) и `HYDRIDAE_LIB_PATH` для `run`, `serve`, `check`, `libs`, `list-nodes` (не для `trace` и `docs`: они воспроизводимы); читаются при старте — изменение действует со следующего, `SetEngineSettings` отвергает папку, которой нет (`… : not a folder`). Источник ниже всех: venv — флаг, `HYDRIDAE_VENV`, `VIRTUAL_ENV`, затем файл (venv из файла, не прошедший проверку, — предупреждение, не ошибка); таймаут — `--python-timeout`, затем файл; языковой сервер — `$HY_PYTHON_LSP`, затем файл, затем обычные кандидаты. Редактор меняет их через `SetEngineSettings` (04 §3), `hyd` переписывает файл.
- **Журнал `hyd serve`** (владелец, 2026-12-04): в stderr строки со временем `ЧЧ:ММ:СС`: файл настроек; встроенный Python и его версия; venv (откуда, `site-packages`) или почему он не используется; таймаут; при старте интерпретатора — `sys.prefix`, `sys.path`, версия NumPy или её отсутствие; число типов узлов; каждый кандидат языкового сервера — найден ли и где, для сервера на jedi — есть ли jedi у этого Python, и какой будет использован; открытый патч; клиенты, вошедшие (редактор/зритель) и ушедшие; отказ в подключении с причиной; для каждого клиента — какой языковой сервер запущен (pid), какой не нашёлся или завершился до ответа (код выхода) и что следующий; изменение настроек.

### 1.2. Контракт «движок ⇄ SDK» (функции модуля `hydridae`, которые вызывает C++)

| Функция SDK | Вызов из C++ | Результат |
|---|---|---|
| `_create_inline(code, args, attrs)` | создание узла `py` | `(obj, [(имя, hot)…], required)` — объект и входы из сигнатуры `fire`; первый горячий, остальные холодные; `required` — число параметров без значений по умолчанию |
| `_create_class(cls, args, attrs)` | создание узла из библиотеки | `(obj, inlets, outlets_names, required)` |
| `_invoke(obj, method, args_tuple, inlet, time_s)` | каждый вызов | `(result, actions)`; `actions` — список кортежей `("emit", outlet, value)`, `("post", text)`, `("error", text)`, `("schedule", ms, token)`; исключения выходят наружу |
| `_load_library(path, module_name)` | загрузка `.py` | список классов с `_hy_meta` |
| `_format_exception(exc)` | ошибки | полный traceback строкой |
| `_install_stdout()` | старт | перехват `print` |
| `bang`, `Quantity`, `Waveform` | конвертеры | объекты-синглтоны/классы |

### 1.3. Узел `py` и библиотеки

- **`py [@out N] [@async]`**: код — атрибут `code` (список строк в патче или строка; по умолчанию `def fire(x):\n    return x\n`; **не** отображается в боксе и не подставляется `#N`); `@out` — число выходов `clamp(0, 32)`, по умолчанию 1; выходы названы `0…n−1`, тип `Any`;
  входы — по `fire`: порты `Any`; `@async` — вызовы в воркере. Атрибуты узла (кроме `code`) передаются в Python как словарь `attrs`, аргументы — как список `args`.
- **Вызовы**: `setup()` в `on_start` (без аргументов); `fire(*inputs)` при срабатывании (аргументы — слоты входов, незаданные — `None`; **хвостовые** незаданные сверх `required` отбрасываются); `on_timer(token)` (токен — `Int`); результат `fire` ≠ `None` и `n_out > 0` → `emit(0)`.
  Применение действий по порядку: `emit(o, v)` при `o < n_out` (иначе ошибка ``emit to outlet {o}, but the node has {n} (set @out)``), `post`, `error`, `schedule(ms, token)` → `schedule_in(millis(ms), token)`; затем возвращённое значение; если ошибок не было — `clear_error`.
  Исключение: `ctx.error(последняя строка traceback)` + `ctx.post(полный traceback)`.
- **`@async`**: вызов уходит в единственный поток `hy-python` (очередь заданий); ответ возвращается `NodeSender`'ом и обрабатывается в `on_async` как новый каскад. Результат синхронного режима — в том же каскаде и логическом времени.
- **Библиотеки узлов** (`.py` в путях `--lib`, на уровне каталога и **одного** уровня подкаталогов; файлы на `_` пропускаются): модуль `hylib_<stem>`, тип узла `<stem>.<name>` (`name` из `@hydridae.node`), категория — из `_hy_meta` (по умолчанию `python`), политика из мета.
  **Hot reload**: опрос mtime раз в секунду; изменённый файл перечитывается, типы перерегистрируются, узлы этих типов пересоздаются (`recreate_nodes`); ошибка загрузки — строка в журнал, прежние типы остаются.

### 1.4. Преобразование значений

| `Value` → Python | Python → `Value` |
|---|---|
| `Bang` → `hydridae.bang`; `Bool`; `Int`; `Float` | `None` → «ничего»; `bang` → `Bang`; **`bool` проверяется раньше `int`**; `int` в `int64`, иначе `float`; `float` |
| `Symbol`, `String` → `str` | `str` → **`Symbol`** (никогда `String`) |
| `List` → `list`; `Dict` → `dict[str, …]` | `list`/`tuple` → `List`; `dict` → `Dict` |
| `Quantity`/`Waveform` → `hydridae.Quantity(value, unit)` / `hydridae.Waveform(samples, dt, t0_ns, unit)` | обратно (samples — массив или список чисел, иначе ошибка) |
| `Array` → `numpy.ndarray` (`<f8 <f4 <i8 u1 ?`), без NumPy — `hydridae.Array` (подкласс `list` с `.kind`: `f64`/`f32`/`i64`/`u8`/`bool`; владелец, 2026-12-04) | `hydridae.Array` (и `hydridae.array(values, kind="f64")`) → `Array` своего вида (не число — ошибка ``an Array holds numbers``); проверяется раньше `list` — так массив и без NumPy уходит массивом, а не списком; `ndarray`: 1-D → `Array` (kind `f`: 8 байт → F64, 4 → F32; `i`/`u` → I64; `b` → Bool; `u1` → U8; прочее приводится к F64); 2-D/3-D `uint8` → `Image` (Gray8 / Bgr8) |
| `Image` → `ndarray` `H×W` или `H×W×C` (`uint8`/`<u2`/`<f4`), BGR как в OpenCV | `ndarray uint8` H×W(×3) → `Image` |
| `Bytes` → `bytes`; `Digital` → `bytes` (сырые сэмплы); `Timestamp` → `int` нс; `Error` → `str` | `bytes` → `Bytes` |

Точный набор ветвей `ndarray_to_value` — `rust:crates/hy-python/src/conv.rs`. **Отличие от Rust:** буферы `Array`/`Image` отдаются в NumPy **без копирования**: `py::array(dtype, shape, strides, ptr, base)`, где `base` — `py::capsule`, держащая копию `shared_ptr` (буфер живёт, пока жив массив),
флаг `writeable = False`; `ndarray → Value` копирует один раз (если массив C-непрерывный и владеет данными — допустимо «украсть»). Это закрывает H-705 и делает `cv2` по-настоящему zero-copy в сторону Python.

### 1.5. Сторожевой таймер (улучшение, закрывает H-406)

`--python-timeout MS` (по умолчанию 0 — выключен; рекомендуется 2000 для `serve`). Поток-сторож следит за синхронным вызовом на потоке планировщика; по истечении ставит `PyThreadState_SetAsyncExc(thread_id, hydridae.Timeout)` (исключение
`Timeout` — подкласс `BaseException`, определяется в SDK-обёртке C++ при старте). Узел получает ошибку ``python call exceeded N ms`` и **остаётся жить**. Предел: код, застрявший в C-расширении без возврата в интерпретатор, прервать нельзя — это документируется.

### 1.6. Тесты

Порт `rust:crates/hy-python/tests/python.rs`: инлайн-узел, `@out`, `emit/schedule/post`, `state`, `@async`, библиотека `libs/lab.py` (`lab.ema`, `lab.sine`, `lab.stats`), hot reload, исключения, конверсии (Quantity/Waveform/NumPy/Image), `numpy` недоступен. Без Python (`HY_WITH_PYTHON=OFF`) сборка проходит, узла `py` нет.

## 2. Плагины (`hy::plugin_api`, цель `HY_WITH_PLUGINS`)

**ABI v2 — новый контракт, v1 отброшен** (владелец, 2026-11-30; D7, X-17): Rust-плагины C++-движком не загружаются, Rust-движок не грузит v2, перекрёстных тестов нет. Состав v2 — **ADR-0014** (принят 2026-12-02, раскладка структур — там); ниже — сводка. Заголовок `include/hy/plugin/hy_plugin.h` — чистый C, `extern "C"`, без `#pragma pack`.

- **Версия** `HY_ABI_VERSION 2u`, без `struct_size`: любое изменение раскладки — новая версия. Проверка до остального (`hy_plugin_abi_version()`, затем поле описания); чужая — отказ ``the plugin uses plugin ABI version N, this engine uses 2: rebuild it against the same hy_plugin.h``.
- **Значения — бинарный `HyValue`** (тег = номер варианта `hy::Value`, объединение; списки, словари, массивы, waveform, digital без аннотаций, кадры, байты). Заимствованы на время вызова: в плагин — без копирования (указатели в буферы `Value`), из плагина — хост копирует до возврата `emit`. JSON остаётся только в описании портов из `create` (формат 02 §3).
- **`HyHost`** (на экземпляр): `emit`, `post`, `error`, `set_status`, `schedule(delay_ns, token)`/`cancel` (таймеры движка → `on_timer`) — только внутри вызова, на его потоке; `emit_async` — из любого потока между `on_start` и концом `destroy`.
- **`HyNodeType`**: `create(host, args[], attrs-dict, out)`, `on_start`, `on_input`, `on_timer`, `on_attr` (`true` — применено, иначе пересоздание), `save_state(sink, put)`/`load_state`, `destroy`; необязательные — `NULL`.
- **Память**: освобождает выделивший (`ports_json`/`error` — в `free_str` плагина). **Потоки**: вызовы в плагин — с потока планировщика, по одному на узел; свои потоки плагин останавливает в `destroy`. Исключение не пересекает границу: SDK ловит `catch (...)` → ошибка узла.
- **Состояние** (X-29, движок): `Node::save_state()`/`load_state(Ctx&, Value)`; при пересоздании узла того же типа (`set_args`, `set_attr`, `apply_graph`, `recreate_nodes`) состояние старого экземпляра переходит новому перед `on_start`. В `.hyp` не пишется.
- **Загрузчик** `hy::plugin::Host`: `dlopen(RTLD_NOW | RTLD_LOCAL)` через `hy::sys::DynLib`, политика `Any`, имя, занятое другим источником, пропускается с сообщением. **Выгрузка по счётчику** (фабрики и экземпляры держат библиотеку; `dlclose` после последнего). **Горячая перезагрузка** `reload_changed()` (раз в секунду, поток библиотек `hyd run/serve`): `Host` всегда грузит временную копию файла (файл можно перезаписывать на месте), проверка, замена фабрик, `recreate_nodes` с переносом состояния; ошибка — остаётся старая версия, ``plugin <path>: reload failed: …``. Плагин собирается `hy_add_plugin`: `-fno-gnu-unique` (иначе glibc не выгружает библиотеку), своя PIC-копия ядра `hy_plugin_core`, наружу видны только `hy_plugin_*`.
- **CLI**: `--plugin FILE` (повторяемо), `HYDRIDAE_PLUGINS=a.so:b.so`; `hyd libs` перечисляет плагины; без `HY_WITH_PLUGINS` флаг игнорируется с предупреждением.

**C++ SDK** (`hy/plugin_sdk.hpp`, заголовочная библиотека, зависит только от `hy_plugin.h` и `hy::core`):

```cpp
struct Double {
  static std::expected<std::pair<Double, hy::Ports>, std::string> create(std::span<const hy::Value>, const hy::Attrs&) {
    return {{Double{}, hy::Ports{}.hot("in", hy::PortType::Number, "").outlet("out", hy::PortType::Float, "")}};
  }
  void on_input(hy::plugin::Host& host, std::size_t inlet, const hy::Value& v) { if (auto x = v.as_f64()) host.emit(0, *x * 2.0); }
};
HY_EXPORT_PLUGIN("mine", "0.1.0", (Double, "mine.double", "mine", "Doubles a number", ""))
```

Необязательные методы (`on_start`, `on_timer`, `on_attr`, `save_state`, `load_state`) SDK находит сам. `Host::async_emitter()` — копируемый объект для других потоков. Пример — цель `hy_plugin_example` (`example.scale`, `example.ticker` с потоком, `example.panics`, `example.metro` на таймерах хоста, `example.accum` с состоянием, `example.stats` по массивам). **Приёмка:** (1) C++-движок грузит пример и проходит порт `rust:crates/hy-plugin-api/tests/plugin.rs` (без перекрёстных проверок Rust ⇄ C++); (2) исключение в плагине не роняет движок; (3) несовпадение версии (в том числе плагин на ABI v1) — отказ с сообщением; (4) массив и кадр проходят границу в обе стороны; (5) таймеры, `on_attr`, перенос состояния; (6) перезагрузка изменённого `.so` пересоздаёт узлы с их состоянием, старая библиотека выгружается.

## 3. Общие правила узлов устройств (ADR-0006)

1. Каждый вид — своя цель CMake и опция (`HY_WITH_*`); без зависимости узлов нет, остальное работает; в `hyd list-nodes`/справке такие узлы не появляются, а `hyd check` патча с ними сообщает ``unknown node type `ow18b` ``.
2. Обработчик узла не блокирует: IO — в `IoTask` (Qt, IO-поток) или собственном `std::jthread`, данные — `NodeSender` → `on_async`; результат всегда возвращается событием.
3. **Статус**: `ctx.set_status("connected")`, `listening on :9000`… (виден в редакторе и окне Devices) и/или отдельный выход (`connected`/`disconnected`/`error`); ошибки — `ctx.error`; переподключение — внутри узла (интервал по умолчанию 2 с).
4. Операции на машине разработчика ничего не открывают сами: тесты не трогают реальные устройства и камеры (раздел 7).
5. Пароли — только из окружения (`HYD_MQTT_PASSWORD`).
6. Узлы устройств регистрируются в категориях: `device` (ble, gpio, modbus, ow18b, scpi, serial, sigrok), `midi`, `net` (в том числе `osc.*`, с 2026-12-03 — владелец), `cv` — именно эти категории читает окно Devices.

## 4. Устройства

Синтаксис, порты и описания — `docs/nodes.md` (нормативно). Ниже — реализация и то, чего в справке нет.

| Узел | Реализация в C++ | Что важно |
|---|---|---|
| `serial <path> [baud=115200] [@framing line\|slip\|cobs\|raw] [@eol "\r\n"]`, `serial.ports` | `QSerialPort` в IO-потоке; `QSerialPortInfo::availablePorts()` | Фрейминг — чистая библиотека (`framing.hpp`), портируется 1:1 из `rust:crates/hy-io-serial/src/framing.rs` вместе с тестами: **SLIP** (RFC 1055: `END=0xC0`, `ESC=0xDB`, `ESC_END=0xDC`, `ESC_ESC=0xDD`), **COBS** (кадры разделены `0x00`, `cobs_encode/decode`), `line` (по `\n`, `\r` отбрасывается), `raw` (всё, что пришло). Вход: текст (+`@eol`), `Bytes`, список байтов. Выход: `String` (line) или `Bytes` (прочее), статус `open/closed/error`, повторное открытие через 2 с. Неизвестный framing — ошибка создания ``unknown framing `x` `` |
| `osc.recv <port> [@bind 0.0.0.0]`, `osc.send <host> <port>` | `QUdpSocket`, собственный кодек OSC (`firmware/esp32/HydridaeLink/src/OscMessage.cpp` — готовая реализация на C++, можно переиспользовать) | Сообщение — `List` `[/адрес аргументы…]` (адрес — `Symbol`); бандлы раскрываются; тайм-теги будущего момента ставят доставку на логическое время (`schedule`); типы: `i`→`Int`, `h`→`Int`, `f/d`→`Float`, `s`→`Symbol`, `b`→`Bytes`, `T/F`→`Bool`, `c`→`Symbol`, `N`→`Bang`, `I`→`+inf`, `t`→`Int(sec<<32 \| frac)`, массивы `[ ]`→`List`; обратно: `Int` → `i` (или `h`, если не помещается в `int32`), `Float` → `f`, `Quantity` → `f`, `Bool` → `T/F`, `Symbol/String` → `s`, `Bytes` → `b`, `Bang` → `N`, `List` → массив. Имя хоста `osc.send` резолвится один раз; правый вход `host:port` меняет цель |
| `midiin [port]`, `midiout [port]`, `midiparse`, `midi.ports` | **RtMidi** (колбэк во внешнем потоке → `NodeSender`) | Порт выбирается подстрокой имени (аргумент или `@port`; символ на входе переключает); `midiin` выдаёт сырые сообщения списком байтов; `midiout` принимает байты или `note p v [ch]`, `off p [v] [ch]`, `cc n v [ch]`, `pgm n [ch]`, `bend v [ch]` (кодировщик с проверкой диапазонов 0–127 / −8192..8191, ошибки как в тестах `encode_messages`); `midiparse` делит сообщения по видам, realtime-сообщения (clock/start/stop) — на правые выходы. Порядок и тексты — `rust:crates/hy-io-midi/src/lib.rs` |
| `mqtt.sub <topic> [@broker host:port] [@qos] [@user]`, `mqtt.pub <topic> [@retain] [@qos] [@broker]` | libmosquitto (внутренний поток `mosquitto_loop_start`) → `NodeSender`; соединение на узел | Брокер по умолчанию `localhost:1883`; маски `+`/`#`; пароль — `HYD_MQTT_PASSWORD`. **Декодирование полезной нагрузки**: валидный JSON целиком → `from_json` (строки внутри → `Symbol`; число `5` → `Int`); иначе валидный UTF-8 → `String`; иначе `Bytes`. **Кодирование**: `Symbol/String` — текст как есть; `Bytes` — как есть; `Bang` — пусто; `Quantity` — `to_string` числа (`{}` Display); прочее — JSON (`to_json`, нелёгкие типы → ошибка). `mqtt.sub`: выдача — сначала топик (выход 1), затем значение (выход 0); статус — выход 2 и `set_status` (`connecting`, `connected`, `error: …`; ошибка статуса начинается с `error` → `ctx.error`) |
| `http.request <url> [@method GET] [@timeout 10]` | `QNetworkAccessManager` (в IO-потоке) | `Bang` — запрос по текущему URL; символ — сменить URL и запросить; иное значение — тело (POST, если не задан `@method`); выход: тело (JSON → значения, иначе `String`) и код статуса (правый выход) |
| `http.server <port> [@bind 0.0.0.0]` | собственный минимальный HTTP/1.1 на `QTcpServer` | POST/PUT: тело → выход (с путём и методом); GET: ответ — последнее значение, поданное на вход (JSON). Без `QtHttpServer` (лицензия) |
| `ws.client <ws://…>` | `QWebSocket` | вход (текст, JSON, байты) уходит, принятое (JSON → значения) выдаётся; переподключение |
| `mdns.browse <type>`, `mdns.advertise <type> <name> <port> [k=v…]` | **Avahi** (`avahi-client` + `AvahiThreadedPoll`) либо минимальный RFC 6762 на `QUdpSocket` (мультикаст `224.0.0.251:5353`) | `browse` выдаёт `{name, host, port, addresses, txt}` при появлении и имя при исчезновении; `advertise` — объявление службы (для ESP32: `_hydridae._udp`) |
| `scpi <tcp:host[:5025] \| usbtmc:/dev/usbtmcN> [@timeout 2000]` | TCP — `QTcpSocket`; USBTMC — `open/read/write` на `/dev/usbtmcN` в потоке | Строгий порядок команд; команды — текст; запрос (оканчивается `?`) → ответ (число, список чисел или текст), сам запрос — на правый выход; `*IDN?` ответ — в статус. VXI-11 — нет |
| `modbus <tcp:host[:port] \| rtu:/dev/ttyUSB0[:baud]> [unit=1] [@timeout 1000]` | **libmodbus** в потоке узла (запрос-ответ последовательно) | Запросы-значения: `read holding\|input <addr> [count] [u16\|i16\|u32\|i32\|f32]`, `read coils\|discrete <addr> [count]`, `write <addr> <value…>`, `coil <addr> <0\|1>`; слова u32/i32/f32 — старшее слово первым; выход — результат и метка запроса |
| `gpio.in/out/lines` | **libgpiod ≥ 2.0** (потоки чтения событий) | `gpio.in <chip> <offset\|name> [@bias pull-up\|pull-down\|disabled] [@debounce ms]`: уровень при старте и по каждому фронту; `gpio.out <chip> <line> [initial]`; `gpio.lines` — список `{chip, offset, name, used, consumer}`. На ПК проверяется только перечисление линий |
| `ble.scan [seconds=5]`, `ow18b [@address] [@name BDM] [@autoconnect 0]` | `QLowEnergyController`/`QBluetoothDeviceDiscoveryAgent` (BlueZ) | см. ниже |

### 4.1. `ow18b` (OWON OW18B / OW18E / B35T+ / B41T+)

Подключение: сканировать до 15 с, взять первое устройство с именем `BDM*` (или по `@address`/`@name`), подписаться на уведомления характеристики `0000fff4-0000-1000-8000-00805f9b34fb`; при обрыве — переподключение (если не `@autoconnect 0`).
Пакет — 6 байт, три слова little-endian (`docs/devices/ow18b.md`):

| Слово | Биты | Смысл |
|---|---|---|
| 0 | 0..2 | число знаков после запятой |
| 0 | 3..5 | масштаб: 1 n, 2 µ, 3 m, 4 —, 5 k, 6 M |
| 0 | 6..9 | функция: 0 V DC, 1 V AC, 2 A DC, 3 A AC, 4 Ω, 5 F, 6 Hz, 7 %, 8 °C, 9 °F, 10 диод, 11 прозвонка, 12 hFE, 13 NCV |
| 1 | — | флаги HOLD/REL/AUTO (не расшифрованы: выдаются сырым числом `flags`) |
| 2 | 15 / 0..14 | знак / значение; `0x7fff` — перегрузка (OL) |

Контрольный пакет `22 f1 04 00 9f 11` = **45.11 Ω**. Выходы: `Quantity` в единицах СИ (значение, домноженное на масштаб, подпись — Ω/V/A/F/Hz/…), словарь деталей (режим, текст дисплея, перегрузка, `flags`) и статус соединения. Тесты — на известных пакетах; **на приборе не проверялось** (как в Rust-версии).

### 4.2. `esp32` — плата с прошивкой из патча (X-40)

`esp32 [port]`: ESP32 на последовательном порту (USB) с прошивкой, которую делает сам патч. Конфигурация — JSON в скрытом атрибуте `code` (как код `py`): модуль (ESP32-WROOM-32 — на любой плате с ним, будь то DevKit или своя; цель PlatformIO `esp32dev`), скорость линии (921600 по умолчанию), назначение выводов, шины I2C с датчиками. Без `code` — GPIO 2 (светодиод на большинстве плат) как выход. **Порты узла = сконфигурированные порты платы**, в порядке конфигурации: входы узла — выходы платы, выходы узла — её входы и поля датчиков (`<имя>.<поле>`).

| Режим | Порт | Значение в патче | На проводе |
|---|---|---|---|
| `in` (pull none/up/down, `invert`, `debounce` мс) | выход, `Int` | 0/1 при изменении (антидребезг на плате) | 0/1 |
| `out` (`invert`, `initial`) | вход, `Int` | 0/1 | 0/1 |
| `adc` (`rate` Гц, `units` norm/raw/volts) | выход | 0…1, сырое 0…4095 или вольты (`analogReadMilliVolts`) с частотой `rate` | отсчёт или мВ |
| `pwm` (`freq`, `bits` 1…16, `initial`) | вход | скважность 0…1 | отсчёт LEDC |
| `dac` (GPIO 25/26) | вход | 0…1 = 0…3,3 В | 0…255 |
| `touch` (`rate`) | выход, `Int` | показание `touchRead` (меньше — касание) | отсчёт |
| `servo` (`initial`) | вход | угол 0…180° | импульс 500…2500 мкс (LEDC 50 Гц, 16 бит) |

Выводы проверяются по таблице модуля (`board.cpp`, все 38 контактов WROOM-32): GPIO 1/3 — связь с движком (UART0), 6–11 — флеш, не предлагаются; 34–39 — только вход без подтяжки; ADC2 работает (Wi-Fi в прошивке нет); strapping-выводы (0, 2, 5, 12, 15) — предупреждение. Шины I2C: до двух (`Wire`, `Wire1`), SDA/SCL, частота; датчики со своими драйверами без внешних библиотек (сборка офлайн): **BH1750** (`lux`), **SHT31** (`temperature`, `humidity`; периодический режим 10 Гц, CRC Sensirion), **MPU-6050** (`ax ay az` в g, `gx gy gz` в °/с), **BMP180** (0x77; `temperature` °C, `pressure` гПа, `raw` — отсчёт АЦП давления до компенсации, в 19-битной шкале oss 3 при любой частоте; калибровка из EEPROM при инициализации; oversampling — самый точный, что укладывается в период: oss 3 до ~38 Гц, oss 0 на 200 Гц, ~185 отсчётов/с; температура раз в секунду, давление между её замерами компенсируется по последней; измерение без блокировки цикла, `sensor_read` возвращает −1 «ещё не готово»). Шина I2C — индекс `Wire`/`Wire1` по порядку I2C-шин, степперы между ними не считаются. Неотвечающий датчик — сообщение `TEXT` не чаще раза в 5 с и повторная инициализация.

**Степперы** (шина `kind: "stepper"`, до восьми; X-42): драйвер STEP/DIR (A4988, DRV8825, TMC2208…). Выводы `step`, `dir` (выходы), необязательные `en` (`en_high` — активный уровень, по умолчанию низкий; `enabled` — состояние при загрузке) и `home` — концевик (вход; `home_pull` none/up/down, по умолчанию up — замыкание на GND; `home_low` — замкнутый читается низким), `dir_invert`; `speed` — предельная скорость, шаг/с (≤ 10 000), `accel` — ускорение, шаг/с² (0 — без разгона), `rate` — частота отчётов о положении. Порты `<имя>.target` (вход: абсолютное положение в шагах, на проводе int32 в дополнительном коде), `.speed` (вход, шаг/с), `.enable` (вход, только с `en`), `.zero` (вход, любое значение: здесь становится 0; не повторяется плате при переподключении), `.position` (выход, `Int`, при изменении, не чаще `rate`), `.home` (выход, `Int` 0/1, только с `home`; на плате — обычный цифровой вход с антидребезгом 5 мс). Шаги делает таймер `esp_timer` с периодом 50 мкс (задача, не прерывание): трапеция скорости (`hylink::motion_tick` — торможение заранее, чтобы встать ровно на цель; при смене цели на ходу — торможение, разворот), импульс STEP 2 мкс, после смены DIR пауза 1 мкс. Концевик: при движении вниз (к меньшим положениям) замкнутый `home` останавливает мотор и делает положение 0 (поиск дома — `target` с большим отрицательным числом). Пока драйвер выключен (`enable` 0), шагов нет и положение не меняется.

**Протокол** (`hy/esp32/wire.hpp` ⇄ `firmware/esp32/hyserial/hylink.h`): кадр — `COBS(тип, тело…, CRC-8)` + `0x00`; CRC-8 полином 0x07. Значения — `{канал u8, varint LEB128}`, несколько каналов в одном кадре; датчики — `{канал, f32 LE}`. Движок → плата: `HELLO` (0x01, перед ним `0x00`, повторяется раз в секунду до ответа), `SET` (0x02). Плата → движок: `INFO` (0x81: версия протокола, хэш конфигурации FNV-1a, число каналов; при загрузке — с `0x00` впереди, обрывающим мусор загрузчика ROM — и на `HELLO`, за ним все входы), `VALUES` (0x82: цифровые — по изменению, аналоговые — с частотой), `FLOATS` (0x83), `TEXT` (0x84). Испорченные кадры (CRC, длина > 512) отбрасываются. Если хэш платы не равен хэшу конфигурации узла — ошибка узла «the board runs another firmware: flash it», значения не идут ни туда, ни обратно. Значения, поданные до готовности платы, запоминаются и уходят ей по `INFO`. При открытии порта DTR и RTS сбрасываются (схема автосброса DevKit-подобных плат).

**Обрыв связи и перезагрузка платы** (X-45, владелец 2026-12-06; протокол версии 2 — прошивки версии 1 узел считает чужими и просит перешить). (1) **Проверка связи**: пока плата готова, движок шлёт `PING` (0x03) раз в 0,5 с, плата отвечает `PONG` (0x85); ни одного кадра от платы 2 с при открытом порте — статус и ошибка узла `silent: no answer for 2 s`, снова `HELLO` раз в секунду до ответа (плата той версии, что на `PING` не отвечает, не пингуется). Выход узла `link` (`Int`, после выходов платы): 0/1 при смене — 0, пока порт открывается или плата молчит, 1, когда она готова. (2) **Безопасное состояние на плате**: `"failsafe"` в конфигурации (мс, по умолчанию 2000, 1000…60000, 0 — выключено). Плата, слышавшая движок, после стольких мс без единого кадра от него один раз вызывает сгенерированную `hy_failsafe()`: выходы — в `safe` вывода (необязательное поле у `out`/`pwm`/`dac`/`servo`; нет — `initial`), степперы тормозят с их ускорением (`stepper_halt`: цель — где остановится) и, если есть `en`, после остановки выключаются; в журнал — `no word from the engine: failsafe`. Любой кадр от движка снимает это состояние; узел, снова услышав плату, повторяет ей последние значения (и `enable`, и цели). (3) **Перезагрузка**: `INFO` несёт `boot` (случайное число этой загрузки, `esp_random`) и `reset` (причина `esp_reset_reason`: 1 power on, 2 reset pin, 3 software, 4 crash, 5 watchdog, 6 deep sleep, 7 brownout, 0 unknown). Если плата с нашей прошивкой отвечает с другим `boot`, чем при прошлой готовности, — это перезагрузка: строка `esp32: the board restarted (<причина>): stepper positions start from 0` в журнал, выход `reset` (`Symbol`: `power_on`, `reset_pin`, `crash`, `watchdog`, `brownout`…), а **цели степперов (`target`) больше не повторяются** — положение после перезагрузки 0, нужен новый поиск нуля; остальные выходы повторяются, как прежде. Тот же `boot` (порт переоткрыт, плата молчала) — повторяется всё.

**Сборка и заливка**: проект PlatformIO генерируется в `$XDG_CACHE_HOME/hydridae/esp32/<плата>-<хэш>/` (`platformio.ini`, `src/main.cpp` — таблицы каналов и `hy_set`, `src/hylink.h` — рантайм, встроенный в движок при сборке); неизменённые файлы не переписываются, повторная сборка той же конфигурации ничего не компилирует. `pio`: `$HYD_PIO`, затем `<python venv движка>/bin/pio`, затем `pio`/`platformio` в `PATH`, затем `~/.platformio/penv/bin/pio`. Узел принимает от редактора (`on_ui`, через `WidgetInput`: в `Instance` флаг `ui` — узел без виджета, но с `on_ui`/`ui_state`) символы `build`, `flash`, `cancel`; `flash` — `pio run -t upload --upload-port <port>`: порт закрывается, когда PlatformIO переходит к заливке, и открывается снова через 0,8 с после её конца. `ui_state` — словарь `phase` (idle/building/flashing/done/failed), `progress` (проценты `Writing at … (N %)` esptool, −1 — неизвестно), `log` (последние 300 строк вывода), `board` (absent/open/ready/other), `status`, `hash`, `pio`.

Тесты без платы: кодек и рантайм платы (`hylink.h` компилируется на хосте) друг против друга, генерация проекта (`hy_esp32_tests`); узел через пару pty `socat`, тест играет плату (`hy_io_esp32_tests`); конструктор против узла-заглушки (`hy_editor_widgets_firmware`). Сгенерированная прошивка собирается PlatformIO (espressif32, Arduino); BMP180 — против примера из даташита, движение степпера — на хосте (`motion_tick`). **На плате не проверялось.**

## 5. sigrok / DSLogic (`hy::io_sigrok`)

Остаётся **подпроцессом** `sigrok-cli` (`HY_SIGROK_CLI` переопределяет путь): libsigrok — GPL и привязала бы весь бинарник; нет FFI и заголовков. Через `hy::sys::Subprocess` в потоке узла (захват не блокирует планировщик), результат — `NodeSender`.

Инспектору (`ListChoices`, X-30) `sigrok.capture` предлагает варианты атрибутов: `@driver` и `@decoder` — разделы «Supported hardware drivers» и «Supported protocol decoders» вывода `sigrok-cli --list-supported` (спрашивается один раз за процесс, не дольше 3 с; без `sigrok-cli` — demo, fx2lafw, dreamsourcelab-dslogic и i2c, spi, uart, can, onewire_link), `@samplerate` (10k … 400m), `@samples`, `@channels` (D0 … D0–D15), `@trigger` (`D0=r|f|e|1|0`), `@timeout`.

`sigrok.capture [@driver demo] [@conn …] [@channels D0,D1] [@samplerate 1m] [@samples 10000] [@trigger D0=r] [@config k=v:k=v] [@decoder i2c:scl=D0:sda=D1] [@annotations …] [@timeout 30]` по `Bang`:
1. `sigrok-cli -d <driver>[:conn=<conn>] [-C ch,ch] --config samplerate=<rate>[:cfg…] --samples N [-t trigger] -o <tmp>/hy-sigrok-<pid>-<n>.sr`.
2. `sigrok-cli -i <file> --show` → разбор: `Samplerate:` (Гц), `Logic unitsize:` (байт на сэмпл), строки `- имя: logic` (каналы).
3. `sigrok-cli -i <file> -O binary` → `data` (`Digital.data`, `unit_size` из шага 2; 2 байта для 16 каналов DSLogic Plus).
4. С `@decoder`: `sigrok-cli -i <file> -P <decoder> --protocol-decoder-samplenum [-A <annotations>]`; строки `start-end decoder-N: text` → `Annotation{start, end, decoder, row=decoder, text}` (`decoder` — до последнего `-`).
5. Временный файл удаляется; тайм-аут — ошибка ``capture timed out after … (trigger not met?)``. Ненулевой код выхода → `stderr`; код 0 с пустым stdout и stderr → тоже ошибка.
Выходы: `Digital` (с аннотациями), строки декодера. `sigrok.scan` — `sigrok-cli --scan` → список устройств. Прошивки DSLogic — `docs/devices/dslogic.md`. **На приборе не проверялось.** Потоковый режим — вне объёма (ADR-0006).

## 6. Камеры, `video`, обработка изображений (`hy::cv`)

### 6.1. Источник кадров `FrameSource`

Интерфейс `FrameSource { start(); stop(); latest() }`; реализация по умолчанию — **`gst-launch-1.0` подпроцессом** (ADR-0007; `HY_GST_LAUNCH` переопределяет путь), как в Rust-версии:
`<источник> ! videorate drop-only=true ! videoconvert ! videoscale ! video/x-raw,format=BGR,width=W,height=H,framerate=F/1 ! fdsink fd=1 sync=false`; из stdout читается ровно `W·H·3` байт на кадр.
Источник по `@source`: `test` (`videotestsrc`, `@pattern`), `/dev/videoN` (`v4l2src`), `rtsp://…` (`rtspsrc latency=0 ! decodebin`), `libcamera` (`libcamerasrc`, Pi Camera), либо свой `@pipeline`. `@width @height @fps` — по умолчанию 640×480@15.
Читающий поток хранит **только последний кадр** и будит узел, если тот ещё не забрал предыдущий (медленная обработка = пропуск кадров, не растущая задержка). Процесс перезапускается через 2 с при выходе. Вход `camera`: `start`/`stop`.
*Отличие от Rust (МОЖЕТ, позже):* реализация `FrameSource` на GStreamer API (`gst_parse_launch` + `appsink`) в процессе — меньше задержка и без форка; интерфейс не меняется.

### 6.2. `Image` и обработка

- `Image` (раздел 02 §2): `Bgr8` из `camera`; операции работают с «упакованным» кадром `Frame{w,h,ch,data}` — `Bgr8` (3 канала) или `Gray8` (1); входные `Rgb8/Rgba8/Gray16/F32` приводятся (`Rgb→Bgr` перестановкой, `Gray16` — старший байт, `F32` — масштабированием в 8 бит).
- `cv.gray cv.resize <w> [h=0] cv.crop [x y w h] cv.threshold [level=128] [@invert] cv.blur [radius=2] cv.edges cv.diff cv.stats cv.draw [@color red] [@thickness 2]`, `image.save`, `image.record` — **поведение по `docs/nodes.md`**; числовые определения:
  `gray`/`luma` — целочисленно `(299·R + 587·G + 114·B + 500) / 1000` (округление к ближайшему, `uint8`); `threshold` — на серой копии `255` где `luma ≥ level` (при `@invert` наоборот); `blur` — **разделяемый ящичный фильтр** радиуса `r` (окно `[i−r, i+r]`, усечённое у краёв, среднее с целочисленным делением, сначала по строкам, затем по столбцам; `r = 0` — копия);
  `edges` — на серой копии модуль градиента Собеля `min(√(gx²+gy²), 255)` (усечение к `uint8`), внутренние пикселы `[1, w−2]×[1, h−2]`, края 0, кадр меньше 3×3 — нули; `diff` — на серых копиях `|a − b|` с **прошлым** кадром того же размера (первый кадр — нули),
  `motion = Σ(diff)/(N·255)` (0..1); `to_rgb` для `video` — при ширине больше `@width` кадр сначала уменьшается до `(max_w, max(h·max_w/w, 1))`, серый кадр дублируется в три канала;
  `stats` — яркость (средняя `luma` 0..255) и `{mean, min, max}` по каналам BGR в ROI (правый вход `x y w h`), `draw` — прямоугольники (список), цвета `red green blue yellow white`.
  Каждый узел — своя рабочая нить; пока она занята, новые кадры заменяют ожидающий (побеждает новейший).
- **Отличие от Rust:** операции реализуются через OpenCV (обязательная зависимость `hy::cv`, Q-E; `cv::Mat` поверх буфера `Image` без копирования), добавляются узлы морфологии/контуров/детекции (`cv.morph`, `cv.contours`, …).
  **Набор `cv.*` (решение владельца, 2026-11-30):** типовые этапы конвейера — цвет и геометрия, фильтры, морфология, пороги и края, контуры и признаки, фон и движение, рисование и статистика; порядка 40–60 узлов (оценка), задаются таблицей операций, а не вручную; состав — ADR-0013 в начале M10. Всё, чего нет в наборе, делает узел `py` с `cv2`/numpy (ADR-0007): кадр приходит как `ndarray` BGR; `cv2` не зависимость сборки — пользователь ставит `pip install opencv-python-headless`. Отдельного редактора конвейеров нет. *МОЖЕТ, позже:* узел `cv.chain` — цепочка операций в одной нити без промежуточных сообщений (для высокой частоты кадров).
  **Допуск:** результаты базовых операций отличаются от оракула (Rust) не более чем на 1 уровень яркости на пиксель (тест на эталонных изображениях).
- `image.save <path> [@every s]`: JPEG/PNG по расширению (libjpeg-turbo/libpng); в пути `{n}` — счётчик, `{t}` — время в мс; выход — путь. `image.record <dir> [@every 10]` — кадр каждые `@every` секунд в `<dir>/frame-NNNNNN.jpg`. Запись в файл — в рабочей нити.

### 6.3. Виджет `video`

`video [@width 640] [@quality 70]` (`hy::cv`, регистрируется как виджет): вход `Image` (иначе ошибка ``expected an image, got T``); кодирует **последний** кадр в JPEG в своей нити (пока кодировщик занят — ожидающий кадр заменяется новым), уменьшая до `@width`.
`ui_state` = `Dict{ "jpeg": Bytes, "w": Int (ширина исходного кадра), "h": Int }` (до первого кадра — нет состояния). `on_ui` принимает прямоугольник `[x y w h]` в пикселях исходного кадра (`Rect::from_value`: список из четырёх чисел), обрезает по кадру и выдаёт список из четырёх `Int` на выход 0.
**Отличие от Rust (X-16):** `on_ui` принимает ещё `Dict{"view": [x y w h]}` — видимая область в пикселях исходного кадра (по умолчанию весь кадр): узел кодирует JPEG этой области, уменьшая до `@width`, и возвращает её в `ui_state["view"]`; и `Dict{"probe": [x y]}` — узел кладёт в `ui_state["probe"]` значение `Dict{"x", "y", "px": List}` с пикселем последнего кадра (`B G R` или `Y`; вне кадра ключа нет) и ничего не выдаёт на выход 0. Ключи `view` и `probe` в `ui_state` необязательны; клиент, который шлёт только `[x y w h]`, работает без изменений. Частоты обмена — в [06 §7](06-editor.md).
Клиент декодирует JPEG и рисует с сохранением пропорций; обновление ≤ 30 Гц ([04 §7–8](04-protocol-server.md): класс `video` — низший приоритет).

## 7. Тестирование без железа (обязательно)

| Узлы | Приём |
|---|---|
| `serial` | пара PTY от `socat`; нет `socat` — тест пропускается (`SKIP`) |
| `osc` | UDP на localhost |
| `midi` | ALSA «Midi Through»; нет — пропуск; кодировщик/парсер — юнит-тесты |
| `mqtt` | `mosquitto` из PATH на свободном порту либо встроенный минимальный брокер теста; нет — пропуск |
| `http/ws/mdns` | локальные серверы теста; mDNS — на loopback, нет мультикаста — пропуск |
| `scpi`, `modbus` | поддельный прибор на TCP в тесте (мини-сервер из `rust:crates/hy-io-{scpi,modbus}/tests/fake.rs`) |
| `gpio` | только перечисление линий (если `/dev/gpiochip*` есть) |
| `ow18b` | известные пакеты на декодер (без BLE) |
| `sigrok` | драйвер `demo`; нет `sigrok-cli` — пропуск |
| `camera` | **только** `videotestsrc`; **ни один тест не открывает реальные камеры машины разработчика**; нет `gst-launch-1.0` — пропуск |
| `py` | интерпретатор из системы; нет NumPy — тесты без него |
| плагины | C++-пример `libhy_plugin_example.so` (ABI v2) |

Пропущенный тест должен писать в вывод причину (`SKIP: socat not found`), чтобы CI не «зеленел» молча; в CI-образе нужные программы установлены, и отдельное задание проверяет, что число пропусков равно нулю. Реализация (M9-01): `tests/support/hy_test_skip.hpp` — `HY_SKIP(reason)`, `HY_REQUIRE_PROGRAM(var, "socat")` (Catch2 `SKIP`, код 4 = `SKIP_RETURN_CODE`); проверка — `scripts/ci/no_skips.sh` (шаг задания 1 `build-dev`); исключение — MIDI-тест через «Midi Through» (нужен модуль ядра `snd-seq-dummy`, в CI-контейнере его нет; владелец, 2026-12-03). Qt-тесты устройств не метятся `concurrency` (системный Qt без TSan даёт ложные гонки в `postEvent`); условия ожидания, читающие состояние движка, — через `testing::wait_for` (проверка на потоке теста), не `run_until`. Общие помощники устройств — `hy/engine/devices.hpp` (`reconnect_interval` 2 с, `report_status`, `secret_from_env`), Qt-задача — `hy::io::QtTask` (`reconnect_later`); узлы модуля регистрирует `register_nodes(Registry&)` из `hy/io_<x>/nodes.hpp`, `hyd` подключает каждый собранный модуль (`src/hyd/devices.cpp`).

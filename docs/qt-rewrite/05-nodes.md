# 05. Стандартные узлы: `hy::nodes_std`

Эталон: `docs/nodes.md` (порты, описания, синтаксис — **нормативны**, сверяются тестом `docs-in-sync`) и исходники
`rust:crates/hy-nodes-std/src/*.rs` + тесты `crates/hy-nodes-std/tests/*.rs`. Эта глава добавляет то, чего в справке не видно:
порядок эмиссии, числовые тонкости, тексты ошибок, форматы состояния виджетов, грамматику `expr`.

Разделы: 1 правила для всех узлов · 2 карта узлов по файлам · 3 общие хелперы · 4 нормативные подробности по группам ·
5 виджеты: состояние и ввод · 6 `expr` и `formula` · 7 справка и тесты.

## 1. Правила для всех узлов

1. Тип, синтаксис аргументов (`NodeDoc.args`), алиасы, категория, описание, имена/типы/«горячесть» портов — **побуквенно** из `docs/nodes.md`
   (`hyd docs` на C++ должен дать файл без diff).
2. Порядок эмиссии: «справа налево» — узлы с несколькими выходами вызывают `emit` для старших индексов раньше (`trigger`, `unpack`, `array.stats`, `formula`, `minmax`,
   `Choice`: сначала `item`, затем `index`).
3. Арифметика — всегда `double`, результат `Float` (`7 / 2 = 3.5`, `1 / 0 = inf`, `0/0 = NaN`, без ошибки). Использовать `std::fmin`, `std::fmax`, `std::fmod`, `std::pow` — у них те же
   семантики NaN и знака, что у `f64::min/max/%/powf` в Rust. `std::min/max` не использовать.
4. Ошибка ввода — `ctx.error("…")` и **возврат без эмиссии**; следующий корректный ввод очищает ошибку (`clear_error()`, где так сделано в эталоне).
5. Атрибуты оформления (`size`, `label`, `unit`, `decimals`, `color`, `orient`, `persist`) принимаются в `on_attr` как `true` — смена не пересоздаёт узел.
6. Узел не хранит `Node*`/`Ctx*` дольше колбэка; таймеры — только через `ctx.schedule_*`.

## 2. Карта: файл Rust → файл C++ → узлы (136 типов, 14 категорий)

| Файл | Узлы |
|---|---|
| `io.rs` | `print`, `bang` (`b`), `loadbang` |
| `time.rs` | `metro`, `delay` (`del`) |
| `store.rs` | `float` (`f`), `int` (`i`) |
| `math.rs` | `+ - * / % pow min max == != < > <= >= && \|\|` |
| `dsp.rs` | `scale`, `clip`, `mean`, `rms`, `std`, `median`, `minmax`, `ema`, `pid`, `line`, `random`, `deriv`, `integ` |
| `expr.rs` | `expr`, `formula` |
| `flow.rs` | `trigger` (`t`), `route`, `select` (`sel`), `gate` (`switch`), `pack`, `unpack`, `change`, `counter`, `get`, `join` |
| `bus.rs` | `send` (`s`), `receive` (`r`), `value` (`v`) |
| `control.rs` | `iter`, `for`, `uzi`, `while`, `case` |
| `bin.rs` | `pack.bin`, `unpack.bin` |
| `structure.rs` | `inlet`, `outlet`, `p`, `clone` (поведение — в движке, [03 §10](03-engine.md)) |
| `array.rs` | `array.len/get/slice/resample/fft/stats/integ/deriv/peaks/tolist/from`, `waveform`, `collect`, `ring` |
| `ui.rs` | `button toggle number slider knob textedit menu radio display led gauge bar table logic chart plot xy histogram textlog` (+ `video` из `hy::cv`) |
| устройства, камеры, Python | категории `device`, `midi`, `osc`, `net`, `cv`, `python` — главы [07](07-python-plugins-devices.md) |

Регистрация: `hy::nodes_std::register(Registry&)` вызывает `register_io`, `register_time`, `register_math`, `register_flow`, `register_bus`, `register_control`, `register_structure`,
`register_store`, `register_ui`, `register_expr`, `register_dsp`, `register_array`, `register_bin` в этом порядке (порядок влияет только на перекрытие имён; перекрытий нет).

## 3. Общие хелперы (`signal.rs`)

`Data = Scalar(f64) | Samples(vector<double>, optional<Meta{t0, dt, unit}>)`.

- `samples(v)`: `Array` → значения как `double` (без `Meta`); `Waveform` → значения + `Meta`; **непустой** `List`, все элементы числа → значения; иначе `nullopt`.
- `to_value(samples, meta)`: с `meta` → `Waveform` (`Array::F64`), без → `Array::F64`.
- `map_numeric(v, f)`: скаляр → `Float(f(x))`; массив/waveform/список — поэлементно, `Meta` сохраняется.
- `broadcast(operands, f)`: скаляры растягиваются; все массивы одной длины, иначе ошибка `array lengths differ: {n} and {m}`; `Meta` берётся у первого waveform-операнда;
  для нулевой длины `f` вызывается один раз на нулях, чтобы узнать число выходов.

## 4. Нормативные подробности

### 4.1. `io`, `time`, `store`

- `print [prefix]`: политика `Any`; на каждый вход `ctx.post("{prefix}: {to_string(value)}")`, префикс по умолчанию `print`, **значение — по `Display`** (раздел 02 §3.1: строка в кавычках, `bang`, `1.0`, `[1.0 2.0]`).
  Печать в `hyd run` — именно эта строка.
- `loadbang`: `bang` в `on_start` и на любой вход. `bang`: любой вход → `Bang`.
- `metro <ms> [@autostart]`: входы `on/off` (горячий), `interval` (холодный `Number`). Управление: `Bang`, символ `start`, ненулевое число — старт; `stop`, `0` — стоп; другое — ошибка
  ``expected bang, start, stop or a number, got `x` ``. **Старт**: отменить таймер, сразу `emit(Bang)`, `next = now + period`, `schedule_at(next)`. **Тик**: `emit(Bang)`; `next += period`; пока `next ≤ now` — `next += period`
  (пропуск пропущенных тиков, без дрейфа); `schedule_at(next)`. Период не меньше **100 мкс**. Интервал по умолчанию 1000 мс. `@autostart` стартует в `on_start`; смена `autostart` применяется на месте.
- `delay <ms>`: `Bang` — перезапуск таймера (`schedule_in(time)`), `stop` — отмена, число — установить время и перезапустить; правый вход — время. По таймеру `emit(Bang)`.
- `float`/`int [initial=0]`: начальное значение — число (иначе ошибка создания ``initial value must be a number, got `x` ``); слева `Bang` — выдать, число — сохранить и выдать; справа (`set`, `Number`) — сохранить без выдачи.
  `float` хранит `as_f64` → `Float`, `int` — `to_i64_lossy` → `Int`; нечисло — ``expected a number, got `x` ``.
- `csv.write [path] [@sep ,] [@header a,b,c]` (владелец, 2026-12-12; в Rust нет): пишет строки в CSV-файл на машине движка, парный к `csv.read` (тот читает; владелец, 2026-12-12: `csv` переименован в `csv.read`, без алиаса). Список — одна строка (массив внутри — его значения ячейками); dict — строка в столбцах `@header`, без него — ключей первого dict; список списков, список dict и dict столбцов (то, что `csv.read` даёт `@as rows/records/dict`) — много строк. **Файл только дописывается**: узел, созданный заново (правка бокса, перезапуск), продолжает файл, а не стирает; заголовок пишется, только если файл новый или пустой; стирает `clear`. Каждое сообщение сразу на диске (`flush`): обрыв питания не теряет записанного. `open path` — другой файл, `close` — отпустить; папка создаётся. Числа — `fmt_display` (без экспоненты, целые без `.0`), `bool` — 1/0, ячейка с разделителем, кавычкой, переводом строки или пробелом по краю — в кавычках (RFC 4180). Выходов нет; статус — «N rows → имя». Запись — на потоке планировщика, как чтение у `csv.read`. В инспекторе «…» у пути — диалог сохранения на машине движка (вкладки This computer нет)

### 4.2. `math`

Левый вход горячий, правый холодный; аргумент — начальный правый операнд (по умолчанию 0; нечисло — ошибка создания ``operand must be a number, got `x` ``). Левый вход: `Bang` — пересчитать; `List` из двух чисел — оба
операнда и пересчёт; число — левый операнд и пересчёт. Сравнения и `&& ||` выдают `Bool`, остальные `Float`. Правый вход не-число — ошибка ``right operand must be a number, got `x` ``; левый — ``left operand must be a number, got `x` ``;
список не из двух чисел — ``expected two numbers, got `x` ``. `&&`/`||` — `a != 0 && b != 0` / `||`. Результат `ctx.clear_error()` + `emit(0)`.

### 4.3. `dsp`

- `scale in-lo in-hi out-lo out-hi [@clip]` (умолчания `0 1 0 1`): `t = (in-hi == in-lo) ? 0 : (x − in-lo)/(in-hi − in-lo)`; при `@clip` — `t ∈ [0,1]`; результат `out-lo + t·(out-hi − out-lo)`. Работает через `map_numeric` (массивы, waveform).
  Холодные входы `in-lo…out-hi` меняют параметры (нечисло — ``parameter must be a number, got `x` ``). `clip lo hi`: `max(x, lo)` затем `min(·, hi)`.
- Оконные `mean rms std median minmax [N=10]`: окно `N ≥ 1` (аргумент усекается `max(1.0)` → `int64`); правый вход меняет `N` (лишнее вытесняется); `clear`/`reset` очищают; не-число — ``expected a number, got `x` ``.
  `mean = Σ/len`; `rms = √(Σx²/len)`; `std = √(Σ(x−mean)²/len)` (**совокупное, деление на `len`**); `median` — сортировка `total_cmp`, нечётная длина — середина, чётная — полусумма двух средних;
  `minmax` — эмиссия сначала `max` (выход 1), затем `min` (выход 0). Выдаётся после **каждого** входа, даже если окно ещё не заполнено.
- `ema [alpha=0.1]`: `y = (первый x) | y + α(x − y)`, `α` зажимается в `[0,1]`; `clear`/`reset` забывают.
- `pid kp [ki] [kd] [@min] [@max]`: входы `measurement` (горячий), `setpoint`, `kp`, `ki`, `kd` (холодные). `reset` обнуляет интеграл и память. Расчёт на значении измерения `x`: `error = setpoint − x`; если есть прошлое:
  `dt = секунды(now) − секунды(t_prev)`, `derivative = dt > 0 ? (error − prev_error)/dt : 0`, иначе `dt = 0, derivative = 0`; `candidate = integral + error·dt`; `raw = kp·error + ki·candidate + kd·derivative`;
  `out = clamp(raw, min?, max?)`; **интеграл обновляется, только если `out == raw`** (anti-windup). Секунды берутся как `Time::as_millis_f64()/1000`.
- `line [initial=0] [grain-ms=20]`: ввод `target time-ms` (список из двух) или число (прыжок, время 0); `stop` — остановка; правый вход — шаг (≥ 1 мс). На вводе: отменить таймер, `from = value`, `target`, `start = now`, `duration`, затем «тик»:
  `elapsed = now − start`; если `elapsed ≥ duration` — `value = target`, таймер снять; иначе `value = from + (target − from)·elapsed/duration`, `schedule_in(grain)`; `emit(value)`.
- `random [lo=0] [hi=1] [@int]`: **генератор xorshift64\***: `x ^= x >> 12; x ^= x << 25; x ^= x >> 27; state = x; u = double((x · 0x2545F4914F6CDD1D) >> 11) / 2⁵³` (64-битное беззнаковое умножение с обёрткой). Результат `lo + u·(hi − lo)`;
  `@int` → `Int(floor(…))`. Начальное состояние — `|время в нс| | 1` (недетерминировано); сообщение `seed N` (список `seed N`) ставит состояние `max(|N|, 1)` — **для золотых трасс всегда сидировать**.
  Входы `lo`, `hi` — холодные. Любой вход слева (кроме `seed`) выдаёт число.
- `deriv`/`integ`: по логическому времени в секундах. Первый ввод: `deriv` → `0`, `integ` → текущая сумма (0). Далее `deriv = dt > 0 ? (x − prev)/dt : 0`; `integ` — трапеции: `sum += (x + prev)/2·dt`. `reset`/`clear` — забыть.

### 4.4. `flow`

- `trigger <b|f|i|s|l|a|const>…` (по умолчанию `b b`): политика `Any`. Выходы выдаются справа налево. Преобразования берут `first` = первый элемент списка (пустой список — `Bang`) или само значение:
  `b` → `Bang`; `f` → `Float(first.as_f64)` либо ошибка ``cannot convert `v` to float``; `i` → `Int(first.to_i64_lossy)` либо ``cannot convert `v` to int``; `s` → `Symbol` (символ как есть, иное — `to_string`);
  `l` → список как есть, `Bang` → пустой список, иное — список из одного элемента; `a` → значение; константа (любой другой аргумент) → она сама. При ошибке одного выхода — `ctx.error` и **выход из узла**; уже выданное остаётся.
  Типы выходов: `b`→Bang, `f`→Float, `i`→Int, `s`→Symbol, `l`→List, остальное Any.
- `route <key>…`: `Bang`/не-список: `head = value`, `rest = Bang`; список: `head = items[0]`, `rest = rest_of(items[1..])`. Первый совпавший по `loose_eq` ключ → `emit(i, rest)`, иначе `emit(n, value)` (исходное значение). Порты: `in` + по выходу на ключ (имя `to_string(key)`) + `else`.
- `select <value>…`: совпадение `loose_eq` → `emit(i, Bang)`, иначе `emit(n, value)`.
- `gate [outlets=1] [initial=0]` (`switch`): вход 0 — `control` (холодный): `open = clamp(to_i64_lossy, 0, outlets)`, нечисло — ``gate control must be a number, got `x` ``; вход 1 — `data` (горячий): если `open > 0` → `emit(open−1, value)`.
  Выходы названы `1…n`.
- `pack [initial…]` (по умолчанию `0 0`): на `on_start` начальные значения кладутся в слоты; левый вход горячий — `Bang` на нём выдаёт список текущих слотов, значение — кладёт в слот 0 и выдаёт; правые холодные. Пустой слот читается как `Int(0)`.
- `unpack [placeholder…]` (по умолчанию 2 выхода): список → элементы по выходам **справа налево**, лишние отбрасываются; не-список → `emit(0, value)`.
- `change [initial]`: пропускает значение, только если оно **не `loose_eq`** предыдущему (первое — всегда, если не задан `initial`).
- `counter [min=0] [max]`: `max < min` → ошибка создания `max must be >= min`. `Bang` → `emit(0, next)`; `next += 1` (с обёрткой int64); если `max` задан и `next > max` → `next = min` и `emit(1, Bang)`
  (порядок: сначала число, потом wrap). `reset` → `next = min`. Правый вход — установить `next` (`to_i64_lossy`). Иное на левый — ``expected bang or reset, got `x` ``.
- `get <key|index>`: dict → ключ `Symbol(to_string(key))`; list → `key.as_i64()` (отрицательный — с конца); найдено → `emit(0, v)`, иначе `emit(1, исходный value)`. Правый вход меняет ключ.
- `join [sep]`: список → элементы (`String` — как есть, иное — `to_string`) через `sep` (по умолчанию пробел) → `Symbol`; не-список — его текст.

### 4.5. `bus`, `control`

- `send [name]` (`s`): вход 0 → `ctx.send_bus(name, v)`; вход 1 — имя (`Symbol`/`String` как текст, иное — `to_string`). Имени нет — ошибка `no bus name: give one as an argument or on the right inlet`.
  `receive [name]` (`r`): единственный вход — холодный `name`; `ctx.listen(name)` в `on_start`; `on_named` → `emit(0, v)`; имя на входе переключает шину (снять старую, подписаться на новую).
  `value <name>` (`v`): имя обязательно (``a variable name is expected``); `Bang` — `emit(0, var(name) или Int(0))`; иное — `set_var` без выдачи.
- `iter`: политика `Any`; на каждый вход: для каждого элемента `emit(1, Int(index))`, затем `emit(0, item)`; в конце `emit(2, Bang)`. Элементы: список — как есть; массив — `Float`; `Bang` — пусто; прочее — один элемент.
- `for [start=0] [end=9] [step=1]`: на `Bang`/значение слева запуск; правые входы `start/end/step` сохраняют значения. Если все три `Int` — выдаёт `Int`, иначе `Float`. `step == 0` — ошибка `step must not be 0`; не числа — `start, end and step must be numbers`.
  Цикл: `i = start; пока (step>0 && i≤end) || (step<0 && i≥end)`: счётчик итераций `> 1 000 000` → ошибка ``more than 1000000 iterations: check start, end, step`` и выход из цикла; `emit(0, i)`; `i = start + step·steps` (от начала — без накопления дрейфа). В конце `emit(1, Bang)` (`done`).
- `uzi [count=1]`: число слева (не `Bang`) устанавливает `count = max(n,0)` и запускает; `Bang` запускает; правый вход — `count`. `count > 1 000 000` — ошибка ``more than 1000000 iterations``. Для `i = 1…count`: `emit(2, Int(i))` затем `emit(0, Bang)`; в конце `emit(1, Bang)`.
- `while [max-iterations=10000]`: вход 0 (`start`) — `running = true`, `count = 1`, `emit(0, Bang)`; вход 1 (`cond`): если не `running` — игнор; ложное значение → `running = false`, `emit(1, Bang)`; истинное при `count ≥ max` → `running = false`, ошибка
  ``loop stopped after N iterations (limit)``, `emit(1, Bang)`; иначе `count += 1`, `emit(0, Bang)`.
- `case <pattern>…` (`@all`): образцы: `*` — всё; `<n`, `<=n`, `>n`, `>=n` — число-сравнение (текст после префикса разбирается как `double`); `!=x` — `x` по `parse_atom`; `a..b` — диапазон `[min,max]` включительно (оба числа); иначе — равенство.
  Сопоставление «равно»: числа — по значению; тексты (`Symbol`/`String`) — по тексту; иначе `==`. Первое совпадение → `emit(i, v)` и конец (при `@all` — все совпавшие); нет совпадений → последний выход `else`. Метки портов — текст образца.

### 4.6. `bin`

`pack.bin <format>` / `unpack.bin <format>`: формат — как `struct` Python: необязательный порядок байт `<` (по умолчанию), `>` или `!` (big endian), затем коды с необязательным повтором: `b B h H i I q Q` (8/16/32/64 бит со знаком/без), `f` (f32), `d` (f64), `?` (bool), `x` (байт-заполнитель).
Подробности (повторы, ошибки длины) — `rust:crates/hy-nodes-std/src/bin.rs` и тесты; порт 1:1.

### 4.7. `array`

Общий каркас `ArrayOp`: вход 0 (`array`, горячий, Any) принимает массив, waveform или непустой список чисел (`samples`); остальные входы — холодные числовые параметры (нечисло — ``parameter must be a number, got `x` ``).
`Bang` повторяет последние данные (нет данных — молча ничего); иной тип — ошибка ``expected an array, waveform or list of numbers, got T``. Успех → `clear_error`, ошибка операции → `ctx.error(текст)`. Операции сохраняют `Meta`, где это осмысленно.

- Индексы: отрицательный считается с конца; `index(i, len)` = `clamp(i<0 ? len+i : i, 0, len)` (`i` усекается к `int64`). `array.get <i>`: вне диапазона — ошибка ``index {i} out of range (length {n})``, выдача `Float`.
- `array.slice <start> [end]`: `[a, b)` с `b ≥ a`; `Waveform` получает `t0 + a·dt` (в нс, усечением к `uint64`).
- `array.resample <N>`: `n = max(N,1)`; пустой массив — ошибка `empty array`; `ratio = n > 1 ? (len−1)/(n−1) : 0`; для `i ∈ [0,n)`: `pos = i·ratio`, `k = floor(pos)`, `t = pos − k`, значение `a + (b − a)·t`, где `a = x[min(k, len−1)]`, `b = x[min(k+1, len−1)]`;
  у waveform `dt' = dt·ratio`.
- `array.fft [@window hann] [@db]`: имя окна проверяется при создании (``unknown window `x` (none, hann, hamming, blackman)``); меньше 2 отсчётов — ошибка `need at least 2 samples`. Окно `w[i]` для `m = max(n,2) − 1`: `none|rect` → 1; `hann` → `0.5 − 0.5·cos(2πi/m)`;
  `hamming` → `0.54 − 0.46·cos(2πi/m)`; `blackman` → `0.42 − 0.5·cos(2πi/m) + 0.08·cos(4πi/m)` (**симметричные** окна, знаменатель `n−1`).
  `gain = max(Σw, ε)`; БПФ вещественного ряда `x·w` (комплексное БПФ длины `n` **любой** длины, не только степень двойки — pocketfft); амплитуда `a_k = |X_k|/gain`, удвоение для всех `k` кроме `0` и (при чётном `n`) `n/2`;
  результат — `n/2 + 1` отсчётов. С `@db` каждый отсчёт `20·log10(max(a, 1e-300))`. Для waveform выход — waveform над частотой: `t0 = 0`, `dt = 1/(n·dt_in)` (Гц на отсчёт), единица `dB` при `@db`, иначе исходная.
  Тест: синус амплитуды `A` даёт `A` на своей частоте.
- `array.stats`: пустой — ошибка `empty array`; `mean, rms, min, max, std` (std — совокупное, `/n`); эмиссия справа налево (выход 4 первым).
- `array.integ`: накопленный интеграл (трапеции), `dt` из waveform или 1; `array.deriv`: центральные разности `(x[b]−x[a])/((b−a)·dt)` с `a = max(i−1,0)`, `b = min(i+1,n−1)`; при `n < 2` — нули.
- `array.peaks [@threshold] [@distance]`: кандидаты — индексы `i ∈ [1, n−2]` с `x[i] ≥ threshold && x[i] > x[i−1] && x[i] ≥ x[i+1]`; сортировка по убыванию значения (`total_cmp`); принимаются, если расстояние до каждого уже принятого `≥ max(distance,1)`; итог по возрастанию индекса.
  Выходы: `positions` (для waveform — `i·dt`, иначе индекс), `values`; эмиссия `values` (1), затем `positions` (0).
- `waveform <dt> [@unit]`: `t0 = ctx.wall_time()`. `array.tolist`/`array.from` — конвертации в `List` из `Float` / в `Array::F64`.
- `collect <N> [@hop H] [@unit]`: копит `(logical time, value)`; при первом элементе фиксирует `first_wall = ctx.wall_time()`; когда набрано `N`: `dt = (t_last − t_first)[с]/(N−1)` (0 при `N = 1`), выдаёт waveform из первых `N` значений
  (`t0 = first_wall`), затем выбрасывает `hop` элементов; `first_wall` обновляется на wall-time, если буфер не пуст. `hop` по умолчанию `N`, зажат в `[1, N]`. `clear` очищает.
- `ring <N>`: хранит последние `N` чисел; `Bang` выдаёт массив (старейшее первым); `clear` очищает; прочее — ошибка ``expected a number, bang or clear, got `x` ``.

### 4.8. `gen`, `list`, `wave` (C++, владелец, 2026-12-04; в Rust их нет)

**Генераторы** `gen.sin`, `gen.tri`, `gen.square`, `gen.phase` — `[freq=1]` (Гц) и атрибуты `@rate` (отсчётов в секунду, 100), `@amp` (1), `@offset` (0), `@phase` 0..1 (начальная фаза), `@block N` (0: число на отсчёт; N: waveform из N отсчётов, `dt = 1/rate`, каждые N/rate с), `@autostart`; у `gen.square` ещё `@duty` 0..1 (доля периода в 1, по умолчанию 0,5) и третий вход `duty`. Входы: 0 — как у `metro` (`bang`/`start`/не ноль — пуск, сразу первый отсчёт; `0`/`stop` — стоп), `reset` — к `@phase`; 1 — `freq`. Своё время: следующий отсчёт — от предыдущего логического (без дрейфа), отставшие пропускаются. Формы при фазе `p` ∈ [0, 1): синус `sin 2πp`; треугольник от 0 вверх (`4p`, `2−4p`, `4p−4`); меандр `p < duty ? 1 : −1`; фаза — сама `p`; выход `offset + amp·форма`, фаза растёт на `freq/rate` за отсчёт. **`@rate 0`** — без часов: каждый `bang` даёт значение в этот момент логического времени (фаза растёт на `freq·Δt`). **`gen.waveform`** — играет массив, waveform или список чисел (вход 1) по отсчёту: со скоростью `1/dt` waveform, если `@rate` не задан (иначе 100); `@loop` (1) — по кругу, иначе держит последний; `@amp`/`@offset`/`@block` как выше; пока данных нет — молчит.

**Списки** (`list.*`): вход 0 — список (иное — список из одного), `bang` повторяет последний; правые входы — холодные, сначала из аргументов. `list.len`; `list.get <index>` (отрицательный — с конца; вне — ошибка); `list.set <index> [item]`; `list.slice <start> [end]` (отрицательные — с конца, зажимаются); `list.append [item]`, `list.prepend [item]`; `list.concat` (справа — другой список); `list.reverse`; `list.sort [@desc]` (числа по значению первыми, остальное по тексту, устойчиво); `list.find [item]` (индекс первого равного, −1); `list.range [N=10] [start=0] [step=1]` (число слева — N, `bang` — с N из аргумента; целые старт и шаг — целые элементы).

**Waveform** (`wave.*`): вход — waveform, массив или список чисел (массив/список — waveform с `dt = 1` от текущего времени). `wave.info` → длина, `dt`, длительность (с), `t0` (нс), единица (выходы справа налево); `wave.samples` → массив без временной базы; `wave.times` → массив времён отсчётов (с от начала); `wave.dt <dt>` — те же отсчёты с другим `dt` (сделать waveform из массива); `wave.slice <from> [to]` — часть по времени от начала (с), `t0` сдвигается; `wave.concat` — с отсчётами другого справа при `dt` первого. Числовая обработка массивов и waveform — узлы `array.*` (§4.7).

## 5. Виджеты: состояние (`ui_state`) и ввод (`on_ui`)

Состояние виджета — единственное, что видит клиент (`UiStates`). Форматы **нормативны**: редактор раскладывает их без дополнительных запросов. Частота — ≤ 30 Гц, см. [04 §7](04-protocol-server.md).

| Вид | Порты | `ui_state` | Ввод (`on_input` / `on_ui`) |
|---|---|---|---|
| `button` | `in`→`bang` | `Int` — число нажатий | любой вход или `on_ui`: `presses++`, `ui_changed`, `emit(Bang)` |
| `toggle [on]` | `in`→`state:Bool` | `Bool` | вход: `Bang` — инвертировать, иначе `is_truthy`; `on_ui` — `is_truthy`; `emit(Bool)` |
| `number`, `slider`, `knob [initial]` | `in` (горячий Any), `set` (холодный Any) → `out` (`Int` при `@int`, иначе `Float`) | `Int`/`Float` — значение | слева `Bang` → выдать; число → установить и выдать; справа — установить без выдачи; `on_ui` — установить и выдать. Нечисло — ``expected a number or bang, got `x` ``. Значение `clamp(min,max)`, при `@int` округляется. Диапазон по умолчанию: `slider`, `knob` — `0..1`, `number` — без; начальное — аргумент, иначе `min`, иначе 0 |
| `textedit` | `in` → `text:String` | `String` | `Bang` → выдать текст; иное — установить (`String` как есть, прочее `to_string`) без выдачи; `on_ui` — установить и выдать |
| `menu`, `radio <item>…` | `in` → `index:Int`, `item:Any` | `Int` — индекс | `Bang` — перевыдать текущий; число (`to_i64_lossy`) — индекс; иначе поиск элемента по `loose_eq`, не найден — ``no item `x` ``. Индекс зажимается в `[0, n−1]`; эмиссия: сначала `item` (выход 1), затем `index` (0) |
| `display`, `table` | `in` (Any, горячий, политика `Any`) | последнее значение (до первого ввода — `Bang`) | `Bang` игнорируется; значение запоминается, `clear_error` |
| `led` | `in` | `Bool` (начально `false`) → затем последнее значение | то же; рисует «горит» по `is_truthy` |
| `gauge`, `bar` | `in: Number` | `Float` (начально 0.0) | нечисло — ``expected a number, got `x` `` |
| `chart [series=1..8]` | по входу на серию | `List` из пар `[t_array, v_array]` по сериям (`Array::F64`), прореженных до ≤ 1000 точек | число — точка `(t, v)` с `t = секунды(now)`; `clear`; хранится `span·1.2` секунд и ≤ 20 000 точек на серию; `@span` (по умолчанию 10, ≥ 0.001) |
| `plot` | `in` | `[x_array, y_array]` | массив/waveform (`x = i·dt`)/список чисел → точки; иначе ошибка |
| `xy` | `in` | `[x_array, y_array]` | список `x y` — точка; `clear`; `@points` (1000) — длина хвоста |
| `histogram` | `in` | `[lo:Float, hi:Float, counts:Array::F64]` | число в окно `@window` (10000); массив — заменить окно; `clear`; `@bins` (20, ≤ 1000), `@min`/`@max` фиксируют диапазон; ведро `floor((s−lo)/width·bins)`, последнее включает `hi` |
| `textlog` | `in` | `List` строк | каждый вход — строка `to_string`; `clear`; `@lines` (100) |
| `logic` | `in` | `Bang`, если нет захвата; иначе `Dict` `{n:Int, rate:Float, channels:List<Symbol>, rows:List<Array::U8>, ann:List<List[start_frac, end_frac, text]>}` | принимает `Digital` или `clear`; иное — ошибка ``expected a capture (digital), got T`` |
| `video` | `in` (Image) | см. [07 §6](07-python-plugins-devices.md) | |

**Прореживание графика** (`decimate`): если точек ≤ 1000 — как есть; иначе `buckets = 500`, `size = ceil(n / buckets)`; для каждого куска из `size` точек берутся точка с минимумом и точка с максимумом `v`, выдаются в порядке времени (то есть ≤ 1000 точек, экстремумы сохраняются).

**Сводка `logic`** (`logic_summary`): `bins = min(n, 1500)`; для канала `c` и столбца `b`: диапазон отсчётов `[b·n/bins, max((b+1)·n/bins, b·n/bins + 1))`; значение `2` («переключается»), если в диапазоне есть отсчёты, отличные от первого, иначе `0`/`1` по первому.
Аннотации: первые 1000, доли `start/n`, `end/n` как `Float`, текст.

**Сохранение значения** (`persist`): виджет с `attrs.persist == true` сохраняет текущее значение; формат — как `ui_state` для скалярных видов; при загрузке значение возвращается как начальное (`args[0]`/состояние).

## 6. `expr` и `formula`

Язык — `rust:crates/hy-expr/src/lib.rs`, самостоятельный модуль `hy::expr`, без зависимостей.

**Лексика.** `#` — комментарий до конца строки; перевод строки и `;` — разделитель операторов (`Sep`); числа: цифры и `.` (последовательность), необязательный порядок `e|E[+-]digits`; идентификаторы: буква или `_`, затем буквы/цифры/`_`
(Unicode-алфавитно-цифровые допустимы); `$N`, `$fN`, `$iN`, `$FN`, `$IN` — Max-стиль входы (N ≥ 1; иначе ошибка ``expected `$1`, `$f1` or `$i1` ``); знаки: `== != <= >= && || ** + - * / % ^ < > !`, скобки, `,`, `?`, `:`, `=` (присваивание, если не `==`).
Неизвестный символ — ошибка ``unexpected `c` `` с позицией.

**Грамматика** (приоритеты от низшего):
```
expr   := or [ '?' expr ':' expr ]                    # условный, правоассоциативный
or     := and { '||' and }
and    := cmp { '&&' cmp }
cmp    := add [ ('=='|'!='|'<'|'<='|'>'|'>=') add ]    # без цепочек
add    := mul { ('+'|'-') mul }
mul    := unary { ('*'|'/'|'%') unary }
unary  := ('-'|'!'|'+') unary | power
power  := atom [ ('^'|'**') unary ]                    # ^ правоассоциативен и слабее унарного справа: 2^-1 допустимо; -2^2 = -(2^2)
atom   := number | '$'N | ident [ '(' [ expr { ',' expr } ] ')' ] | '(' expr ')'
```
Константы: `pi`, `e`, `inf`, `nan` (если идентификатор без скобок и не переменная входа). Всё вычисляется в `double`; сравнения и логика дают `1.0`/`0.0`; `!x` = `x == 0`.

**Функции.** Одноаргументные: `sin cos tan asin acos atan sinh cosh tanh sqrt cbrt abs exp ln log log10 log2 floor ceil round trunc frac sign deg rad db undb`
(`log` = `ln`; `round` — от нуля (как `f64::round`); `frac` — `x − trunc(x)`; `sign` → `1/−1/0`; `db(x) = 20·log10(|x|)`; `undb(x) = 10^(x/20)`).
Двухаргументные: `atan2 pow hypot fmod step` (`step(edge, x) = x ≥ edge ? 1 : 0`; `fmod` = `%`). `min`, `max` — от одного аргумента и более (`fold` с `INFINITY`/`−INFINITY`, через `fmin/fmax`);
`clamp(x, lo, hi) = fmin(fmax(x, lo), hi)`; `lerp(a, b, t) = a + (b − a)·t`. Неверная арность — ``\`name\` takes N argument(s), got M``; неизвестная — ``unknown function `name` ``; `min`/`max` без аргументов — ``\`min\` needs at least one argument``.
`FUNCTIONS` — публичный список имён для автодополнения.

**Входы.** Порядок переменных: сначала `$1…$max` (пропуски заполняются), затем именованные по первому появлению; `@in a b c` ставит перечисленные имена первыми. Вычисление не выделяет память (скомпилированное дерево замыканий или байт-код со стеком фиксированного размера).

**`Expr`**: `compile(src, order) -> expected<Expr, ParseError{pos, message}>`, `inputs()`, `eval(span<const double>)` (недостающие входы — 0). После выражения не должно оставаться токенов: ``unexpected X after the expression``.
**`Program`** (`formula`): операторы `name = expression`, разделённые `;`/переводом строки; пустая — ошибка ``empty formula: write `name = expression` lines``; оператор не вида `имя = …` — ``expected `name = expression` ``.
Входы — переменные, **прочитанные до присвоения**; выходы — присвоенные имена в порядке первого присваивания, кроме начинающихся с `_`. Присвоенные переменные можно читать в последующих операторах. `eval` даёт значения всех выходов.
Ошибки печатаются с позицией: `{message} (at {pos})`.

**Узлы.** `expr <формула…>`: текст — аргументы бокса, склеенные пробелом (`String` — как есть, иное — `to_string`); пустой — ошибка создания ``formula expected, e.g. `expr x * 2 + 1` ``. Входы по переменным: первый горячий, остальные холодные,
тип `Any` («variable `x`: number, array or waveform»); без переменных — один горячий `bang`. Выход `result`. `formula`: код из `@code` (список строк) или аргументов; пустой → `y = x`; выходы — имена (`Any`).
Ввод: `Bang` на левом — пересчитать; список чисел на левом входе при ≥ 2 переменных — заполняет входы; иначе `accept`. Операнды: нет значения → `0.0`; число/массив/waveform через `Data`; иначе ошибка ``input {i}: expected a number or array, got T``.
Вычисление через `broadcast` (поэлементно, одна длина). `formula` выдаёт справа налево. `on_attr` у `formula` принимает только `size`, `label` (смена кода пересоздаёт узел).

## 7. Справка и тесты

- **Help-патч обязателен** для каждого узла (`hyd docs --patches examples/help`); тест `every_node_gets_a_help_patch_that_loads_and_runs` — для каждого типа загрузить его help-патч и прогнать на виртуальных часах без ошибок. Намеренные исключения
  (узлы с аргументами, которые нельзя угадать по синтаксису: `clone`, `pack.bin`, `unpack.bin`) перечислены в тесте явно. Новый узел без справки роняет тест.
- Тесты узлов — через `Harness` ([03 §15](03-engine.md)). Портируются все файлы `crates/hy-nodes-std/tests/*.rs` (`nodes`, `math`, `language`, `abstraction`, `subpatch`, `ui`, `examples`) и юнит-тесты в `src` (`decimate`, `scale`, окна, `peaks`, формат `bin`).
- Новые тесты: каждое правило раздела 4 с точными числами (`pid` на последовательности измерений с известным ответом; `random` с `seed 1` — первые 5 значений сверить с Rust-оракулом; `array.fft` — синус 8 Гц в 128 отсчётах даёт амплитуду 3 в бине 8).
- `examples/*.hyp` (`hello, panel, language, abstraction, analysis, logic, multimeter, camera, esp32, python`) загружаются без проблем (`hyd check`), безустройственные — выполняются 1–3 с виртуального времени без ошибок (тест `examples.rs`).

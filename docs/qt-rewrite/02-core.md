# 02. Ядро данных: `hy::core`

Эталон: `rust:crates/hy-core/src/{symbol,value,ports,graph,patch,text,subpatch}.rs`. Модуль не зависит от Qt,
движка и сети. Все тесты Rust-модуля портируются (список — в разделе 11).

Разделы: 1 `Symbol` · 2 `Value` · 3 текстовое представление · 4 JSON ⇄ `Value` · 5 порты и политики ·
6 граф · 7 формат патча · 8 текст бокса · 9 подпатчи · 10 время · 11 тесты.

## 1. `Symbol`

Интернированная неизменяемая строка (имена, селекторы, единицы измерения).

```cpp
class Symbol {
 public:
  static Symbol intern(std::string_view s);        // потокобезопасно
  std::string_view view() const noexcept;
  bool empty() const noexcept;
  friend bool operator==(Symbol a, Symbol b) noexcept { return a.p_ == b.p_; }   // указатели
  friend std::strong_ordering operator<=>(Symbol a, Symbol b) noexcept;          // по байтам UTF-8
 private:
  const std::string* p_;   // элемент интернера; живёт до конца процесса
};
using Unit = Symbol;
```

- Интернер — хэш-таблица с узловым хранилищем (`std::unordered_set<std::string>` или `std::deque` + индекс), защита
  `std::shared_mutex`: поиск под общей блокировкой, вставка под исключительной. Строки не освобождаются.
- **Порядок символов — лексикографический по байтам UTF-8** (как `str::cmp` в Rust). От него зависит порядок ключей
  `Dict`, порядок полей патча и порядок в протоколе. `std::string::compare` с `char_traits<char>` сравнивает как
  `unsigned char` — подходит.
- `hash` — по указателю. Размер `Symbol` — 8 байт.

## 2. `Value`

```cpp
using Attrs = std::map<std::string, Value>;            // ключи — по байтам, как BTreeMap<String, _>

class Value {
 public:
  // Порядок альтернатив — это номер варианта в postcard (раздел 04). НЕ МЕНЯТЬ.
  using Variant = std::variant<
      Bang,                                    // 0
      bool,                                    // 1
      std::int64_t,                            // 2  Int
      double,                                  // 3  Float
      Quantity,                                // 4  { double value; Unit unit; }
      Symbol,                                  // 5
      StringPtr,                               // 6  shared_ptr<const std::string>, UTF-8
      ListPtr,                                 // 7  shared_ptr<const std::vector<Value>>
      DictPtr,                                 // 8  shared_ptr<const std::map<Symbol, Value>>
      Array,                                   // 9
      WaveformPtr,                             // 10 shared_ptr<const Waveform>
      DigitalPtr,                              // 11
      ImagePtr,                                // 12
      BytesPtr,                                // 13 shared_ptr<const std::vector<std::uint8_t>>
      Timestamp,                               // 14 { std::int64_t ns_since_epoch; }
      ErrorPtr>;                               // 15 shared_ptr<const ErrorValue>
};
```

Требования:

- `sizeof(Value) ≤ 24`; копирование — O(1) (увеличение счётчиков), перемещение — `noexcept`.
- `Array` — `std::variant<F64, F32, I64, U8, Bool>` (номера 0–4 в протоколе), каждый вариант хранит
  `shared_ptr<const std::vector<T>>`; для `Bool` вектор — `std::vector<std::uint8_t>` со значениями 0/1
  (не `vector<bool>`: нужен непрерывный буфер для NumPy и postcard).
- `Waveform { Timestamp t0; double dt; std::optional<Unit> unit; Array samples; }` — `dt` в секундах.
- `Digital { Timestamp t0; double samplerate; std::vector<Symbol> channels; std::uint8_t unit_size; BytesPtr data;
  std::optional<std::shared_ptr<const std::vector<Annotation>>> annotations; }`;
  `Annotation { std::uint64_t start, end; Symbol decoder, row; std::string text; }`;
  `sample_count() = data.size() / max(unit_size, 1)`. Бит канала `c` сэмпла `i`: `(data[i*unit_size + c/8] >> (c%8)) & 1`.
- `Image { u32 width, height, stride; PixelFormat format; Timestamp timestamp; u64 frame; BytesPtr data; }`;
  `PixelFormat` = `Gray8, Gray16, Rgb8, Bgr8, Rgba8, F32` (номера 0–5).
- `ErrorValue { std::string message; std::optional<Symbol> source; }`.
- `operator==` — **глубокое** структурное равенство (как `derive(PartialEq)`): `Float` по `==` (NaN ≠ NaN), `Int(1) ≠ Float(1.0)`,
  `Symbol("a") ≠ String("a")`. Допустима оптимизация «одинаковый указатель → равно» (расхождение с Rust только для
  массивов с NaN; допускается).

### 2.1. Конструкторы и обращения

`Value::symbol(sv)`, `string(sv)`, `list(range)`, `error(msg)`; `from(bool/int64/double/Symbol)`. Обращения (точные семантики):

| Функция | Результат |
|---|---|
| `type_name()` | `"bang" "bool" "int" "float" "quantity" "symbol" "string" "list" "dict" "array" "waveform" "digital" "image" "bytes" "timestamp" "error"` |
| `as_f64()` | `Float`→значение; `Int`→`double(i)`; `Bool`→0/1; `Quantity`→`value`; иначе `nullopt` |
| `as_i64()` | `Int`→значение; `Bool`→0/1; **`Float` не преобразуется**; иначе `nullopt` |
| `to_i64_lossy()` | `Float` и `Quantity`: усечение к нулю с насыщением (NaN→0, ±∞→INT64_MAX/MIN, как `as i64` в Rust); иначе `as_i64()` |
| `is_number()` | `Int, Float, Bool, Quantity` |
| `is_truthy()` | `Bang`→true; `List`/`Symbol`/`String` — непустые; прочие — `as_f64() != 0` (нечисловые — false) |
| `loose_eq(a,b)` | оба числа → `as_f64` равны; `Symbol` и `String` — равны по тексту; иначе `==` |

### 2.2. Правила построения

- Пустой `List` допустим; `Dict` хранит ключи в порядке `Symbol`.
- Сборка одного значения из «хвоста» списка (`rest_of`): 0 элементов → `Bang`; 1 → сам элемент; ≥2 → `List`.

## 3. Текстовое представление

Четыре форматтера. Они **разные**, смешивать нельзя: от них зависит вывод `print`, текст боксов,
сохранённые патчи и золотые трассы. Все числа печатаются «кратчайшим представлением, которое читается обратно»
(в C++ — `std::to_chars` без точности: даёт цифры и десятичный порядок; форматирование вокруг них — своё).

Пусть `exp10` — десятичный порядок самой значимой цифры (для `1234.5` это 3, для `0.00015` это −4).

| Форматтер | Где | Правило для конечного `double` |
|---|---|---|
| **`fmt_display(f64)`** (Rust `{}`) | `<waveform … dt=…s>`, прочие `format!("{}")` | десятичная запись **без порядка** при любом `exp10`; целые без «.0» (`1`, `100000`, `0.0000001`) |
| **`fmt_debug(f64)`** (Rust `{:?}`) | `Value::to_string` для `Float`/`Quantity`/элементов массива | если `x == 0` или `-4 ≤ exp10 ≤ 15`: десятичная запись, целые с «.0» (`1.0`, `1000000000000000.0`, `0.0001`); иначе порядок вида `1e16`, `1.5e16`, `9e-5`, `1e-7`, `1.2345678901234568e17` — **без «+» и без ведущих нулей** порядка |
| **`fmt_json(f64)`** (serde_json) | запись патча | если `-5 ≤ exp10 ≤ 15`: десятичная запись, целые с «.0» (`2.0`, `0.00001`, `9900000000000000.0`); иначе порядок **со знаком у положительного**: `1e+16`, `1.5e-6`, `1e-7`, `1.7976931348623157e+308` |
| **`fmt_json(f32)`** | запись `pos`, `panel.pos/size` | цифры — кратчайшие для `float` (`std::to_chars(float)`); **пороги другие**: если `-6 ≤ exp10 ≤ 12` — десятичная запись с «.0» (`0.000001`, `1000000000000.0`, `16777216.0`), иначе порядок со знаком: `1e-7`, `9.9e-7`, `1e+13`, `3.4e+38`, `1.1754944e-38`; `16777217.0f` читается и пишется как `16777216.0` |

Особые значения `fmt_debug`/`fmt_display`: `NaN` → `NaN`, `inf` → `inf`, `-inf` → `-inf`, `-0.0` → `-0.0` (debug) / `-0` (display).
`fmt_json` бесконечностей и NaN не принимает: запись патча с такими числами — ошибка (`value of type `non-finite float` cannot be stored in a patch`).

> Эти правила выведены и подтверждены запуском Rust-эталона (`hyd fmt`, `{:?}`, `{}` и `serde_json` на наборе граничных
> значений). **Нормативная таблица — [vectors/number-format.txt](vectors/number-format.txt)**: тест форматтеров обязан пройти по всем
> её строкам; генератор — `vectors/gen/src/bin/num.rs` и `num2.rs`. Пороги `fmt_json` для `f64` и `f32` различаются —
> не обобщать.

### 3.1. `to_string(Value)` (Rust `Display`)

| Значение | Текст |
|---|---|
| `Bang` | `bang` |
| `Bool` | `true` / `false` |
| `Int` | десятичное |
| `Float` | `fmt_debug` |
| `Quantity` | `fmt_debug(value)` + пробел + единица |
| `Symbol` | текст как есть |
| `String` | в двойных кавычках по правилам Rust `{:?}` для `str`: экранируются `\" \\ \n \r \t \0`, прочие непечатные — `\u{hex}` |
| `List` | элементы через пробел; вложенный `List` — в `[...]` |
| `Dict` | `{k: v, k2: v2}` (порядок по ключу) |
| `Array`, длина ≤ 16 | `[a b c]`; `I64`/`U8` — целыми, `Bool` — `true/false`, `F64`/`F32` — `fmt_debug(double)` (`F32` сначала расширяется до `double`) |
| `Array`, длина > 16 | `<array N>` |
| `Waveform` | `<waveform N @ dt=DTs>` (`DT` — `fmt_display`) |
| `Digital` | `<digital C ch × N samples>` (знак `×` — U+00D7) |
| `Image` | `<image WxH Format>`, `Format` ∈ `Gray8, Gray16, Rgb8, Bgr8, Rgba8, F32` |
| `Bytes` | `<bytes N>` |
| `Timestamp` | `<time NS>` |
| `Error` | `<error: сообщение>` |

## 4. JSON ⇄ `Value` (только «лёгкие» значения)

Чтение (`from_json`):

| JSON | Значение |
|---|---|
| `null` | `Bang` |
| `true/false` | `Bool` |
| число-литерал без `.`, `e`, `E`, помещающийся в `int64` | `Int` |
| любое другое число (в т. ч. `2.0`, `1e0`, целое за пределами `int64`, в т. ч. `uint64`) | `Float` |
| строка | **`Symbol`** (строки патча — атомы) |
| массив | `List` |
| объект | `Dict` (ключи — `Symbol`) |

Запись (`to_json`): `Bang`→`null`; `Bool`; `Int`; `Float` (только конечные); `Symbol` и `String` → строка JSON;
`List`→массив; `Dict`→объект с ключами по порядку `Symbol`. **Прочие типы** (`Quantity, Array, Waveform, Digital, Image, Bytes,
Timestamp, Error`) → ошибка `value of type `<type_name>` cannot be stored in a patch`.

Следствие, которое **ДОЛЖНО** сохраниться: `String` после записи и чтения становится `Symbol` (это поведение Rust-версии и
золотых файлов); `Int` и `Float` различаются синтаксисом литерала, поэтому разбор JSON **ДОЛЖЕН** сохранять это различие
(нельзя читать числа в `QJsonValue`/`double`: потеря различия `1` и `1.0`). Используйте nlohmann/json
(`is_number_integer` / `is_number_float`) или собственный разбор.

## 5. Порты, политики, документация узла

```cpp
enum class PortType : std::uint8_t {   // номера — как в протоколе
  Any, Bang, Bool, Int, Float, Number, Quantity, Symbol, String, List, Dict,
  Array, Waveform, Digital, Image, Bytes, Timestamp, Error };           // 0..17
enum class Policy { HotCold, AllReady, Any };                           // строки: "hot_cold", "all_ready", "any"
struct PortSpec { std::string name; PortType ty; bool hot; std::string description; };
struct Ports { std::vector<PortSpec> inlets, outlets; /* + hot()/cold()/outlet() — построитель */ };
struct NodeDoc { std::string name; std::vector<std::string> aliases; std::string category, description, args; };
```

`PortType::coerce(Value) -> std::expected<Value, TypeMismatch>`:

- `Any` принимает всё; точное совпадение типа принимается;
- `Number` принимает `Int, Float, Bool, Quantity` без изменений;
- `Float` принимает `Int, Bool, Quantity` и **преобразует в `Float`** (`as_f64`);
- `Int` принимает `Bool` и преобразует в `Int(0|1)`; `Float` в `Int` **не** преобразуется;
- остальное — несовпадение; значение возвращается внутри ошибки.

Имена типов (`name()`): `any bang bool int float number quantity symbol string list dict array waveform digital image bytes timestamp error`.
Поле `hot` значимо только для входов при политике `HotCold`.

## 6. Граф

```cpp
struct NodeId { std::uint32_t v; };                      // transparent в serde/postcard: просто u32
struct PortRef { NodeId node; std::uint16_t port; };     // порядок: (node, port)
struct PanelPlacement { std::array<float,2> pos, size; };
struct Connection { PortRef from, to; std::uint32_t order; };
struct NodeDef { NodeId id; std::string ty; std::vector<Value> args; Attrs attrs;
                 std::array<float,2> pos; std::optional<PanelPlacement> panel; std::optional<Graph> sub; };
```

`Graph` (значение, копируется целиком — undo хранит копии):

- хранит узлы по `NodeId` (упорядоченный контейнер), список соединений и `next_id` (старт 1).
- `add_node(def)` назначает `id = max(next_id, 1)`, `next_id = id + 1`; **id не переиспользуются** в пределах графа.
- `insert_node(def)` вставляет с готовым id (загрузка патча); дубликат — `DuplicateNode`; `next_id = max(next_id, id+1)`.
- `remove_node(id)` удаляет узел и все его соединения.
- `connect(from, to)`: оба узла должны существовать (иначе `NoNode`); дубликат пары — `DuplicateConnection`; `order` =
  (максимум `order` соединений того же выхода) + 1, либо 0, если их нет. Номера портов **не** проверяются (их знает только движок).
- `insert_connection(c)` — то же, но с заданным `order`.
- `disconnect(from, to)` — удаляет; нет такого — `NoConnection`.
- `reorder(from, to, index)`: пересобирает порядок целей выхода (цель переносится на позицию `min(index, n)`), затем
  перенумеровывает соединения этого выхода `0..n`.
- `set_order(from, to, order)` — присваивает без перенумерации.
- `outgoing(from)` — соединения выхода, отсортированные по `(order, to)`.
- `sorted_connections()` — по `(from, order, to)`; это каноничный порядок для записи и для таблицы маршрутов.
- `retain_connections(pred)` — удаляет, возвращает удалённые.

`NodeDef::text()` — текст бокса: `format_box(ty, args, attrs без HIDDEN_ATTRS)`; `HIDDEN_ATTRS = {"code", "size"}`.

Ошибки графа: `no node #N`, `node #N already exists`, `connection already exists`, `no such connection`.

## 7. Формат патча `.hyp` (версия 2), побайтно

Эталон: `rust:crates/hy-core/src/patch.rs`, `docs/adr/0004`, `0009`. Файл — UTF-8, JSON, отступ 2 пробела, перевод строки в конце.
Запись **ДОЛЖНА** давать тот же файл байт в байт, что и Rust-версия (проверяется на всём корпусе: раздел 08).

### 7.1. Структура и порядок ключей

```
{                                         // PatchFile
  "format": "hydridae.patch",
  "version": 2,
  "meta": { "name": "", "description": "", ["args": "…" — только если не пусто,] "saved_with": "" },
  "nodes": [ NodeFile… ],                 // по возрастанию id; ключ есть всегда, даже для []
  "connections": [ { "from": [node, port], "to": [node, port], "order": n }… ],   // по (from, order, to); ключ есть всегда
  ["panel": { "size": [w, h] }],          // только если задан
  ["presets": [ { "name": "…", "values": [ { "node": [id…], "value": V }… ] }… ]]   // X-43: только если не пусто
}
NodeFile: { "id": u32, "type": "…", ["args": [...] — если не пусто], ["attrs": {…} — если не пусто, ключи по байтам],
            "pos": [x, y], ["panel": { "pos": [x,y], "size": [w,h] }], ["patch": { "nodes": […], "connections": […] } — подпатч] }
```

**Пресеты** (X-43, расширение C++; Rust-версия такой файл не читает): именованные наборы значений входных виджетов документа (`toggle`, `valve`, `number`, `slider`, `knob`, `textedit`, `menu`, `radio`), в порядке создания. `node` — путь id от документа: `[id]` или `[p, id]` внутри подпатча `p` (первая копия клона); `value` — `ui_state` виджета; строка текстового поля в файле — символ (для виджета то же). Значения внутри пресета — по возрастанию пути.

`from`/`to` — двухэлементные массивы `[узел, порт]`. Подпатч — тот же вид (`nodes`, `connections`), рекурсивно; `id` внутри —
своё пространство. Многострочный код хранится массивом строк (это атрибут `code` со списком строк — обычный `List` значений).

### 7.2. Формат вывода (как `serde_json::to_string_pretty`)

- Отступ 2 пробела; после `:` один пробел; элементы массива — каждый на своей строке (`"pos": [\n  40.0,\n  40.0\n]`);
  пустые массив и объект — `[]` и `{}`.
- Строки: экранируются `"` `\\` и управляющие символы < 0x20 (`\b \f \n \r \t`, остальные `\u00xx` строчными hex-цифрами);
  остальное — как есть в UTF-8 (в т. ч. не-ASCII и DEL).
- Числа: целые — десятичные; `f64` — `fmt_json(f64)`; `f32` (`pos`, `panel`) — `fmt_json(f32)`; конечность обязательна.
- Реализовать **собственный писатель** (~150 строк); не `nlohmann::dump`: у него другие правила порядка чисел и форматирования `f32`.

### 7.3. Чтение

- Разбор допускает любые пробелы; поля неизвестны → ошибка (`deny_unknown_fields`): неизвестное поле в `PatchFile`, `NodeFile`, `meta`,
  `panel`, `connections[i]`, `patch`.
- Обязательные поля: `format` (== `"hydridae.patch"`, иначе `not a hydridae patch (format field is …)`), `version` (целое ≥ 1, иначе
  `missing or invalid version`), у узла `id`, `type`, `pos`; у соединения `from`, `to`, `order`. Необязательные: `meta`, `nodes`,
  `connections`, `panel`, `args`, `attrs`, `patch`.
- Версия новее поддерживаемой (`> 2`) → ошибка `patch version N is newer than supported version 2`; **без попытки угадать**.
- Миграции: массив функций `v(N)→v(N+1)` над JSON; цепочка применяется до `VERSION`; после каждой `version` обновляется. Сейчас
  единственная миграция `v1→v2` тождественная. Сохранение всегда в последней версии. v1-файл читается и сохраняется как v2.
- Неизвестный **тип узла** не ломает загрузку (движок делает заглушку, раздел 03); `args`/`attrs` сохраняются как есть.
- Ошибки графа при загрузке (`DuplicateNode`, соединение с отсутствующим узлом, дубликат соединения) — ошибка загрузки.
- Сохранённое значение виджета попадает в патч только при `attrs.persist == true` (решает движок, не `core`).

### 7.4. Каноничность

`Patch::to_json_string(Patch::from_json_str(s))` для любого файла, записанного Rust-версией, **ДОЛЖЕН** возвращать `s` без изменений.
`hyd fmt` перезаписывает файл каноническим видом; `hyd fmt --check` проверяет, канонический ли он.

## 8. Текст бокса

`BoxText { std::string ty; std::vector<Value> args; Attrs attrs; }`, `parse_box(text) -> expected<BoxText, TextError>`,
`format_box(ty, args, attrs)`.

Токенизация (по символам Unicode):
1. Пробельные символы разделяют слова. Слово, начинающееся с `"`, — строка до закрывающей `"`; внутри `\n`→LF, `\t`→TAB,
   `\x` для любого другого `x` → сам `x`; нет закрывающей кавычки → `UnterminatedString`. Результат — `Value::String`.
2. Иначе слово — максимальная последовательность непробельных символов; если оно начинается с `@`, это атрибут `@имя`
   (`@` без имени — `EmptyAttr`), иначе атом.
3. Атом (`parse_atom`): целое `int64` по правилам `str::parse::<i64>` (допускаются знак `+`/`-`, цифры; без `_`, без пробелов)
   → `Int`; иначе, если первый символ — цифра, `-`, `+` или `.`, и слово целиком разбирается как `double` (`1.`, `.5`, `1e3`, `+2.5`) и
   результат конечен → `Float`; `true`/`false` → `Bool`; иначе `Symbol`. Поэтому `inf`, `nan`, `+inf`, `-nan` — символы.

Разбор бокса: первый атом — тип (его текст `to_string`; если первым идёт `@attr` или пусто — `Empty`); затем аргументы до первого `@`;
затем пары `@имя значения…`: ноль значений → `true`, одно → оно, несколько → `List`. Повтор атрибута — последний выигрывает.

`format_box`: тип; затем аргументы через пробел; затем атрибуты по порядку ключей: ` @имя` и, если значение ≠ `Bool(true)`, ` значение`.
Атом печатается: `String` — в кавычках с экранированием `" \ \n \t`; `Symbol` пустой или с пробелами — как строка в кавычках;
`List` — элементы через пробел (рекурсивно); остальное — `to_string`. `parse_box(format_box(x)) == x` с точностью до пробелов.

## 9. Подпатчи (чистые функции графа)

Константы: `INLET = "inlet"`, `OUTLET = "outlet"`, `SUBPATCH = "p"`.

- **`interface(g)`** — `inlet`-узлы и `outlet`-узлы графа, каждый список отсортирован по `(pos[0] по total order float, id)`.
  Используйте `std::strong_order(float,float)` (IEEE totalOrder).
- **`ports(g)`**: для каждого `inlet` с индексом `k` — порт горячий, либо холодный, если `attrs["cold"]` истинно; имя — первый
  аргумент (`Symbol`/`String`), иначе `in{k}`; тип `Any`. Выходы — аналогично с именем `out{k}`.
- **`Subst(args, instance)`** с полями `index = 1`, `count = 1`, `missing: set<size_t>`. Токены внутри текста (начало на `#`):
  - `#N` (цифры, N ≥ 1) → аргумент `args[N-1]`; нет такого → `Int(0)` и `missing += N`;
  - `#0` → `Int(instance)` (уникально для экземпляра; для локальных имён шин);
  - `#i` → `Int(index)`, `#n` → `Int(count)` — **только как целое слово**: следующий символ не буква и не цифра (`#number` — не `#n`);
  - иначе `#` остаётся обычным символом.
  `apply(Value)`: `Symbol` — по тексту; `String` — по тексту, результат остаётся `String`; `List` — рекурсивно; прочее без изменений. По тексту:
  нет `#` → без изменений; текст целиком равен одному токену → само значение (тип сохраняется: `#1` → `Int(5)`); иначе подстановка в
  строку через `plain(value)` (`Symbol`/`String` — их текст, остальное — `to_string`) → `Symbol`.
  `apply_attrs` — подставляет во все атрибуты, **кроме** `HIDDEN_ATTRS` (код — это текст другого языка, `# комментарий` — не аргумент).
- **`encapsulate(g, ids)`** — «выделенное → подпатч»; результат — id нового узла `p`. Алгоритм (нормативен, `rust:crates/hy-core/src/subpatch.rs:221`):
  1. `sel` = существующие из `ids`; пусто → ошибка `nothing selected`.
  2. `conns = g.sorted_connections()`. Внутренний граф получает копии узлов `sel` (с их id) и соединения, оба конца которых внутри.
  3. `min_x` = минимум `pos.x` по `sel`; `min_y`, `max_y` — по `pos.y`.
  4. `targets` — различные внутренние порты-приёмники внешних соединений (по `to`), `sources` — различные внутренние порты-источники
     соединений наружу; оба списка сортируются по `(x узла по total order, PortRef)`.
  5. На каждый `target` добавляется узел `inlet` в позиции `(x узла-цели, min_y − 60)` и соединение `inlet:0 → target`;
     на каждый `source` — `outlet` в `(x узла-источника, max_y + 60)` и соединение `source → outlet:0`.
  6. Порядок портов нового узла берётся из `interface(inner)` (индексы `inlet`/`outlet` в нём).
  7. Новый узел `p`: тип `p`, без аргументов, `pos = (min_x, min_y)`, `sub = inner`. Узлы `sel` удаляются из `g`, `p` добавляется (`add_node`).
  8. Соединения снаружи переподключаются на `p`, сохраняя `order`: входящие — `from` прежний, `to = (p, индекс inlet)`; исходящие — `from = (p, индекс outlet)`,
     `to` прежний.

## 10. Время

- `Timestamp` — `int64` наносекунд UTC от эпохи Unix; `Timestamp::now()`, `add_nanos` с насыщением.
- Логическое время планировщика `Time` (`uint64` нс от старта) определено в `hy::engine`; в `Value` не попадает.

## 11. Тесты модуля (портировать)

Из Rust: `symbol` (интернирование), `value` (неявные преобразования, `loose_eq`, `to_string`, JSON-отображение), `ports` (правила
`coerce`), `graph` (id не переиспользуются, порядок fan-out, `reorder`, удаление узла), `patch` (байт-в-байт round-trip образца из
`ADR-0004`, загрузка значений и id, миграции, `TooNew`, неизвестное поле), `text` (атомы, `parse_box`/`format_box`, ошибки),
`subpatch` (интерфейс слева направо, холодный `inlet`, подстановки, `encapsulate`). Новые тесты: форматтеры чисел на граничных
значениях раздела 3; запись патча с `f32`-координатами (`16777217.0`, `0.1`, `1e-5`, `3.4e38`); отказ от `NaN`.

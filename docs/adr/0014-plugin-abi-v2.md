# ADR-0014: C ABI плагинов v2

- Статус: принято (ответы владельца на вопросы M8-01, 2026-12-02)
- Дата: 2026-12-02
- Связанные задачи: M8-01 (HYD-30), X-17, D7
- Заменяет: раскладку v1 из ADR-0010 (правила безопасности и «плагин — код в процессе» остаются)

## Контекст

ABI v1 (ADR-0010) передаёт значения JSON-текстом: массивы, waveform, кадры и байты через границу не
ходят («cannot be stored»), каждое сообщение — сериализация и разбор. Таймеров в API нет (плагин заводит
свой поток), атрибут на живом узле нельзя применить без пересоздания, состояние узла теряется при любой
правке, библиотека не выгружается и не перезагружается. Владелец решил (D7): новый ABI v2, v1 отброшен,
Rust-плагины C++-движком не грузятся. Решения владельца по вопросам карточки M8-01 (2026-12-02):

| Вопрос | Решение |
|---|---|
| Значения | бинарный `HyValue`, без JSON |
| Расширяемость | только номер версии: любое изменение раскладки — новая версия, плагины пересобираются |
| Порты | JSON-описание из `create`, как в v1 |
| Жизненный цикл | таймеры хоста, `on_attr`, `save_state`/`load_state`, выгрузка и горячая перезагрузка |

## Решение

### Версия
`HY_ABI_VERSION 2u`. Проверка — как в v1: сначала экспорт `hy_plugin_abi_version()`, затем поле
`abi_version` описания. Полей `struct_size` нет: раскладка v2 заморожена, любое изменение (в том числе
добавление поля в конец) — v3. Чужая версия — отказ:
``the plugin uses plugin ABI version N, this engine uses 2: rebuild it against the same hy_plugin.h``.

### Значения: `HyValue`
Тег и объединение; номер вида совпадает с номером варианта `hy::Value` (02 §2, порядок «НЕ МЕНЯТЬ»),
номер вида массива — с `Array::Kind`, формат пикселей — с `PixelFormat`.

```c
typedef struct HyValue HyValue;
typedef struct { const HyValue* items; size_t len; } HyList;
typedef struct { const HyStr* keys; const HyValue* values; size_t len; } HyDict;   // ключи — символы, по возрастанию байт
typedef struct { uint32_t kind; const void* data; size_t len; } HyArray;            // HY_ARRAY_F64..BOOL; len — элементов (bool — по байту)
typedef struct { int64_t t0_ns; double dt; HyStr unit; HyArray samples; } HyWaveform;       // unit.len == 0 — без единицы
typedef struct { int64_t t0_ns; double samplerate; const HyStr* channels; size_t channel_count;
                 uint32_t unit_size; const uint8_t* data; size_t len; } HyDigital;          // аннотации не передаются
typedef struct { uint32_t width, height, stride, format; int64_t timestamp_ns; uint64_t frame;
                 const uint8_t* data; size_t len; } HyImage;
struct HyValue {
  uint32_t kind;                 // HY_BANG=0, BOOL, INT, FLOAT, QUANTITY, SYMBOL, STRING, LIST, DICT,
                                 // ARRAY, WAVEFORM, DIGITAL, IMAGE, BYTES, TIMESTAMP, ERROR=15
  union {
    bool b; int64_t i; double f;
    struct { double value; HyStr unit; } quantity;
    HyStr str;                   // SYMBOL, STRING, BYTES (ptr/len — байты, не обязательно UTF-8)
    HyList list; HyDict dict; HyArray array;
    const HyWaveform* waveform; const HyDigital* digital; const HyImage* image;
    int64_t timestamp_ns;
    struct { HyStr message; HyStr source; } error;   // source.len == 0 — без источника
  } u;
};
```

Владение: **значение заимствовано на время вызова**. Хост → плагин (`on_input`, `on_attr`, `load_state`,
аргументы и атрибуты `create`): указатели смотрят прямо в буферы `hy::Value` — массивы, кадры и байты
читаются без копирования; сохранить дольше вызова — скопировать. Плагин → хост (`emit`, `emit_async`,
`save_state`): хост копирует значение до возврата из функции, плагин после возврата может освободить
свою память. Неизвестный вид от плагина — ошибка узла ``plugin sent a value of unknown kind N``, значение
не уходит. Аннотации `Digital` в v2 не передаются (теряются в обе стороны; запись в «Ограничениях»).

### Хост и тип узла

```c
typedef struct HyHost {
  uint32_t abi_version;
  void* ctx;                                                                 // первый аргумент функций ниже
  void (*emit)(void* ctx, uint32_t outlet, const HyValue* v);
  void (*post)(void* ctx, HyStr text);
  void (*error)(void* ctx, HyStr text);
  void (*set_status)(void* ctx, HyStr text);
  uint64_t (*schedule)(void* ctx, uint64_t delay_ns, uint64_t token);        // -> on_timer(token); id таймера
  void (*cancel)(void* ctx, uint64_t timer);
  bool (*emit_async)(void* ctx, uint32_t outlet, const HyValue* v);          // из любого потока; false — узла/движка нет
} HyHost;
typedef struct { void* instance; HyOwned ports_json; HyOwned error; } HyCreated;
typedef struct {
  HyStr name, category, description, args;
  void (*create)(const HyHost*, const HyValue* args, size_t nargs, const HyValue* attrs /* DICT */, HyCreated* out);
  void (*on_start)(void* instance);                                          // может быть NULL
  void (*on_input)(void* instance, uint32_t inlet, const HyValue* v);
  void (*on_timer)(void* instance, uint64_t token);                          // NULL — таймеры не нужны
  bool (*on_attr)(void* instance, HyStr name, const HyValue* v);             // NULL или false — узел пересоздаётся
  void (*save_state)(void* instance, void* sink, void (*put)(void* sink, const HyValue* state));  // NULL — нечего сохранять
  void (*load_state)(void* instance, const HyValue* state);                  // NULL — состояние не принимается
  void (*destroy)(void* instance);
} HyNodeType;
typedef struct { uint32_t abi_version; HyStr name, version; size_t node_count; const HyNodeType* nodes;
                 void (*free_str)(HyOwned); } HyPluginInfo;
// экспорт: uint32_t hy_plugin_abi_version(void);   const HyPluginInfo* hy_plugin_describe(void);
```

- `HyStr`/`HyOwned`, `ports_json` (`{"inlets":[PortSpec…],"outlets":[…]}`, формат 02 §3) и `error` из
  `create` — как в v1; `HyOwned` хост возвращает в `free_str`.
- `HyHost` один на экземпляр и живёт до конца `destroy`; `ctx` — объект хоста, привязанный к узлу.
- **Потоки** — как в v1: все вызовы в плагин — с потока планировщика, по одному на узел;
  `emit/post/error/set_status/schedule/cancel` — только внутри вызова в плагин и на его потоке (вне вызова —
  пропускаются); `emit_async` — из любого потока между `on_start` и концом `destroy` (доставка — новый каскад
  через `NodeSender`). Свои потоки плагин останавливает в `destroy`.
- **Таймеры** — таймеры движка (`Ctx::schedule_in`): логическое время, виртуальные часы в тестах; таймер
  отменяется при удалении и пересоздании узла.
- **`on_attr`** — `Node::on_attr`: `true` — применено на месте, иначе узел пересоздаётся.
- **Состояние** — см. ниже, `save_state` вызывает `put` не больше одного раза.

### Состояние узла переживает пересоздание (движок, X-29)
В `hy::Node` два новых метода: `std::optional<Value> save_state()` (по умолчанию пусто) и
`void load_state(Ctx&, Value)`. Когда движок **пересоздаёт** узел того же типа (`set_args`, `set_attr`
с `on_attr == false`, `apply_graph`, `recreate_nodes` — в том числе после перезагрузки плагина), он берёт
`save_state()` у старого экземпляра до его `on_stop` и отдаёт новому `load_state` перед `on_start`. Тип
сменился — состояние не переносится. Загрузка патча, удаление и добавление узла состояние не переносят и
в `.hyp` его не пишут. Узлы `nodes_std` пока ничего не сохраняют: поведение не меняется.

### Загрузка, выгрузка, горячая перезагрузка
- Загрузчик — `hy::plugin::Host` (на поток планировщика): `load(path)` — `dlopen(RTLD_NOW | RTLD_LOCAL)` через
  `hy::sys::DynLib`, проверка версии, регистрация фабрик (политика `Any`). Имя, занятое типом **другого**
  источника, пропускается с сообщением (как в v1).
- **Выгрузка по счётчику.** Каждая фабрика и каждый экземпляр держат `shared_ptr` на загруженную библиотеку;
  `dlclose` — когда уходит последний (после `destroy` последнего узла и замены фабрик). Плагин обязан к
  концу `destroy` остановить свои потоки (как в v1): иначе выгрузка небезопасна, и это ошибка плагина.
- **Горячая перезагрузка.** `Host` всегда открывает **временную копию** файла и удаляет её сразу после `dlopen`:
  `dlopen` того же пути вернул бы старую библиотеку, а перезапись загруженного `.so` на месте (`cp`) роняет процесс.
  `Host::reload_changed()` сравнивает время изменения и размер файла; вызывает его
  тот же поток раз в секунду, что перезагружает библиотеки патчей (`hyd run`, `hyd serve`). Изменённый файл
  копируется заново, открывается и проверяется; ошибка —
  старая версия остаётся, в журнал ``plugin <path>: reload failed: …``. Успех — фабрики плагина заменяются
  (исчезнувшие типы снимаются, новые добавляются), все узлы его типов пересоздаются с переносом состояния
  (`recreate_nodes`), старая библиотека выгружается, когда уходит последний её экземпляр. Временный файл
  удаляется сразу после `dlopen`.
- CLI: `--plugin FILE` (повторяемо), `HYDRIDAE_PLUGINS=a.so:b.so`, `hyd libs` перечисляет плагины; без
  `HY_WITH_PLUGINS` флаг игнорируется с предупреждением.

### C++ SDK
Заголовочный `hy/plugin_sdk.hpp` (зависит от `hy_plugin.h` и `hy::core`): узел — класс с `create`,
необязательными `on_start`, `on_input`, `on_timer`, `on_attr`, `save_state`, `load_state`; SDK по наличию методов
заполняет `HyNodeType` (отсутствующие — `NULL`) и переводит `HyValue` ⇄ `hy::Value`. Каждая экспортируемая функция
ловит `catch (...)` → ошибка узла. Макрос `HY_EXPORT_PLUGIN(name, version, (Type, "name", "category", "description", "args")…)`.

### Сборка плагина (найдено при реализации, M8-03)
- Плагин собирается с **`-fno-gnu-unique`**: символы `STB_GNU_UNIQUE` (статические переменные шаблонов и
  inline-функций, их порождает GCC) заставляют glibc никогда не выгружать библиотеку — ни выгрузки, ни перезагрузки.
- В плагин входит **своя копия `hy::core`** (`hy_plugin_core`: PIC, `-fvisibility=hidden`, `HY_CORE_IN_PLUGIN`):
  её таблица символов уничтожается при выгрузке, иначе каждая перезагрузка оставляла бы старую таблицу.
  Значения через границу ходят только как `HyValue`, поэтому две копии ядра не встречаются.
- Наружу видны только `hy_plugin_*` (`--exclude-libs,ALL`, `-Bsymbolic`). CMake-функция `hy_add_plugin`.

## Отвергнутые альтернативы
- **JSON, как в v1** — не проходит массивы и кадры; разбор на каждом сообщении.
- **`struct_size` для расширения без пересборки** — владелец выбрал строгую версию: меньше ветвлений в хосте,
  плагины всё равно собираются вместе с движком.
- **Статическая таблица портов** — порты не могли бы зависеть от аргументов (`pack 3`).
- **Передача владения буферами (zero-copy в обе стороны)** — счётчики ссылок через границу усложняют ABI;
  в сторону плагина копий и так нет, обратно — одна копия. Вернуться, если понадобится видео из плагинов.
- **Не выгружать никогда (v1)** — несовместимо с горячей перезагрузкой.

## Ограничения
- Аннотации `Digital` не передаются. Порядок ключей словаря — по байтам, как в `hy::Value`.
- Плагин — исполняемый код без песочницы (ADR-0010, раздел «Безопасность»). Плагин, не остановивший потоки в
  `destroy`, при выгрузке падает вместе с процессом: перезагрузка доверяет плагину.
- Артефакт собирается под каждую архитектуру (x86_64, aarch64).

## Последствия
- `+` Плагины обрабатывают сигналы, массивы и кадры без JSON; таймеры без своих потоков; правка атрибутов и
  перезагрузка `.so` не сбрасывают состояние узла.
- `+` Перенос состояния при пересоздании — общий механизм движка, им смогут пользоваться и встроенные узлы.
- `−` Любое изменение раскладки — новая версия, все плагины пересобираются.
- `−` Выгрузка опирается на дисциплину плагина с потоками.

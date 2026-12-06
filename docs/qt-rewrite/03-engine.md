# 03. Движок: `hy::engine`

Эталон: `rust:crates/hy-engine/src/{engine.rs,engine/subpatch.rs,node.rs,sched.rs,time.rs,metrics.rs,library.rs,docs.rs,testing.rs}`,
`rust:crates/hyd`, ADR-0002, ADR-0009. Модуль без Qt, без сети; все обращения — с потока планировщика (правило T1), кроме
`EngineHandle` и `NodeSender`.

Разделы: 1 API узла · 2 `Ctx` · 3 реестр · 4 время и очередь · 5 каскад · 6 циклы выполнения · 7 загрузка и установка ·
8 живые правки · 9 виджеты и «отводы» · 10 подпатчи · 11 шины и переменные · 12 библиотеки · 13 CLI `hyd` · 14 справка ·
15 тестовая обвязка · 16 метрики.

## 1. API узла

```cpp
using AsyncMsg = std::unique_ptr<AsyncPayload>;           // struct AsyncPayload { virtual ~AsyncPayload() = default; };

class Node {                                              // живёт в потоке планировщика
 public:
  virtual ~Node() = default;
  virtual void on_start(Ctx&) {}                          // после создания и подключения (и после загрузки патча)
  virtual void on_input(Ctx& ctx, std::size_t inlet, Value v) {      // по умолчанию: слот + политика
    if (ctx.accept(inlet, std::move(v))) fire(ctx, inlet);
  }
  virtual void fire(Ctx&, std::size_t /*inlet*/) {}       // политика сказала «считай»
  virtual void on_timer(Ctx&, std::uint64_t /*token*/) {}
  virtual void on_async(Ctx&, AsyncMsg) {}                // сообщение от IoTask/потока (NodeSender)
  virtual void on_named(Ctx&, std::string_view /*bus*/, Value) {}   // значение по шине (send/receive)
  virtual bool on_attr(Ctx&, std::string_view, const Value&) { return false; }  // true — применено на месте
  virtual void on_stop() {}                               // перед уничтожением
  virtual void on_ui(Ctx&, Value) {}                      // пользователь тронул виджет
  virtual std::optional<Value> ui_state() { return std::nullopt; }  // вызывается вне колбэков, ≤ 1 раза за кадр клиента
};
```

Правила (**ДОЛЖНЫ**): обработчики не блокируются и не делают IO; ошибки — через `ctx.error`; значения во входе `on_input`
уже прошли `PortType::coerce` порта; `Node` — не копируемый; исключение из любого метода перехватывается движком
(T7) и становится ошибкой узла с текстом `what()`.

```cpp
struct Subpatch { std::shared_ptr<const Graph> graph; std::size_t copies = 1; bool select = false; };

struct Instance {                                         // результат фабрики
  std::unique_ptr<Node> node;
  Ports ports;
  Policy policy = Policy::HotCold;
  std::optional<std::string> widget;                      // "slider", "chart", … — для узлов-виджетов
  std::optional<Subpatch> subpatch;                       // для прокси
};

class NodeFactory { public:
  virtual const NodeDoc& doc() const = 0;
  virtual std::expected<Instance, std::string> create(std::span<const Value> args, const Attrs& attrs) const = 0; };
```

Порты зависят от аргументов (`pack 0 0 0`, `unpack`, `trigger`, `route`, `select`, `menu`, `radio`, `gate`, `chart`, …): фабрика
возвращает `Instance` вместе с `ports`. Прокси без собственной логики — `Proxy : Node {}` (ничего не делает).

## 2. `Ctx` — что узел может делать

Все методы валидны только внутри вызова колбэка.

| Метод | Семантика |
|---|---|
| `node_id()` | id узла (для скрытых — id ≥ `0x8000_0000`) |
| `now()` | логическое время каскада (`Time`, нс от старта) |
| `wall_time()` | `Timestamp` = `wall_base + now` |
| `ports()` | порты этого узла |
| `input(i)`, `input_f64(i)` | последнее значение во входе `i` (слот), `nullopt`, если ещё не приходило |
| `set_input(i, v)` | положить в слот без срабатывания (начальные значения из аргументов) |
| `accept(i, v)` | положить `v` в слот `i`, поставить «свежее»; вернуть, нужно ли звать `fire` (см. ниже) |
| `emit(outlet, v)` | добавить значение на выход; доставка после возврата колбэка |
| `send_bus(name, v)` | добавить значение шине (слушателям); порядок — вместе с `emit` |
| `listen(name)` / `unlisten(name)` | подписка на шину; действует до удаления/пересоздания узла |
| `var(name)` / `set_var(name, v)` | общая переменная (узел `value`); живёт до загрузки нового патча |
| `schedule_at(t, token)` / `schedule_in(d, token)` | таймер → `on_timer(token)` как начало нового каскада; прошлое зажимается до `now`; возвращает `TimerId` |
| `cancel(timer)` | отмена таймера |
| `post(text)` | строка в журнал движка (`EngineEvent::Log` с этим узлом) |
| `error(msg)` | пометить узел ошибкой; **одинаковый текст подряд сообщается один раз** |
| `clear_error()` | снять ошибку (событие `NodeOk`, если ошибка была) |
| `set_status(text)` | короткий статус под узлом; тот же текст — без события; `""` снимает |
| `ui_changed()` | пометить состояние виджета изменённым |
| `sender()` | `NodeSender` — потокобезопасный дескриптор (id, generation, inbox) |
| `spawn(unique_ptr<IoTask>)` | запустить IO-задачу в `IoRuntime`; отменяется при удалении узла; без рантайма — `error("engine has no async runtime")` и `false` |

`accept(i, v)`: если `i` вне диапазона — `false`. Иначе слот ← `v`, `fresh[i] = true`, затем по политике:

- `Any` → `true`;
- `HotCold` → `ports.inlets[i].hot`;
- `AllReady` → если `fresh` у **всех** входов, сбросить все `fresh` и вернуть `true`; иначе `false`.

`NodeSender::send(unique_ptr<AsyncPayload>)` → `false`, если движок уничтожен. Сообщение доходит до `on_async` в новом каскаде, если
узел жив и его `generation` не изменился (иначе молча отбрасывается).

## 3. Реестр

```cpp
class Registry {
 public:
  void register_factory(std::shared_ptr<const NodeFactory>);   // под именем и всеми алиасами; позднее перекрывает раннее
  void add(NodeDoc doc, std::function<std::expected<Instance,std::string>(span<const Value>, const Attrs&)> create);
  std::shared_ptr<const NodeFactory> get(std::string_view name) const;     // по имени или алиасу
  void remove(std::string_view name);                                      // и все алиасы этой фабрики
  std::vector<const NodeDoc*> docs() const;                                // каждый тип один раз, по имени
  auto names() const;                                                      // все имена и алиасы (автодополнение)
};
```

Тип узла — произвольная строка (`+`, `array.fft`, `lib/abs`, `__probe`). Типы, начинающиеся с `__`, служебные: клиентам не показываются.

## 4. Время и очередь событий

- `Time` — `uint64` наносекунд от старта движка; монотонно не убывает. `Time::from_millis`, `from_duration`, `as_millis_f64`,
  арифметика с насыщением. `millis(double ms)` → `duration` (отрицательные и не-конечные → 0).
- Очередь — min-куча по ключу `(time, seq)`; `seq` — сквозной счётчик с 1; события одного времени идут в порядке постановки (FIFO).
- Записи: `Timer{node, generation, token, id}` и `Deliver{to: PortRef, value}`. `TimerId` = `seq` записи.
- `timer(time, …)` и `deliver(time, …)` зажимают `time` снизу до `now`.
- Отмена таймера — множество `cancelled`; отменённая запись отбрасывается лениво при выборке (`peek_time`).
- `wall_time(now) = wall_base + now`, где `wall_base = Timestamp::now()` в момент создания планировщика.

Часы: `ClockMode::Real` (логическое время следует `steady_clock`) и `ClockMode::Virtual` (время двигают только `run_until`/`advance`).

**Внешнее событие** получает логическое время, равное реальному на момент выборки из inbox, но не меньше текущего `now`
(`now = max(now, real_now)`); в виртуальном режиме `now` при выборке inbox не меняется.

## 5. Каскад (нормативный алгоритм)

Состояние: `routes: map<PortRef, vector<PortRef>>` (выход → цели в порядке fan-out), `slots: map<NodeId, Slot>`, `buses`, `vars`, `stack`.

```
cascade(origin, emits):                 # emits — результат колбэка узла origin
    stack.clear()
    push_emits(origin, emits, stack)
    run_stack(stack)

push_emits(from, emits, stack):
    base = len(stack)
    for e in emits:                                      # в порядке вызовов ctx.emit / ctx.send_bus
        if e is Out(outlet, v):
            if outlet >= n_outlets(from): error(from, "internal: emit to nonexistent outlet {outlet}"); continue
            port = (from, outlet)
            for tap in taps[port]: tap_values[tap] = v   # «отводы» подписок клиентов: последнее значение
            for t in routes[port]: stack.push(Port(t, v))
        elif e is Bus(name, v):
            for node in buses[name] (по возрастанию id): stack.push(Bus(node, name, v))
    reverse(stack[base:])                                # чтобы первое выданное/первое соединённое лежало сверху

run_stack(stack):
    metrics.cascades += 1; deliveries = 0
    while stack not empty:
        d = stack.pop(); deliveries += 1
        if deliveries > limits.max_deliveries or len(stack) >= limits.max_stack:
            metrics.aborted_cascades += 1
            error(d.node, "cascade aborted after {deliveries} deliveries (stack {len(stack)}): feedback loop?")
            stack.clear(); break
        if d is Port(to, v) and (targets := redirect(to)) is not None:      # вход прокси → inlet-узлы внутри
            for t in reversed(targets): stack.push(Port(t, v)); continue
        (node, emits) = d is Port ? (to.node, deliver(to, v)) : (d.node, invoke(d.node, on_named(name, v)))
        push_emits(node, emits, stack)
        metrics.max_stack = max(metrics.max_stack, len(stack))
    metrics.deliveries += deliveries

deliver(to, v):
    spec = slot(to.node).ports.inlets[to.port]            # нет порта: error("no inlet N"), без вызова
    coerce v to spec.ty                                    # ошибка типа: error(to.node, "inlet {i} `{name}` expects {expected}, got {actual}")
    return invoke(to.node, on_input(inlet, v'))            # без вызова при ошибке; каскад продолжается
```

Свойства, которые **ДОЛЖНЫ** выполняться (из ADR-0002):

1. Глубинный порядок: каждая доставка обрабатывается вместе со всем своим поддеревом, прежде чем начнётся следующая.
2. Порядок выданных значений — порядок `emit`; порядок целей одного выхода — по `order` соединений.
3. Нет повторного входа: обработчик узла не вызывается, пока он не вернулся; обратная связь в тот же узел доставляется после возврата.
4. Все сообщения одного каскада имеют одно логическое время.
5. Лимиты по умолчанию: `max_deliveries = 100 000`, `max_stack = 10 000`.
6. Узел без слота (удалён во время каскада) молча пропускается.

`invoke(id, f)` создаёт `Ctx` на узле, вызывает `f(node, ctx)` под `try/catch` (T7) и возвращает накопленные `Emit`.

## 6. Циклы выполнения

```cpp
void run_until(Time t);                       // виртуальные часы: без сна
void advance(std::chrono::nanoseconds d);     // run_until(now + d)
std::optional<Time> next_event_time();        // время ближайшего живого события (отменённые таймеры отбрасываются); им шагает `hyd trace`
void set_wall_base(Timestamp base);           // wall-время нулевого логического времени (по умолчанию «сейчас»); для воспроизводимых трасс
void run_realtime(const std::atomic<bool>& stop, std::function<void(std::vector<EngineEvent>)> on_events);
```

`run_until(t)`: повторять { `drain_inbox()`; взять из очереди событие со временем ≤ `t`; `now = max(now, event.time)`; `dispatch` }, пока такие
есть; затем `now = max(now, t)`.

`dispatch`: `Timer` — если у узла тот же `generation`, вызвать `on_timer(token)` и выполнить каскад; `Deliver` — каскад от доставки.

`run_realtime`: пока не `stop`:
1. `real = real_now()`; для каждого события со временем ≤ `real`: `late = real_now() − event.time` (с насыщением) → `metrics.lateness.record(late)`;
   `now = max(now, event.time)`; `dispatch`.
2. `drain_inbox()`; если есть события движка — отдать `on_events(drain_events())`.
3. `wait = min(peek_time − real_now (или max_idle), max_idle)`. Если `wait > spin` — ждать на `condition_variable` inbox `wait − spin`;
   при поступлении сообщения: `now = max(now, real_now)`, обработать его. Иначе `wait > 0` — активно ждать (`yield`) до дедлайна.
4. По выходе — отдать накопленные события.
   Значения по умолчанию: `spin = 50 мкс` (в Rust — 300 мкс), `max_idle = 50 мс` (чтобы проверять `stop`). На Linux поток планировщика при входе ставит себе `prctl(PR_SET_TIMERSLACK, 1)`: ожидание с таймаутом просыпается с точностью до микросекунд, а не с запасом ядра 50 мкс, поэтому короткого `spin` хватает. При 300 мкс `metro 1` держал занятым ≈ 30 % ядра одним ожиданием (замер 2026-12-03: `hyd run` 32 % → 8 %; `hy-bench metro-jitter`: среднее опоздание < 1 мкс как и было, ни одного > 500 мкс; редкие пики 150–490 мкс стали чаще).

`drain_inbox` обрабатывает все сообщения очереди `InboxMsg`:
- `Async{node, generation, msg}` → если `generation` совпал: `on_async` и каскад;
- `Send{to, value}` → каскад от доставки в порт;
- `Call(move_only_function<void(Engine&)>)` → выполнить между каскадами (правки графа, hub, подписки).

`EngineHandle` (потокобезопасный, копируемый): `send(PortRef, Value) -> bool`, `call(fn) -> bool`.

## 7. Загрузка, установка, заглушки

`LoadReport load(Patch)`: остановить все слоты (`on_stop`, отмена задач), очистить `buses`, `vars`, скрытые узлы, `pending_start`; сохранить патч; для каждого узла
`install(def)` (проблемы собираются как `"{id}: {problem}"`, где `id` печатается как `#N`); соединения с несуществующими портами **удаляются** с
сообщением `dropped connection {from.node}:{from.port} → {to.node}:{to.port} (no such port)` (в `{…}` id печатается как `#N`); перестроить маршруты;
`start_nodes(все id)`. Проблемы не фатальны.

`install(def)`:
1. Прокси: тип `p` → `Instance{Proxy, ports(sub), subpatch{sub, 1, false}}`; тип `clone` — раздел 10.2. Иначе — `registry.get(def.ty)->create(args, attrs)`.
2. Ошибка фабрики → **заглушка** + проблема ``cannot create `{def.text()}`: {e}``; неизвестный тип → заглушка + ``unknown node type `{ty}` ``.
   Заглушка — узел с политикой `Any`, который ничего не делает; число входов и выходов выводится из соединений (`max(port)+1` по соединениям документа и скрытым),
   порты `0,1,…` типа `Any`, горячие. `args`/`attrs` хранятся в документе и пишутся обратно без изменений.
3. `@policy` в атрибутах (`hot_cold|all_ready|any`) переопределяет политику; неверное значение — проблема ``invalid @policy `{v}` ``.
4. `install_instance`: новый `generation` (глобальный счётчик, оборачивается); узел-виджет попадает в `ui_dirty`; ошибка создания — событие `NodeError`;
   замена прежнего слота: снять его шины (`unlisten_all`), если у прежнего была ошибка, а у нового нет — событие `NodeOk`; прежний `stop()` (`on_stop` + отмена задач).
5. Если у экземпляра есть `subpatch` — `expand` (раздел 10); иначе скрытые дети узла удаляются.

`start_nodes(ids)`: объединить `ids` и `pending_start` без повторов; **сначала** вызвать `on_start` у всех, **затем** выполнить каскад каждого
(чтобы ни один узел не получил данные до своего старта; пример — `metro @autostart` при загрузке).

## 8. Живые правки (между каскадами)

| Метод | Поведение |
|---|---|
| `add_node(def)` | id из графа; `install`; `start_node`; возвращает id |
| `add_node_text(text, pos)` | `parse_box` → `NodeDef` → `add_node` (ошибка текста — `EngineError::Text`) |
| `add_instance(def, instance)` | узел с готовым экземпляром (пробы, встроенные узлы) |
| `remove_node(id)` | удалить из графа, скрытых детей, `forget(id)`, слот (`stop`), перестроить маршруты; возвращает `NodeDef` |
| `connect(from, to)` | `check_ports` (иначе `no node #N` / `node #N has no outlet P` / `node #N has no inlet P`), `Graph::connect`, перестроить маршруты |
| `disconnect`, `reorder(from, to, index)`, `move_node(id, pos)` | прямые обёртки над графом (+ перестройка маршрутов) |
| `set_args(id, args)` | заменить аргументы, `recreate(id)`; возвращает отброшенные соединения |
| `set_attr(id, name, value)` | записать в граф; `policy` — применить сразу (неверное значение → ошибка на узле); иначе `on_attr`; не обработано → `recreate` |
| `recreate(id)` | `install` из текущего определения; удалить соединения, которых уже нет в портах; перестроить маршруты; `start_node` |
| `apply_graph(target)` | см. ниже |
| `set_meta(meta, panel)` | заменить метаданные без касания узлов |
| `recreate_nodes(pred)` | пересоздать узлы (и скрытые), подходящие под предикат (перезагрузка библиотек); вернуть id |

**`apply_graph(target) -> vector<string>`** — сверка рабочего патча с целевым графом минимальными изменениями; на ней стоят undo/redo,
вставка и все правки клиентов:
1. Удалить узлы, которых нет в `target` (`remove_node`).
2. Для каждого узла `target`: нет в рабочем — вставить с тем же id (`insert_node`) и добавить в `to_start`; есть — сравнить: если изменились
   `ty`, `args` или `sub` — заменить определение и добавить в `to_start` (пересоздать); если изменились только `attrs` — заменить определение, запомнить `(id, старые, новые)` в `attr_changes`; иначе
   просто заменить определение (позиция, панель).
3. **До** установки узлов привести соединения к целевым: удалить лишние, у существующих выставить `order`, добавить недостающие (заглушки выводят порты из них).
4. `install` для `to_start` (проблемы → `"{id}: {problem}"`).
5. Удалить соединения с несуществующими портами (проблема `dropped connection … (no such port)`), перестроить маршруты.
6. Для каждого `attr_changes`: `apply_attrs(id, old, new)`; если вернула `false` — `install` заново и добавить в `to_start`.
7. `start_nodes(to_start)`; вернуть проблемы.

Нетронутые узлы **сохраняют состояние** (счётчики, метрономы) — это обязательно.

`apply_attrs(id, old, new) -> bool`: если у `old` есть ключ, которого нет в `new` (кроме `size`), → `false` («пересоздать с умолчаниями»). Иначе для
каждого изменившегося атрибута (кроме `size`, который узлу не передаётся никогда): `policy` — применить к слоту (неверное — `false`); остальные —
`on_attr`, затем каскад выданного; `false` от узла → `false`.

## 9. Виджеты и «отводы»

- `ui_input(id, value)` → `on_ui` + каскад. `ui_state(id)` → `Node::ui_state()`. `take_ui_updates()` → состояния узлов из `ui_dirty` (множество очищается).
  `all_ui_states()` — состояния всех узлов-виджетов (новый клиент). Узел-виджет попадает в `ui_dirty` при установке.
- `tap(outlet) -> TapId`: наблюдатель выхода. Для прокси регистрируется на `emission_ports` (раздел 10). `take_tap_values()` отдаёт последнее значение каждого
  отвода, видевшего значение с прошлого вызова. `untap(id)`.
- События движка: `Log{node?, text}`, `NodeError{node, message}`, `NodeOk{node}`, `NodeStatus{node, status?}`; `drain_events()` пропускает их через
  `propagate` (ошибки скрытых узлов поднимаются на корневой экземпляр).

## 10. Подпатчи, абстракции, `clone`

Нормативно: ADR-0009; код — `rust:crates/hy-engine/src/engine/subpatch.rs`. Константы: `HIDDEN_BASE = 0x8000_0000`, `MAX_DEPTH = 16`, `MAX_COPIES = 256`.

### 10.1. Прокси и скрытые узлы

- Прокси имеет порты вложенного графа (`ports(sub)`) и **не исполняется**. Узлы вложенного графа ставятся в движок как **скрытые узлы** с id от
  `HIDDEN_BASE` вверх; соединения графа попадают в `hidden.conns[owner]` с движковыми id.
- `Hidden`: `ids: map<(owner, copy, local) → engine id>`, `info` (обратное), `instances: map<(owner, copy) → #0>` (счётчик `#0` с 1),
  `defs` (определение, с которым узел установлен), `children[owner]`, `conns[owner]`, `next_id`, `next_instance`.
  **Id скрытого узла стабилен**, пока жив экземпляр-владелец (даже если узлы вокруг правятся); `forget(owner)` освобождает при окончательном удалении.
- `rebuild_routes`: взять все соединения документа и все скрытые, отсортировать по `(from, order, to)`; для каждого `c` и каждого `p` из
  `emission_ports(c.from)` добавить `c.to` в `routes[p]`.
- `emission_ports(p)`: если `p.node` — прокси и у него есть выход `p.port` → порты 0 всех `outlet`-узлов внутри (по копиям); иначе `{p}`.
  То есть соединение, выходящее из прокси, на самом деле начинается у `outlet` внутри — сообщение пересекает границу **без планирования**.
- `redirect(to)`: если `to.node` — прокси: `k = to.port − offset` (если отрицательно — не перенаправлять: это собственный вход `target` у `clone`);
  `per_copy = links.inlets[k]`; при `select` (clone) берётся `slot.inputs[0]` как `to_i64_lossy`: значение ≥ 1 выбирает копию `s−1` (если есть),
  иначе — все копии. Возвращает порты 0 соответствующих `inlet`-узлов (первая копия — первой). Узлы `inlet`/`outlet` сами просто передают вход на выход.
- Номера входов/выходов прокси берутся из `interface(sub)` (слева направо по `pos.x`, при равенстве — по id).

### 10.2. Раскрытие экземпляра (`expand`)

1. Если `depth(owner) ≥ MAX_DEPTH` — снять детей, ошибка `nested more than 16 levels deep: is the abstraction recursive?`.
2. Подстановка аргументов (`Subst`) нужна для всего, кроме `p` (у `p` своих аргументов нет, он разделяет подстановку объемлющей абстракции — вложенные
   `p` получают уже подставленный граф через `subst_graph`). Аргументы: для `clone` — `args[2..]`, иначе `args`.
3. Для каждой копии `copy ∈ [0, copies)`: `#0 = hidden.instance(owner, copy)`, `#i = copy+1`, `#n = copies`; каждый узел графа → `NodeDef` со скрытым id, `panel = nullopt`,
   подставленными `args`/`attrs`/`sub`; соединения переписываются на скрытые id, `order` сохраняется.
4. `reconcile(owner, desired, conns)`: детей, которых больше нет, остановить (`drop_node` рекурсивно); `children[owner] = ids`; `conns[owner] = conns` — **до**
   установки (заглушки выводят порты из них); каждый узел: если слот есть и сохранённое определение равно (`ty`, `args`, `attrs`, `sub`) — **не трогать** (состояние сохраняется),
   иначе `install` и `pending_start`; проблемы формата `inside, node #L: …`. Затем отбросить внутренние соединения с несуществующими портами (проблема
   `dropped N inner connection(s): no such port`).
5. Недостающие аргументы: проблема `argument #1, #2 not given (read as 0)`.
6. Посчитать `links_for(owner, subpatch)` и перестроить маршруты. Проблемы — в ошибку экземпляра (его ящик показывает `inside: …`).

`clone <count> <abstraction> [args…]`: `count ∈ 1..=256`, иначе ``clone <count 1..256> <abstraction> [args…]``; имя абстракции обязательно; фабрика абстракции
ищется в реестре (``unknown abstraction `{name}` ``; не абстракция — ``` `{name}` is not an abstraction ```). Порты: первый вход `target` (`Int`, холодный, «0: every copy, k: only copy k»),
затем входы абстракции; выходы — выходы абстракции (сливаются по копиям).

### 10.3. Ошибки и области (для клиентов)

- `propagate(events)`: ошибка скрытого узла `NodeError(h, m)` порождает дополнительное `NodeError(root, "inside: m")` на корневом экземпляре (если текст другой);
  `NodeOk(h)` снимает `inside:` с корня, когда внутри ошибок не осталось.
- `local_path(id)`: `[id]` для узла документа; `[p, inner]` для узла внутри `p` (копия 0); `nullopt` для чужих копий. `visible_id(owner, local)`: id движка узла `local` графа, которым владеет
  `owner` (копия 0); `owner_of(id)` — кто держит скрытый узел. Клиенты видят **id движка**; hub переводит в локальные только для правок.

## 11. Шины и переменные

- `send name` → `ctx.send_bus(name, v)` всем `receive name` (`buses[name]` — упорядоченное по id множество), без провода. Порядок доставки — вместе с `emit` колбэка, затем слушатели по возрастанию id.
- Имя шины — аргумент или приходит на правый вход; `receive` слушает и выдаёт принятое на выход 0.
- `value name` — общая переменная: `bang` читает (выдаёт значение, `0` если не задано), всё остальное записывает без выдачи. Переменные и шины очищаются при `load`.
- Локальные имена — через `#0` внутри абстракции (`send #0-level`).
- Пересоздание узла снимает все его подписки на шины.

## 12. Библиотеки абстракций

Нормативно: ADR-0009 и `rust:crates/hy-engine/src/library.rs`.

- **Пути поиска**: `--lib DIR` (повторяемо), `HYDRIDAE_LIB_PATH` (разделитель `:`), по умолчанию `./libs`, если есть.
- В каталоге поиска: `name.hyp` → абстракция `name`; подкаталог без манифеста → пространство имён (`dir/name`); подкаталог с `hylib.toml` → **библиотека**, типы `<имя библиотеки>/<путь без .hyp>`.
  `.hyp` рекурсивно, отсортированно; файлы с именем на `_` — приватные, пропускаются.
- **`hylib.toml`**: поля `name` (по умолчанию имя каталога), `version` (по умолчанию `0.0.0`), `description`, `requires = ["имя требование", …]`; неизвестные поля — ошибка.
  Запись `requires`: имя до первого пробела, остальное — требование (пусто = `*`).
- **Версии**: `major.minor.patch`, недостающие части 0, суффикс после `-`/`+` игнорируется; не-число — ошибка ``` `{s}` is not a version ```.
- **Требования**: компараторы через запятую (все должны выполняться): `>=`, `>`, `<=`, `<`, `=`, `^` (совместимо: `^1.2` → `>=1.2.0 <2.0.0`; `^0.2` → `>=0.2.0 <0.3.0`; `^0.0.3` → `>=0.0.3 <0.0.4`),
  `~` (`~1.2` → `>=1.2.0 <1.3.0`), `*` (любая); «голая» `1.2` = `^1.2`.
- **Разрешение** (`resolve`): одно имя в двух местах — побеждает первое (второе отключается: ``another library `X` earlier in the search path shadows it``); неудовлетворённые требования отключают библиотеку
  с причиной (``requires `dep req`, which is not installed``, ``requires `dep`, which is not loaded``, ``requires `dep req`, found version V``), повторять, пока есть изменения; циклы — отключить участников
  (``is part of a dependency cycle``, общая проблема ``libraries require each other: a, b``). Остальное загружается.
- Имя, занятое встроенным узлом, **не перекрывается** (предупреждение).
- Абстракция — фабрика, создающая прокси с графом файла (`meta.args` — синтаксис аргументов для палитры); `NodeDoc`: категория — имя библиотеки или `abstraction`,
  описание — `meta.description` (пусто → `abstraction from <путь к файлу>`). Нечитаемый файл — проблема `{путь}: {ошибка}`, имя не регистрируется; повтор имени —
  ``{путь}: `{имя}` is already defined by an earlier file``; занятое встроенным узлом — ``{путь}: `{имя}` is the name of an existing node type and is skipped``;
  отключённая библиотека — ``library `{имя}` is not loaded: {причина}``.
- **Горячая перезагрузка**: опрос раз в секунду «подписи» (mtime всех `.hyp` и манифестов); при изменении — повторное сканирование, перерегистрация изменившихся, `recreate_nodes` для экземпляров
  (в т. ч. вложенных), исчезнувшие становятся заглушками; hub рассылает `NodeTypes` и свежий снимок.
- `hyd libs` печатает найденные библиотеки, абстракции, отключённые (с причиной) и загруженные плагины.

## 13. CLI `hyd`

Глобальные флаги: `--lib DIR` (повторяемо), `--plugin FILE` (повторяемо; `HYDRIDAE_PLUGINS=a.so:b.so`).
Реальное время `run` и `serve` (X-47, [01 §2](01-architecture.md)): `--rt auto|on|off` (`HYD_RT`), `--rt-prio N`, `--rt-cpu N`, `--mlock` / `--no-mlock`; неверное значение — код 2 (`error: --rt: expected off, auto or on, got 'x'`), отказ системы — предупреждение. `serve` пишет в журнал `realtime: scheduler thread SCHED_FIFO 49, memory locked (PREEMPT_RT kernel 6.18…)` или `realtime: off (not a PREEMPT_RT kernel; --rt on to force it)`; `run --stats` — ту же строку после метрик.

| Команда | Поведение |
|---|---|
| `run PATCH [--duration S] [--stats]` | загрузить; предупреждения `warning: …` в stderr; `ClockMode::Real`; журнал `print` — stdout построчно; ошибка узла — stderr `error #N: msg`; статус — stderr `status #N: s`; Ctrl-C или `--duration` останавливают; `--stats` — метрики в stderr |
| `serve [PATCH] [--listen ADDR] [--root DIR] [--token T/HYD_TOKEN] [--trust NETS/HYD_TRUST] [--fresh] [--session FILE] [--viewers-control]` | движок + сервер сессии; по умолчанию `127.0.0.1:7477`, `--root .`; предупреждения: вне `--root`; нет токена на не-loopback адресе: `warning: listening on {addr} without a token: anyone in the network can edit`; строка `hyd {version} listening on ws://{addr} (root {root})` в stderr |
| `check PATCH` | загрузить на виртуальных часах; проблемы построчно `{path}: {problem}`; иначе `{path}: ok ({n} nodes, {m} connections)`; код 1, если были проблемы |
| `fmt PATCH [--check]` | записать каноническую форму; `{path}: rewritten`; при `--check` — `{path}: not canonical` и код 1 |
| `docs [--out F] [--patches DIR]` | справочник Markdown и help-патч на каждый узел |
| `libs` | см. выше |
| `list-nodes [--category C]` | по категориям, `[cat]`, затем `  имя (алиасы) синтаксис` и с отступом 6 пробелов описание |

**Сессия `hyd serve`** (X-46, владелец 2026-12-06). Движок держит копию своей сессии — `SavedSession` (`hy::hub`, JSON `{"format":"hydridae.session", "boot", "path", "dirty", "patch": "<текст патча>", "widgets": [{"node":[id…],"value":V}…]}`): документ с несохранёнными правками, его путь, значения входных виджетов (как пресет, 02 §7.1) и `boot` — `/proc/sys/kernel/random/boot_id` на момент записи. Файл — `--session FILE`, иначе `$XDG_STATE_HOME/hydridae/session-<FNV-1a(канонический root + "|" + listen)>.json` (`~/.local/state`, если переменная пуста; у службы — дом `HYD_USER`). Пишется раз в 3 с, если изменился (текст собирает поток движка, пишет поток Qt), и при остановке (после остановки потока движка); запись атомарная: временный файл, `fsync`, `rename`, `fsync` каталога — обрыв питания оставляет старую или новую копию. **При старте** (без `--fresh`) копия, если есть, берётся **вместо `PATCH`**: документ с несохранёнными правками — из копии, сохранённый — снова из своего файла (он мог измениться); значения виджетов — **только если `boot` тот же** (перезапуск службы), и только показываются (`Engine::ui_restore`: `on_ui`, отправленное узлом отбрасывается — моторы и нагреватели сами не включаются); после перезагрузки машины виджеты — с начальных значений. Строка журнала: `session resumed from <файл>: <путь> [, unsaved edits], widget values restored | the machine rebooted: widgets from their initial values`; копия, которая не читается, — `session not resumed (…): <причина>` и старт с `PATCH`. Тесты, запускающие `hyd serve`, дают `--fresh` и свой `XDG_STATE_HOME`.


Коды выхода: 0 — успех; 1 — `check`/`fmt --check` нашли проблему; 2 — ошибка выполнения (`error: …` в stderr). Все сообщения — как в Rust-версии
(`rust:crates/hyd/src/main.rs`), на них опираются скрипты.

## 14. Генерация справки (`hy::engine::docs`)

Нормативно воспроизводит `docs/nodes.md` и `examples/help/*.hyp` **без diff** (CI `docs-in-sync`). Алгоритм — `rust:crates/hy-engine/src/docs.rs`:

- `describe(reg, doc)`: создать экземпляр фабрики с пустыми аргументами; не вышло — с «примерными» (по одному `Int(1)` на каждое обязательное `<…>` вне `[...]`); порты экземпляра — в справку; не создался — «Ports depend on the arguments.».
- `collect` сортирует по `(категория, имя)`; `markdown` — формат: заголовок `# Node reference`, строка «N node types in K categories…», абзац про hot/cold, список категорий с числом и якорем, затем по категориям: список имён, и по узлу
  `### \`имя\``, строка синтаксиса, `Also:` с алиасами, описание, таблицы **Inlets**/**Outlets** (`escape`: `|` → `\|`, перевод строки → пробел) или «No inlets or outlets.». Текст и пробелы — побайтно как в эталоне.
- `help_patch`: узел в `(40, 110)` с примерными аргументами; источник на первый вход: `bang` для `Bang`, `float 1` для `Any/Number/Int/Float/Bool`, иначе без источника, в `(40, 40)`; по `print <узел>.<имя выхода>` на каждый выход в `(40 + 140·i, 190)`;
  `meta.name = "<имя> help"`, `meta.description = описание`. Имя файла — `file_name(type)`: допустимое как есть; `/` → `__`; иначе `op_` + части (`+` → `plus`, `<=` → `op_lt_eq`).
- Библиотека `./libs` (Python-узлы `lab.*`) участвует в генерации (категория `python`), поэтому CI запускает `docs` из корня репозитория с включённым Python.

## 15. Тестовая обвязка `hy::engine::testing`

Обязательна: на ней портируются все тесты узлов.

```cpp
class Harness {                                  // виртуальные часы
 public:
  explicit Harness(Registry);
  Engine engine;
  NodeId add(std::string_view box);              // исключение на ошибке разбора; неизвестный тип → заглушка
  void connect(NodeId from, int outlet, NodeId to, int inlet);
  Probe probe(NodeId, int outlet);               // узел типа "__probe", политика Any, вход Any; метка в журнале "N:outlet"
  void send(NodeId, int inlet, Value);  void bang(NodeId);
  void advance_ms(std::uint64_t);
  std::vector<std::pair<std::string, Value>> journal();   // все приходы в пробы по порядку; очищает
  std::vector<std::string> logs();  std::vector<EngineEvent> events();
  std::optional<std::string> error(NodeId);
};
Probe probe(Engine&, NodeId, int outlet);        // для реального времени
std::vector<EngineEvent> run_until(Engine&, std::chrono::milliseconds timeout, std::function<bool()> done);
```

`Probe`: `values()`, `times_ms()`, `take()`, `len()`, `is_empty()`. Узлы `__probe` скрыты от клиентов (имена на `__` не попадают в снимки).

## 16. Метрики

`Metrics { cascades, deliveries, aborted_cascades, max_stack, lateness: Jitter }`; `Jitter { count, total, max, buckets[7] }` с границами
`50 мкс, 100 мкс, 500 мкс, 1 мс, 5 мс, 10 мс` и открытым последним ведром; корзина — первая, где `late ≤ граница`. Вывод `--stats` (stderr), формат строк — как `Display` Rust-версии
(`cascades: N, deliveries: N, aborted: N, max stack: N` / `timed events: N, lateness mean D, max D` / строки диапазонов). **Отличие от Rust:** к метрикам добавляется профайл узлов
(время в обработчике по узлам: счётчик, сумма, максимум; включается `--profile`), он выставляется клиенту (M11, H-903).

# 04. Протокол, hub, сервер, клиентская сессия

Эталон: `rust:crates/hy-protocol/src/lib.rs`, `rust:crates/hy-server/src/{lib.rs,hub.rs}`, `rust:crates/hy-editor/src/{session.rs,net.rs}`, ADR-0001.
Модули: `hy::protocol` (типы + кодек), `hy::hub` (логика сессий, без сокетов), `hy::server` (Qt-транспорт), `hy::client` (сессия клиента, без сокетов),
`hy::client_qt` (Qt-транспорт клиента).

Разделы: 1 транспорт · 2 кодирование postcard · 3 каталог сообщений · 4 рукопожатие и роли · 5 запросы · 6 снимки и диффы ·
7 подписки и потоки значений · 8 очередь отправки · 9 клиентская сессия · 10 безопасность · 11 тесты.

## 1. Транспорт

- WebSocket (RFC 6455), **только бинарные кадры**; один `ClientMsg`/`ServerMsg` на кадр; текстовые кадры игнорируются. TCP_NODELAY.
- Порт по умолчанию `7477`; адрес клиента — `host:port` (схема `ws://` подставляется).
- Первое сообщение клиента — `Hello`, ждём не дольше **5 с**; иначе закрыть. Не `Hello` первым — закрыть.
- Лимит размера сообщения — не меньше 64 МиБ (снимок большого патча, кадры видео, массивы).
- Шифрование: по умолчанию нет (LAN). **МОЖЕТ**: `--tls-cert/--tls-key` → `wss://` (`QSslConfiguration`); клиент принимает `wss://`.

## 2. Кодирование: postcard (нормативно)

Wire-формат [postcard](https://postcard.jamesmunns.com/wire-format) без дополнений. Писать и читать вручную (≈300 строк на C++), без кодогенерации,
функциями `put(Writer&, const T&)` / `get(Reader&, T&)` на каждый тип. Правила:

| Тип | Кодирование |
|---|---|
| `bool` | 1 байт `00`/`01` |
| `u8` | 1 байт |
| `u16`, `u32`, `u64` | varint LEB128 (младшие 7 бит первыми, старший бит байта — «есть продолжение») |
| `i16`, `i32`, `i64` | zigzag (`(n << 1) ^ (n >> 63)`), затем varint |
| `f32`, `f64` | IEEE-754 little-endian, 4/8 байт |
| `String`, `Symbol` | varint длина в байтах + UTF-8 |
| `Vec<T>`, `Arc<[T]>` | varint число элементов + элементы; для `u8` это просто байты |
| `Option<T>` | `00` — нет; `01` + значение |
| `[T; N]`, кортеж | элементы подряд, **без** длины |
| `struct` | поля подряд в порядке объявления, без имён и длины |
| newtype (`NodeId`, `Timestamp`, `Symbol`…) | как вложенный тип |
| `enum` | varint номер варианта (с 0, в порядке объявления) + поля варианта подряд |
| `BTreeMap<K,V>` | varint число пар + пары `(K, V)` подряд в порядке ключей |
| `Box<T>` | как `T` |

Декодер **ДОЛЖЕН** отвергать (не падать): выход за границу буфера, номер варианта вне диапазона, невалидный UTF-8, переполнение varint,
длину, превышающую оставшиеся байты, и хвост после сообщения. Любая ошибка декодирования — разрыв соединения клиентом/сервером с записью в лог
(Rust-сервер печатает ошибку и продолжает; C++ **СЛЕДУЕТ** повторять это поведение: ошибка кадра — пропустить кадр).

**Эталонные векторы:** [vectors/protocol-v5.txt](vectors/protocol-v5.txt) — hex-кодирование представительных сообщений (все ветви `Value`, `Hello`, `Request`,
`Response`, `Snapshot`, `Diff`, `Welcome`…), сгенерировано Rust-кодом (`vectors/gen`). Тест кодека: собрать значение, закодировать, сравнить с hex,
раскодировать обратно и получить равное значение. Примеры для разбора руками:

```
Hello{protocol:5, client:"ed", token:Some("t"), role:Editor}      00 05 02 6564 01 01 74 00
Request{id:300, Undo}                                              01 ac02 0b
Value::Int(300)                                                    02 d804           (zigzag 600 → varint)
Value::Quantity{2.0, "V"}                                          04 0000000000000040 01 56
Subscribe{sub:1, outlet:(2,1), max_rate_hz:15.0}                   02 01 02 01 0000 7041
```

## 3. Каталог сообщений

Номер варианта — в скобках; **порядок нельзя менять**. `NodeId = u32`, `PortRef = {node: NodeId, port: u16}`, `ReqId = u64`, `SubId = u32`.
Типы `Value`, `Array`, `PortType`, `Ports`, `PortSpec`, `NodeDoc`, `PanelPlacement`, `Connection` — как в [02-core](02-core.md).

```
Role: Editor(0) | Viewer(1)

Hello { protocol: u32, client: String, token: Option<String>, role: Role }

ClientMsg:
  Hello(Hello)(0)
  Request { id: ReqId, req: Request }(1)
  Subscribe { sub: SubId, outlet: PortRef, max_rate_hz: f32 }(2)
  Unsubscribe { sub: SubId }(3)

Request:                                    # «E» — нужен замок редактора
  CreateNode { text: String, pos: [f32;2] }(0)            E
  SetText { node: NodeId, text: String }(1)               E
  DeleteNodes { nodes: Vec<NodeId> }(2)                   E
  MoveNodes { moves: Vec<(NodeId,[f32;2])> }(3)           E
  Connect { from: PortRef, to: PortRef }(4)               E
  Disconnect { from: PortRef, to: PortRef }(5)            E
  Reorder { from: PortRef, to: PortRef, index: u32 }(6)   E
  SetAttr { node: NodeId, name: String, value: Option<Value> }(7)   E    # None — удалить
  SetPanel { node: NodeId, panel: Option<PanelPlacement> }(8)       E
  Paste { fragment: String, offset: [f32;2] }(9)          E
  Encapsulate { nodes: Vec<NodeId> }(10)                  E
  Undo(11)  Redo(12)  New(13)                             E
  Open { path: String }(14)                               E
  EnterSub { node: NodeId }(15)  ExitSub(16)              E
  Save { path: Option<String> }(17)                       E
  SendValue { to: PortRef, value: Value }(18)             E
  WidgetInput { node: NodeId, value: Value }(19)          редактор; зритель — только при --viewers-control
  Copy { nodes: Vec<NodeId> }(20)                         любой
  ListFiles { dir: String }(21)                           любой
  TakeLock(22)                                            любой
  SetPanels { items: Vec<(NodeId, Option<PanelPlacement>)> }(23)   E    # расширение C++ (X-27)
  ListChoices { type: String }(24)                            -    # расширение C++ (X-30) → Choices
  ReadPatch { path: String }(25)                              -    # расширение C++ (X-31) → PatchText
  ListDir { dir: String }(26)                                 -    # расширение C++ (X-32) → Dir
  ListPlaces(27)                                              -    # расширение C++ (X-33) → Places
  LspSend { body: String }(28)                                E    # расширение C++ (X-34)
  GetEngineSettings(29)                                       -    # расширение C++ (X-35) → EngineSettings
  SetEngineSettings { settings: EngineSettings }(30)          E    # расширение C++ (X-35) → EngineSettings
  SendAndSet { to: PortRef, value: Value, text: String }(31)  E    # расширение C++ (X-36)
  ExportData { node: NodeId }(32)                             -    # расширение C++ (X-37) → NodeData

Response:
  Ok(0) | Error(String)(1) | Created(NodeId)(2) | Pasted(Vec<NodeId>)(3) | Fragment(String)(4)
  Files { dir: String, entries: Vec<FileEntry{ name: String, is_dir: bool }> }(5)

ServerMsg:
  Welcome(Welcome)(0)                       # Box<Welcome> — кодируется как Welcome
  Rejected { reason: String }(1)
  Reply { id: ReqId, result: Response }(2)
  Snapshot(Snapshot)(3)
  Diff(Diff)(4)
  Values(Vec<(SubId, Value)>)(5)
  Log { node: Option<NodeId>, text: String }(6)
  NodeStatus { node: NodeId, error: Option<String> }(7)       # ошибка узла (None — снята)
  NodeInfo { node: NodeId, status: Option<String> }(8)        # короткий статус узла
  UiStates(Vec<(NodeId, Value)>)(9)
  NodeTypes(Vec<NodeDoc>)(10)
  Lock { editor: Option<String>, you: Role }(11)

Welcome { engine_version: String, session: u64, role: Role, editor: Option<String>,
          node_types: Vec<NodeDoc>, snapshot: Snapshot, ui_states: Vec<(NodeId, Value)>, viewers_control: bool }
DocInfo { path: Option<String>, name: String, dirty: bool, can_undo: bool, can_redo: bool }
NodeView { id: NodeId, ty: String, text: String, pos: [f32;2], ports: Ports, error: Option<String>, status: Option<String>,
           args: Vec<Value>, attrs: BTreeMap<String,Value>, widget: Option<String>, panel: Option<PanelPlacement> }
ScopeStep { node: NodeId, name: String }
Snapshot { revision: u64, doc: DocInfo, scope: Vec<ScopeStep>, nodes: Vec<NodeView>, connections: Vec<Connection> }
Diff { revision: u64, doc: Option<DocInfo>, upserted: Vec<NodeView>, removed: Vec<NodeId>, connections: Option<Vec<Connection>> }
```

`PROTOCOL_VERSION = 5`, `DEFAULT_PORT = 7477`. Изменение любого типа или порядка вариантов — новая версия и запись в ADR.

**Расширения C++** (X-27): новые варианты **добавляются в конец** перечисления без смены версии — номера и поля прежних не меняются, 41 вектор `vectors/protocol-v5.txt` остаётся как есть. Rust-сервер расширений не знает и на неизвестном номере варианта обрывает соединение, поэтому клиент шлёт расширение, только когда уверен, что движок наш: `SetPanels` — если среди типов узлов в `Welcome` есть `note` (его нет в Rust, X-18); иначе — прежние запросы по одному. Так C++-редактор по-прежнему работает и против Rust-`hyd serve`, только без одного шага отмены для групп на панели. **X-30** (2026-12-03): `ListChoices { type }` — что параметры типа узла могут принимать сейчас; ответ — `Response::Choices { type: String, params: Vec<ParamChoices> }` (вариант 6, в конце), `ParamChoices { param: String, items: Vec<Choice> }`, `Choice { value: String, label: String }`; `param` — номер аргумента (`"0"`) или `@` и имя атрибута (`"@source"`). Движок берёт списки у поставщиков, которые модули регистрируют в реестре (`Registry::add_choices`; вызываются в потоке планировщика, исключение — пустой список). Запрос не требует блокировки (как `ListFiles`); клиент шлёт его по тому же признаку, что и `SetPanels`. **X-31**: `ReadPatch { path }` — текст файла патча под `--root` (путь как у `Open`: относительный, без `..`, не через симлинк наружу; только `.hyp`, не больше 2 МБ, иначе `Error`); ответ `Response::PatchText { path: String, json: String }` (вариант 7). Нужен превью диалога файлов; без блокировки. **X-32**: `ListDir { dir }` — все записи каталога под `--root`, кроме скрытых (не только патчи, в отличие от `ListFiles`), с размером и временем изменения; ответ `Response::Dir { dir: String, entries: Vec<DirEntry> }` (вариант 8), `DirEntry { name: String, is_dir: bool, size: u64, modified: i64 }` (секунды с 1970), каталоги первыми, затем по имени; без блокировки. **X-33**: `ListPlaces` — ответ `Response::Places { root: String, places: Vec<Place> }` (вариант 9), `Place { section: String, name: String, path: String }`: `root` — абсолютный путь рабочей папки движка (`--root`), места — `system` (Home, `/`) и `volume` (смонтированное в `/media`, `/run/media`, `/mnt`), пути абсолютные. **X-34** (2026-12-03): **проброс LSP с машины движка.** `LspSend { body }` (только редактор: запускает процесс) — JSON-тело сообщения Language Server Protocol; движок держит **языковой сервер на клиента** (запуск по первому сообщению, `SIGKILL` при уходе клиента) и пересылает его сообщения этому клиенту новым серверным сообщением `ServerMsg::LspMessage { body }` (вариант 12, после `Lock`; шлётся только клиенту, который сам начал). Кандидаты — `$HY_PYTHON_LSP`; с venv — его `bin/pylsp`, его `bin/python -c <встроенный сервер на jedi>`; `pylsp`, `jedi-language-server`, `python3 -c <тот же сервер>`; берётся первый, кто ответил: кандидат, закончившийся молча, сменяется следующим, которому заново отправляются уже пришедшие сообщения. `PYTHONPATH` серверов: `site-packages` venv движка и каталог с SDK движка. Нет ни одной программы — `Error("no language server on the engine")`, клиент запускает свой сервер. **X-35** (владелец, 2026-12-04): **настройки движка из редактора.** `EngineSettings { python_venv: String, python_timeout_ms: u32, lsp_command: String, lib_dirs: Vec<String> }` (`lib_dirs` добавлено 2026-12-06: редактор и `hyd` с этим полем и без него друг друга не понимают в этих двух сообщениях) — то, что `hyd` хранит в `$XDG_CONFIG_HOME/hydridae/hyd.json` (`$HYD_SETTINGS` — другой файл; см. 07 §1.1). `GetEngineSettings` (кто угодно) и `SetEngineSettings { settings }` (только редактор) отвечают `Response::EngineSettings { settings, file, python, venv, venv_from, lsp, restart: bool, notes: Vec<String> }` (вариант 10): сохранённые настройки, путь файла, версия встроенного Python (`""` — без Python), venv в работе и откуда он (`--python-venv`, `HYDRIDAE_VENV`, `VIRTUAL_ENV`, `settings`), языковой сервер, который запустился бы сейчас, `restart` — сохранённый venv или папки библиотек вступят в силу после перезапуска `hyd`, и пояснения (флаг или переменная перекрывает настройку). `SetEngineSettings` проверяет venv (как `--python-venv`), иначе `Error` с причиной; таймаут применяется сразу, команда языкового сервера — для серверов, запущенных после. Движок без настроек отвечает `Error("this engine has no settings")`. **X-36** (владелец, 2026-12-04): `SendAndSet { to, value, text }` — значение во вход, который соответствует аргументу (`interval` у `metro`), и новый текст бокса с этим аргументом: движок сначала отправляет значение работающему узлу, потом меняет определение (тип должен совпасть, иначе `Error`; скрытые атрибуты сохраняются) и, если изменились только аргументы, **узел не пересоздаёт** (`Engine::apply_graph(target, keep)`) — metro продолжает тикать уже с новым интервалом. Один шаг отмены; внутри открытого подпатча узел пересоздаётся, как при `SetText`. Против Rust-движка клиент шлёт только `SendValue`. **X-43** (владелец, 2026-12-06): **пресеты** — снимки значений входных виджетов документа в патче (02 §7.1). `ListPresets` (кто угодно), `StorePreset { name }` (редактор: значения сейчас под именем; то же имя заменяется, пробелы по краям отбрасываются, пустое — `Error`), `DeletePreset { name }` (редактор), все трое отвечают `Response::Presets { names: Vec<String> }` (вариант 12); `RecallPreset { name }` — как `WidgetInput` (редактор, зрители с `--viewers-control`): каждый виджет пресета, который ещё есть и того же рода, получает `on_ui(value)` своим каскадом, как будто его подвинул пользователь (выходы срабатывают); нет такого — `Error("no preset `…`")`. Номера: `ListPresets` 33, `StorePreset` 34, `RecallPreset` 35, `DeletePreset` 36. Хранение и удаление делают документ изменённым (`dirty`), шага отмены нет. **X-37** (владелец, 2026-12-04): `ExportData { node }` (кто угодно) — все данные, которые держит виджет (`Node::export_data`; пока — `chart`: список серий `[[t…],[v…]]`, все точки, без прореживания `ui_state`), ответ `Response::NodeData { node, wall_base_ns: i64, data: Value }` (вариант 11): `wall_base_ns` — настенное время логического 0 движка (нс от эпохи Unix), времена `chart` — логические секунды. Узел без данных — `Error`. **X-48** (владелец, 2026-12-08): **файлы машины движка.** `ReadFile { path }` (37) — байты файла, ответ `Response::FileData { path: String, data: Vec<u8> }` (вариант 13); `WriteFile { path, data: Vec<u8>, overwrite: bool }` (38) — запись атомарно (временный файл и переименование), ответ `Ok`. Путь — как у `Open`: абсолютный как есть, относительный — от `--root`. Не больше 32 МБ; папка, нет файла, нет папки назначения — `Error`; файл есть и `overwrite` ложно — `Error("exists: <путь>")` (редактор спрашивает, заменить ли). Оба — только редактор. На них стоят диалог файлов с вкладками Engine / This computer, файл узла `csv` (кнопка «…» у поля пути в инспекторе: файл этой машины сначала копируется к движку, в папку открытого патча), сохранение CSV графика на любой из машин и окно File → Copy files… (копирование в обе стороны). **MakeDir** (владелец, 2026-12-09): `MakeDir { path }` (39, только редактор) — новая папка (путь как у `WriteFile`), ответ `Ok`; папка-родитель должна быть, уже есть — `Error("exists: <путь>")`. На нём кнопка новой папки в диалоге сохранения (и выбора папки) на машине движка.

## 4. Рукопожатие, роли, замок

1. Клиент → `Hello{protocol, client, token, role}`.
2. Сервер проверяет: `protocol == 5`, иначе `Rejected("protocol version mismatch: engine 5, client N")` и закрытие; если у сервера задан токен и `hello.token != token` — `Rejected("invalid token")`. **X-44** (владелец, 2026-12-06): клиенты из доверенных сетей (`--trust`, `HYD_TRUST`; `ServerConfig::trusted`) входят **без токена** (а с неверным — тоже входят); адрес IPv4 в виде IPv6 (`::ffff:a.b.c.d`) сравнивается как IPv4.
   **СЛЕДУЕТ** сравнивать токен за постоянное время (отличие от Rust).
3. Имя клиента для замка и логов — `"{client} ({peer})"`.
4. Роль: `Editor` выдаётся, только если запрошена и замок свободен, иначе `Viewer`.
5. Сервер → `Welcome` (содержит `node_types` — реестр типов, полный снимок верхнего уровня и состояния всех виджетов), затем всем клиентам рассылается `Lock{editor, you}`.
6. Один редактор одновременно. `TakeLock` отнимает замок у текущего (его роль → `Viewer`), всем — `Lock`. Редактор ушёл — замок свободен, всем `Lock`.
7. Запрос, требующий замка, от зрителя → `Reply{Error("read-only: you do not hold the edit lock")}`. `WidgetInput` от зрителя без `--viewers-control` — то же.
   Клиентов-зрителей может быть любое число; зрителю доступны `Copy`, `ListFiles`, `TakeLock`, подписки.

## 5. Запросы (поведение `Hub`)

Все запросы исполняются на потоке планировщика между каскадами (`EngineHandle::call`). Ответ — `Reply{id, result}`; ошибка — `Response::Error(text)`.
Идентификаторы в запросе и ответе — **те, что видит клиент в своей области** (см. 6.3).

Правка графа (`CreateNode, SetText, DeleteNodes, MoveNodes, Connect, Disconnect, Reorder, SetAttr, SetPanel, SetPanels, Paste, Encapsulate`) выполняется через единый `edit`:

1. `before` = копия графа документа целиком (включая вложенные подпатчи); `root` = копия `before`; выбрать в `root` граф открытой области клиента (корень или подпатч);
2. применить правку к этой копии; ошибка → ответ `Error`, ничего не меняется (в undo не пишется);
3. `engine.apply_graph(root)`; проблемы — в журнал строками `Log{node: None}`;
4. `undo.push(before)` (глубина 200, старейшее вытесняется), `redo.clear()`, `dirty = true`;
5. `publish` — рассылка диффов.

| Запрос | Эффект и ответ |
|---|---|
| `CreateNode{text,pos}` | `parse_box`; тип `p` получает пустой подпатч; → `Created(id)` (видимый id). Ошибка текста → `Error` |
| `SetText{node,text}` | тип/аргументы/атрибуты из текста; скрытые атрибуты (`code`, `size`), которых нет в тексте, **сохраняются**; смена типа с/на `p` создаёт/убирает `sub`; → `Ok` |
| `DeleteNodes` | удалить узлы и их соединения |
| `MoveNodes` | `pos` у перечисленных |
| `Connect{from,to}` | `check_ports` движка (`no node #N`, `node #N has no outlet P`, `node #N has no inlet P`), затем `Graph::connect`; дубликат — `connection already exists` |
| `Disconnect`, `Reorder` | `Graph::disconnect` / `Graph::reorder(index)` |
| `SetAttr{node,name,value}` | `Some` — записать, `None` — удалить атрибут |
| `SetPanel{node,panel}` | положение на панели или `None` |
| `SetPanels{items}` | то же для нескольких узлов **одной правкой, то есть одним шагом отмены** (X-27); неизвестный узел → `Error("no node #N")` и **ничего** не меняется; пустой список — `Ok` без правки (шага отмены нет) |
| `Paste{fragment,offset}` | `fragment` — **полный JSON патча** (как возвращает `Copy`); узлы получают новые id (`add_node`), позиции сдвигаются на `offset`; соединения — только между вставленными, по `sorted_connections` (новые `order`); → `Pasted(ids по возрастанию)` |
| `Copy{nodes}` | JSON патча (`Patch::to_json_string`) из выбранных узлов и соединений **между ними** в открытой области; → `Fragment(text)`; пригоден как текст буфера обмена |
| `Encapsulate{nodes}` | `hy_core::encapsulate`; → `Created(id нового p)` |
| `EnterSub{node}` | узел должен быть встроенным подпатчем (`p` с `sub`), иначе ``Error("`{text}` is not a subpatch (abstractions are files: open the file to edit it)")``; область клиента `scope.push(node)`; клиенту уходит новый `Snapshot` |
| `ExitSub` | `scope.pop()` или `Error("already at the top level")`; новый `Snapshot` клиенту |
| `Undo` / `Redo` | перенести граф между стеками (`redo.push(текущий)`, `apply_graph(target)`); пустой стек — `Error("nothing to undo")`/`("nothing to redo")`; затем каждому клиенту, у которого открытый подпатч исчез, область усекается до существующей глубины и шлётся `Snapshot`; `publish` |
| `New` | `engine.load(Patch::new())`, сброс документа (путь `None`, undo/redo пусты, области сброшены), `Snapshot` всем |
| `Open{path}` | путь относительно `root`; прочитать, `Patch::from_json_str`, `engine.load`, сброс документа; ошибка — `Error("{path}: {причина}")` |
| `Save{path}` | путь = аргумент или текущий; нет пути — ``Error("the document has no path yet: use Save As")``; без расширения добавляется `.hyp`; `meta.saved_with = engine_version`; пустое `meta.name` ← имя файла без расширения; создать каталоги; записать `to_json_string`; `path = …`, `dirty = false`, `publish` |
| `SendValue{to,value}` | `engine.send(to, value)` (новый каскад) |
| `WidgetInput{node,value}` | узел должен быть виджетом, иначе `Error("#N is not a widget")`; `engine.ui_input` |
| `ListFiles{dir}` | записи каталога: каталоги и файлы `*.hyp`, без имён на `.`; каталоги первыми, затем по имени (по байтам); → `Files{dir, entries}` |
| `TakeLock` | см. раздел 4 |

**Безопасность путей (`resolve`)**: путь должен состоять только из обычных компонентов и `.`; абсолютные пути и `..` отвергаются с ``invalid path `{p}`: must be relative, without `..` ``.
**Изменено владельцем (2026-12-03): пути не ограничены.** Абсолютный путь берётся как есть, относительный — от `--root` (по умолчанию рабочая папка `hyd`); `..` и ссылки наружу разрешены. Прежнее правило (только ниже `--root`, отказ ссылкам наружу) отменено: клиент с доступом к движку может читать и писать патчи в любом месте, куда может пользователь движка, — при работе по сети это нужно учитывать (`--token`, `--listen` на 127.0.0.1).

## 6. Снимки и диффы

### 6.1. Снимок и дифф (чистые функции `hy::protocol`)

- `Snapshot::diff(old, new) -> optional<Diff>`: `upserted` — узлы `new`, которых нет в `old` или которые не равны (глубокое равенство `NodeView`); `removed` — id из `old`, которых нет в `new`;
  `connections` — полный список из `new`, если списки соединений различаются; `doc` — если различается. Ничего не изменилось → `nullopt`. `Diff.revision = new.revision`.
- `Snapshot::apply(Diff)`: `revision = d.revision`; `doc` если есть; удалить `removed`; для `upserted` заменить/добавить; **отсортировать узлы по id**; `connections` заменить, если есть.
- Соединения в снимке — в каноническом порядке `(from, order, to)`.
- Узлы с типом, начинающимся с `__`, в снимки не попадают.

### 6.2. Рассылка

Hub хранит для каждого клиента `last` — последнее, что ему сообщено, и область `scope`. `publish(e)`: для каждого клиента построить снимок его области (кэшируя по области), вычислить дифф относительно `last`,
отправить `Diff` и заменить `last`. Если хоть кому-то что-то отправлено — `revision += 1`.
`Snapshot` (полный) отправляется: при `New`/`Open` всем, при входе/выходе из подпатча и усечении области — одному клиенту; при этом подписки клиента (или всех) сбрасываются, клиент переподписывается сам.
Ошибки и статусы узлов уходят отдельными сообщениями `NodeStatus`/`NodeInfo` **и** применяются к `last` (чтобы следующий дифф не повторял их). Сообщение шлётся клиенту, только если узел виден в его `last`.

### 6.3. Области

Документ общий, но каждый клиент смотрит на свой граф: `scope = [id подпатча, …]` (id движка, как видит клиент). Запрос исполняется с областью автора: `local(id)` переводит видимый id в локальный id открытого графа
(`engine.local_path`, должен принадлежать открытому графу, иначе ошибка `#N is not in the open graph`), `visible(local)` — обратно (`engine.visible_id`).
`ScopeStep.name` — первый аргумент подпатча (по умолчанию `p`). Панель принадлежит верхнему уровню; внутри подпатча «на панель» недоступно (решает клиент).

## 7. Подписки и потоки значений

- `Subscribe{sub, outlet, max_rate_hz}`: если выхода нет — `Log{node, "cannot subscribe: no outlet N:P"}` **только этому клиенту**; иначе (старая подписка с тем же `sub` заменяется) создаётся «отвод» `engine.tap(outlet)`;
  частота зажимается в `[0.5, 120]` Гц, нечисловая → 30. `Unsubscribe{sub}` снимает отвод.
- Каждые 16 мс (`FLUSH_PERIOD`) тик на потоке планировщика: значения отводов забираются в `pending` подписки (побеждает последнее); подписка «созрела», если с прошлой отправки прошло `≥ 1/частота` (первая — сразу);
  все созревшие значения клиента — одним `Values(vec<(sub, value)>)`.
- Состояния виджетов: не чаще чем раз в 33 мс (`UI_PERIOD`) `take_ui_updates()` → `UiStates` **всем** клиентам. (Известный долг Rust-версии: состояния скрытых узлов уходят всем — в C++ **СЛЕДУЕТ** рассылать
  состояния скрытых узлов только клиентам, у которых открыта соответствующая область.)
- Журнал: не более 200 строк за тик; сверх — одна строка `... N log lines dropped (too many)`.
- Событие ошибки `NodeError` → `NodeStatus{node, Some(msg)}` клиентам, у которых узел виден и ошибка отличается; `NodeOk` — `None`. `NodeStatus` движка → `NodeInfo`.
- При `Open`/`New` все отводы и подписки сбрасываются (id узлов нового документа не связаны со старыми); после перезагрузки библиотек — `NodeTypes(полный список)` и свежий `publish`.

## 8. Очередь отправки (улучшение относительно Rust)

В Rust одна неограниченная очередь на клиента (ADR-0001 обещал приоритетные каналы, но они не сделаны). В C++ реализуется **на стороне сервера, без изменения формата**:

| Класс | Что | Политика |
|---|---|---|
| `control` | `Welcome, Rejected, Reply, Snapshot, Diff, Log, NodeStatus, NodeInfo, NodeTypes, Lock` | надёжно, по порядку, высший приоритет, не вытесняется |
| `values` | `Values`, `UiStates` со скалярами и малыми значениями | слияние: на каждый ключ (`SubId` / `NodeId`) хранится только последнее значение |
| `data` | `UiStates`/`Values` с `Array`, `Waveform`, `Digital`, списками массивов (`chart`, `plot`, `xy`, `histogram`, `logic`) | слияние по ключу; отправляется, только если сокет «пуст» (нет накопленного в `bufferedAmount`) |
| `video` | `UiStates` узлов вида `video` (JPEG-кадры) | слияние по ключу; низший приоритет; отправляется последним и только при пустом буфере сокета |

Планировщик отправки: на каждое «сокет готов» (`bytesWritten` / пустой `bufferedAmount`) — сначала весь `control`, затем `values`, `data`, `video`. Одно логическое `UiStates` может быть
разбито на несколько сообщений по классам. Медленный клиент не тормозит движок и других клиентов: накопление ограничено слиянием, а `control` при превышении лимита (по умолчанию 256 МиБ на клиента) — отключение клиента с записью в лог.

### 8.1. Медленная связь (X-41)

Расширение протокола v5 для клиентов этого репозитория (владелец, 2026-12-05). Rust-движок и старые C++-движки о нём не знают: незнакомый кадр они пропускают, и клиент получает обычный v5.

- **`Options`** (`ClientMsg`, вариант 4) — клиент шлёт сразу после `Hello`: `series: bool`, `f32: bool`, `compress: bool`, `max_rate_hz: f32`. До него движок шлёт обычный v5 (`Welcome` — всегда полный).
- **`UiSeries`** (`ServerMsg`, вариант 13) — `chart` клиенту с `series`: вместо всего окна графика (до 1000 точек на серию, 30 раз в секунду) — только новые точки. `{f32: bool, items: vec<{node, reset: bool, keep_from: f64, series: vec<точки>}>}`; точки серии на проводе — `n`, `x[0]` как `f64`, затем `n` смещений `x[i] − x[0]` и `n` значений `y[i]` (`f32` или `f64`, как велит `f32`; смещения сохраняют миллисекунды и после суток работы движка). `reset` — серии заменяют то, что у клиента (прорежено, как `ui_state`); иначе дописываются, точки старше последней имеющейся отбрасываются (кадр может повторить точки уже полученного состояния). Затем клиент удаляет точки с `x < keep_from`. Сессия хранит состояние в прежнем виде (список `[x, y]`), так что отрисовка не меняется. Узел решает сам (`Node::ui_series`): сброс — после `clear`, смены `@span`/`@keep`, когда новых точек за кадр больше 1000 и когда клиент накопил бы больше 3000 дописанных точек.
- **`f32`** — массивы `f64` в `UiStates` такому клиенту уходят как `f32` (`Values` подписок — без изменений: это числа, которые читают).
- **`Packed`** (`ServerMsg`, вариант 14) — `{zlib: vec<u8>}`: другое сообщение, закодированное и сжатое (формат `qCompress`: размер — big-endian `u32`, затем поток zlib). Сервер сжимает кадры от 512 байт клиенту с `compress`, если выходит меньше; транспорт клиента распаковывает, сессия `Packed` не видит.
- **`max_rate_hz`** — значения, состояния виджетов, `UiSeries` и видео уходят «раундами» не чаще этой частоты (за раунд — всё, что накопилось; между раундами очередь сливает по ключу, точки графиков дописывает). Управляющие сообщения не задерживаются.
- **Буфер ядра.** Сервер сам принимает TCP-соединения и знает дескриптор каждого: классы `data`, `UiSeries` и `video` уходят, только когда в ядре неотправленного (`SIOCOUTQNSD`) меньше 32 КБ, — иначе на медленной связи кадры копились бы в буфере ядра (до мегабайт, секунды задержки) вместо очереди, где новые вытесняют старые. Таймер сервера (16 мс) проверяет такие очереди.
- Редактор: в окне подключения — «compress (slow link)» и «Updates» (как шлёт движок / 20 / 10 / 5 / 2 / 1 в секунду), в настройках `compress` и `max_rate_hz`; `series` и `f32` включены всегда.

## 9. Клиентская сессия (`hy::client::Session`)

Эталон — `rust:crates/hy-editor/src/session.rs`. Сессия — зеркало состояния движка + журнал запросов; **без GUI и сокетов**: транспорт подставляется (`Transport`: `send(ClientMsg)`, `poll() -> optional<NetEvent{Msg|Closed}>`).
Для тестов есть `LoopbackTransport`, соединяющий сессию с `Hub` напрямую (без WebSocket).

Состояние: `snapshot`, `node_types`, `role`, `editor`, `logs` (≤ 1000 строк: `{node?, text, error}`), `values: map<PortRef, Value>`, подписки (`subs`, `sub_ports`, `next_sub`),
`next_req`, `pending: map<ReqId, Pending>`, `status` (последняя ошибка запроса со временем), `files`, `select` (что выделить после ответа), `clipboard`, `ui_states: map<NodeId, Value>`,
`ui_local` (значения, введённые пользователем, до эха движка), `ui_changed_at`, `viewers_control`, `reserved_panel`.

Обработка сообщений:

| Сообщение | Действие |
|---|---|
| `Welcome` | `welcomed = true`; взять версию, роль, редактора, типы узлов, снимок, `ui_states`, `viewers_control` |
| `Rejected{reason}` | вернуть причину (соединение закрыто) |
| `Reply` | по `Pending`: `Error(e)` → в журнал как ошибка и в `status`; `Created(n)` при `Select` → выделить; при `OnPanel(size)` → выделить и поставить на панель (`SetPanel` в первое свободное место, `reserved_panel`); `Pasted(ids)` → выделить; `Fragment(f)` при `Duplicate` → сразу `Paste{f, offset [20,20]}`, иначе в буфер обмена; `Files{..}` → `files` |
| `Snapshot` | сбросить подписки, значения, `ui_states`, `ui_local`, `reserved_panel`; принять снимок |
| `Diff` | убрать значения подписок удалённых узлов; `snapshot.apply(d)`; снять `reserved_panel` для узлов, чьё размещение подтверждено |
| `Values` | `values[sub_ports[sub]] = v` |
| `Log` | в журнал |
| `NodeStatus` | обновить `error` у узла; непустую ошибку — в журнал как ошибку |
| `NodeInfo` | обновить `status` у узла |
| `NodeTypes` | заменить `node_types` |
| `UiStates` | для каждого изменившегося значения записать время; заменить |
| `Lock` | `editor`, `role` |

Декларативные подписки: `want_values(list<PortRef>)` приводит набор подписок к списку: лишние — `Unsubscribe`, недостающие — `Subscribe{sub = ++next_sub, max_rate_hz = 15}`.
`widget_input(node, value)`: если `value != Bang` — запомнить в `ui_local` с временем; отправить `WidgetInput`. `widget_state(id)` возвращает `ui_local`, пока он моложе **400 мс**, иначе состояние движка.
`can_edit() = role == Editor`; `can_operate() = can_edit() || viewers_control`.

## 10. Безопасность

- Токен: `--token`/`HYD_TOKEN`; без токена на не-loopback адресе — предупреждение при старте (см. 03 §13). `--trust "loopback 192.168.1.0/24 10.0.0.5"` (повторяемый, списки складываются; иначе `HYD_TRUST`): адреса и подсети, которым токен не нужен; `loopback` — 127.0.0.0/8 и ::1; ошибка разбора — отказ запуска `--trust: not an address or a subnet: '…'`. При токене и непустом списке — строка `no token needed from: …` в stderr.
- **Живость соединения** (X-46): сервер раз в `ping_period` (5 с) шлёт каждому клиенту WebSocket-ping; клиент, от которого `silence` (15 с) нет ни сообщения, ни pong, отключается (`dropped <peer>: no answer for 15 s` в журнал) — оборванный без прощания редактор не держит замок. Клиент (`WebSocketTransport::Timing`): нет соединения за 5 с — `NetClosed("no answer from the engine")`; ping каждые 2 с, тишина 6 с — `NetClosed("the engine stopped answering")`.
- Пароли устройств (`mqtt`) — только из окружения, не из патча и не по протоколу.
- Пути файлов не ограничены `--root` (владелец, 2026-12-03; раздел 5).
- Размер входящего кадра ограничен; число одновременных клиентов — по умолчанию 32 (настраивается).
- Плагины — нативный код без песочницы (ADR-0010); загружаются только флагом `--plugin`.

## 11. Тесты

- Кодек: все векторы `protocol-v5.txt` в обе стороны; случайные (property) тесты «закодировать → раскодировать»; фаззер на декодере (libFuzzer) — отказ без падения.
- `diff`/`apply` (порт `diff_and_apply`, `garbage_is_an_error`, `messages_round_trip`).
- Hub на `LoopbackTransport` — порт сценариев `rust:crates/hy-server/tests/server.rs`: `edit_sync_subscribe_undo`, `logs_and_node_errors_reach_clients`, `token_and_version_are_checked`,
  `widgets_state_input_attrs_panel`, `a_subpatch_is_opened_edited_and_closed`, `only_embedded_subpatches_can_be_opened`, `encapsulating_a_selection_makes_a_working_subpatch`,
  `undoing_the_creation_of_the_open_subpatch_leaves_it`, `copy_and_paste_work_inside_a_subpatch_and_the_file_keeps_it`, `clients_look_at_different_graphs_of_the_same_document`.
- Сервер на настоящем `QWebSocket`: те же сценарии по сети; рукопожатие (таймаут, неверная версия, токен); медленный клиент не тормозит планировщик (замер джиттера с «зависшим» читателем).
- **Перекрёстная совместимость** (обязательная проверка этапа M4): C++-клиент ⇄ Rust-`hyd serve` и Rust-`hy-editor`/тестовый клиент ⇄ C++-`hyd serve` на сценариях выше.

# M7-02 Узел `py`: вызовы, действия, преобразование значений

Статус: done (2026-12-03) · Этап: M7 · После: M7-01
Jira: [HYD-84](https://decaprox.atlassian.net/browse/HYD-84)

**Цель.** Узел `py` исполняет код из атрибута `code`; значения свободно ходят между движком и Python.

**Читать:**
- `07-python-plugins-devices §1.3` — узел `py [@out N] [@async]`, порядок `setup/fire/on_timer`, применение действий (`emit`, `post`, `error`, `schedule`)
- `07-python-plugins-devices §1.4` — таблица преобразований (порядок `bool` перед `int`, `str` → `Symbol`)
- `05-nodes §1` — разбор бокса и атрибуты узла
- `03-engine §1–2` — API узла, `Ctx`, `on_start`, `on_stop`, `schedule_in`
- Rust: `crates/hy-python/src/conv.rs` — точный набор ветвей `ndarray_to_value`

**Сделать:**
- Тип узла `py`: вход по сигнатуре `fire` (первый горячий, остальные холодные), `@out N` (`clamp(0, 32)`), атрибуты → `attrs`, аргументы → `args`; `code` не отображается в боксе и не подставляется `#N`.
- Вызовы: `setup()` в `on_start`, `fire(*inputs)` (хвостовые незаданные сверх `required` отбрасываются), `on_timer(token)`; применение действий по порядку, ошибка `emit to outlet …`, `clear_error` без ошибок; исключение → `ctx.error` + `ctx.post(traceback)`.
- Конверсии `Value` ⇄ Python по таблице 07 §1.4 (кроме `Array`/`Image` через NumPy — M7-04); `Quantity`/`Waveform` через SDK.

**Готово, когда:**
- Порт тестов `python.rs`: инлайн-узел, `@out`, `emit/schedule/post`, `state`, исключения, конверсии скаляров/списков/словарей/`Quantity`/`Waveform`.

**Не делать:** `@async` и сторожевой таймер (M7-03), библиотеки (M7-04).

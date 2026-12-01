# M3-05 `hy::expr`: разбор и вычисление выражений; узлы `expr` и `formula`

Статус: done · Этап: M3 · После: M3-03
Jira: [HYD-61](https://decaprox.atlassian.net/browse/HYD-61)

**Цель.** Язык выражений узлов `expr`/`formula`.

**Читать:**
- `05-nodes §6` (грамматика, функции, ошибки)
- Rust: `crates/hy-expr`, `crates/hy-nodes-std/src/expr.rs`; тесты `hy-expr` и `tests/math.rs` (`expr_*`, `formula_*`)

**Сделать:**
- Модуль `src/expr`: лексер, разбор, вычисление над `Value` (скаляры, массивы, `Waveform`); тексты ошибок как в Rust.
- Узлы `expr` и `formula` в `nodes_std`; порт тестов `hy-expr`.

**Готово, когда:**
- Все тесты `hy-expr` портированы и зелёные; золотые трассы `help/expr`, `help/formula`.

**Не делать:** Виджеты.

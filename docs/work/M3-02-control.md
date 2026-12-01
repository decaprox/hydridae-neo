# M3-02 Управление: `iter`, `for`, `uzi`, `while`, `case`

Статус: done · Этап: M3 · После: M3-01
Jira: [HYD-58](https://decaprox.atlassian.net/browse/HYD-58)

**Цель.** Узлы `control.rs`: циклы и ветвление внутри одного каскада.

**Читать:**
- `05-nodes §4.5` (control)
- Rust: `crates/hy-nodes-std/src/control.rs`; тесты `tests/language.rs` (циклы, шины), `tests/subpatch.rs`
- `03-engine §5` — лимиты каскада (циклы упираются в них)

**Сделать:**
- `iter`, `for`, `uzi`, `while`, `case` — порядок эмиссии и тексты ошибок как в Rust.
- Порт тестов `language.rs`, которые они затрагивают; золотые трассы `help/iter`, `help/for`, `help/uzi`, `help/while`, `help/case`, `examples/language`.

**Готово, когда:**
- Тесты и золотые трассы зелёные; `while` без выхода прерывается лимитом каскада с сообщением, а не зависает.

**Не делать:** Арифметику и массивы.

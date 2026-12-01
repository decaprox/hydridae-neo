# M3-01 Поток: `route`, `gate`, `pack`, `unpack`, `change`, `get`, `join`

Статус: done · Этап: M3 · После: M2-08
Jira: не заведена (Atlassian-коннектор не авторизован в сессии; завести в эпике M3 и вписать ключ)

**Цель.** Остальные узлы `flow.rs`; M2 дал `trigger`, `select`, `counter`.

**Читать:**
- `05-nodes §4.4` (flow), `§1` — правила для всех узлов
- `nodes.md` — по диапазонам из `INDEX.md`: порты и описания нормативны
- Rust: `crates/hy-nodes-std/src/flow.rs` (строки 106–320) и тесты `tests/nodes.rs` (`route_and_select`, `gate_*`, `pack_and_unpack`, `change_filters_repeats`, `get_and_join`)

**Сделать:**
- Узлы `route`, `gate` (`switch`), `pack`, `unpack`, `change`, `get`, `join` в `src/nodes_std/flow.cpp` (или `flow2.cpp`, если файл разрастётся).
- Тесты на `Harness` — порт соответствующих Rust-тестов плюс ошибки и граничные случаи.
- Золотые трассы `help/route`, `help/gate`, `help/pack`, `help/unpack`, `help/change`, `help/get`, `help/join` — в `golden/passing-cpp.txt`.

**Готово, когда:**
- Тесты узлов зелёные в `dev` и `core-only`; перечисленные золотые трассы проходят (`hyd.golden`).
- `every node has docs…` проходит с новыми узлами.

**Не делать:** Остальные узлы потока (`control` — M3-02).

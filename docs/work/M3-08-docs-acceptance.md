# M3-08 Справка (`hyd docs`) и приёмка M3

Статус: done · Этап: M3 · После: M3-07
Jira: не заведена (Atlassian-коннектор не авторизован в сессии; завести в эпике M3 и вписать ключ)

**Цель.** Генерация `docs/nodes.md` и `examples/help/*` без diff; приёмка этапа.

**Читать:**
- `03-engine §14` (генерация справки)
- `09-roadmap §2` («M3», «Выход»)
- Rust: `crates/hy-engine/src/docs.rs`

**Сделать:**
- `hyd docs [--out] [--patches]`, `make docs`; CI `docs-in-sync`.
- Приёмка: порт `hy-nodes-std/tests` и `hy-expr`, `golden/check.sh` на всём корпусе (кроме `needs-python`/`excluded`), сборка `-DHY_QT=OFF`, `STATUS.md`.

**Готово, когда:**
- `hyd docs` не меняет дерево; `golden/passing-cpp.txt` покрывает весь корпус; выполнено «Выход» M3 из 09 §2.

**Не делать:** Python-узлы (M7), устройства (M9–M10).

# M1-01 `Symbol`, `Value`, форматирование чисел

Статус: done · Этап: M1 · После: M0-06
Jira: [HYD-10](https://decaprox.atlassian.net/browse/HYD-10)

**Цель.** Тип `Value` и текстовое представление чисел совпадают с Rust побайтно.

**Читать:**
- `02-core §1` (`Symbol`), `§2` (`Value`; `§2.1` конструкторы, `§2.2` правила построения)
- `02-core §3` (текстовое представление; `§3.1` `to_string`)
- `adr/0003-value-types.md` — зачем такие типы
- `qt-rewrite/vectors/number-format.txt` — эталонные векторы (генератор `vectors/gen` — Rust, менять не нужно)

**Сделать:**
- Минимум `hy::sys`, нужный ядру (пути; остальное — позже).
- `Symbol` (интернирование), `Value` + `Array/Waveform/Digital/Image` (неизменяемые, `shared_ptr<const T>`), форматтеры чисел, `to_string`.
- Тесты по 02 §11: `symbol`, `value` (неявные преобразования, `loose_eq`, `to_string`), форматтеры на граничных значениях из §3.

**Готово, когда:**
- `vectors/number-format.txt` проходит целиком.
- Сборка `core-only` (без Qt); в `Value` нет `QString`/`QVariant`.

**Не делать:** JSON (M1-02), граф (M1-03).

# M2-08 Минимальный набор узлов, `hyd run`, приёмка M2

Статус: todo · Этап: M2 · После: M2-07
Jira: [HYD-22](https://decaprox.atlassian.net/browse/HYD-22)

**Цель.** Сквозной путь: `hyd run examples/hello.hyp` на C++ печатает то же, что Rust.

**Читать:**
- `03-engine §13` (CLI `hyd`)
- `05-nodes §2` (карта «файл Rust → файл C++ → узлы») и `§4` — нормативные подробности нужных узлов
- Узлы — по диапазонам из `INDEX.md` (`nodes.md`)
- `09-roadmap §2` («M2», строка «Выход»)

**Сделать:**
- Узлы: `print`, `bang`, `loadbang`, `metro`, `delay`, `counter`, `+ - * /`, `trigger`, `send/receive`, `inlet/outlet/p/clone` (структурные), `float/int`.
- `hyd run` с `--duration` и `--stats`.
- Приёмка M2: порт `hy-engine/tests`, золотые трассы движковых сценариев, TSan на `inbox`/`NodeSender`, бенчмарки цепочки и джиттера не хуже baseline (M0-04). Обновить `STATUS.md`.

**Готово, когда:**
- `hyd run examples/hello.hyp --duration 3 --stats` даёт тот же вывод, что Rust; выполнено «Выход» M2 из 09 §2.

**Не делать:** остальные узлы (M3).

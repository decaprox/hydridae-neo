# M3-03 Сигналы и DSP: `signal`, `scale`, `clip`, `mean`, `rms`, `std`, `median`, `minmax`, `ema`, `pid`, `line`, `random`, `deriv`, `integ`

Статус: todo · Этап: M3 · После: M3-02
Jira: не заведена (Atlassian-коннектор не авторизован в сессии; завести в эпике M3 и вписать ключ)

**Цель.** Общие хелперы `signal.rs` и узлы `dsp.rs`.

**Читать:**
- `05-nodes §3` (хелперы `Data`, `samples`, `to_value`, `map_numeric`), `§4.3` (dsp)
- Rust: `crates/hy-nodes-std/src/signal.rs`, `dsp.rs`; тесты `tests/math.rs` (`scale_clip_and_windows`, `ema_and_calculus`, `pid_*`, `line_*`, `random_*`)
- `vectors/` — числа (форматирование) и `08 §1` — зёрна случайных чисел

**Сделать:**
- Хелперы `Data/samples/to_value/map_numeric` в `src/nodes_std/signal.hpp`.
- Узлы `dsp` с теми же числами; `random` — тот же генератор и зерно, что в Rust (последовательности совпадают бит в бит).
- Золотые трассы `help/scale … help/integ`.

**Готово, когда:**
- Тесты зелёные; `random @seed` даёт ту же последовательность, что Rust-оракул (проверка по золотой трассе).

**Не делать:** Массивы (M3-04), `expr` (M3-05).

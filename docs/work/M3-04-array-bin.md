# M3-04 Массивы и двоичные данные: `array.*`, `waveform`, `collect`, `ring`, `pack.bin`, `unpack.bin`

Статус: todo · Этап: M3 · После: M3-03
Jira: не заведена (Atlassian-коннектор не авторизован в сессии; завести в эпике M3 и вписать ключ)

**Цель.** Узлы `array.rs` и `bin.rs`, включая `array.fft` (pocketfft).

**Читать:**
- `05-nodes §4.6` (bin), `§4.7` (array)
- Rust: `crates/hy-nodes-std/src/array.rs`, `bin.rs`; тесты `math.rs` (`array_nodes`, `fft_of_a_waveform`, `collect_and_ring`)
- `01-architecture §5` — pocketfft (вендорен), `third_party/VERSIONS.md`

**Сделать:**
- `array.len/get/slice/resample/fft/stats/integ/deriv/peaks/tolist/from`, `waveform`, `collect`, `ring`, `pack.bin`, `unpack.bin`.
- Числа БПФ совпадают с Rust до ожидаемой погрешности (в тестах — допуск, в золотых трассах — формат `fmt_debug`).

**Готово, когда:**
- Тесты и золотые трассы `help/array.*`, `help/waveform`, `help/collect`, `help/ring`, `help/pack.bin`, `help/unpack.bin` зелёные.

**Не делать:** `expr`.

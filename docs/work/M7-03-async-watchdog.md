# M7-03 `@async`, воркер `hy-python` и сторожевой таймер

Статус: todo · Этап: M7 · После: M7-02
Jira: [HYD-85](https://decaprox.atlassian.net/browse/HYD-85)

**Цель.** Долгие вызовы Python не блокируют планировщик; зависший код прерывается и узел остаётся жить.

**Читать:**
- `07-python-plugins-devices §1.3` — `@async`: очередь заданий, `NodeSender`, `on_async`
- `07-python-plugins-devices §1.5` — `--python-timeout MS`, `PyThreadState_SetAsyncExc`, `Timeout`
- `01-architecture §2` — порядок остановки, `NodeSender`; `08-testing-conformance §6` — TSan, метка `concurrency`
- `09-roadmap §3` — H-406

**Сделать:**
- Единственный поток `hy-python` (`std::jthread`, очередь заданий); ответ уходит `NodeSender`'ом в `on_async` как новый каскад; остановка воркера до остановки интерпретатора.
- Сторожевой таймер: ключ `--python-timeout MS` в `hyd` (0 — выключен), поток-сторож следит за синхронным вызовом, по истечении ставит `Timeout` (подкласс `BaseException`, определяется при старте); ошибка ``python call exceeded N ms``, узел остаётся жить.
- Документировать предел: код в C-расширении без возврата в интерпретатор не прервать.
- Тест на free-threaded CPython 3.14, если доступен (иначе — `SKIP` с причиной).

**Готово, когда:**
- Тесты: `@async` не блокирует каскады, результаты применяются в порядке отправки, `while True: pass` прерывается по таймауту, остановка не зависает; TSan-задание зелёное.

**Не делать:** библиотеки и hot reload (M7-04).

# M2-04 Таймеры, inbox, `NodeSender`, `IoRuntime`

Статус: todo · Этап: M2 · После: M2-03
Jira: [HYD-18](https://decaprox.atlassian.net/browse/HYD-18)

**Цель.** Внешние события и таймеры попадают в планировщик без гонок.

**Читать:**
- `03-engine §2` (`schedule_*`, отмена, поколения), `§6`
- `01-architecture §2` — правила потоков T1–T7; `§2.1` `IoRuntime`
- `01-architecture §6` — владение, ошибки, память

**Сделать:**
- `schedule_*` с отменой и поколениями; inbox, `EngineHandle`, `NodeSender`.
- `IoRuntime` и `ManualIoRuntime` (для тестов; Qt-версия — в M4/M9).
- Тесты под TSan на `inbox`/`NodeSender` (метка `concurrency`).

**Готово, когда:**
- Тесты зелёные в `dev` и `tsan`; остановка рантайма (T6) проверена тестом.

**Не делать:** Qt-реализацию `IoRuntime`.

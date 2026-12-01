# M4-03 `hy::client`: клиентская сессия и транспорт

Статус: done · Этап: M4 · После: M4-02
Jira: не заведена (Atlassian-коннектор не авторизован в сессии; завести в эпике M4 и вписать ключ)

**Цель.** Зеркало состояния движка на стороне клиента без GUI и сокетов; проверено на настоящем `Hub` через loopback.

**Читать:**
- `04 §9` (клиентская сессия)
- Rust: `crates/hy-editor/src/session.rs`

**Сделать:**
- `Transport` (`send`, `poll`), `Session`: `Welcome/Snapshot/Diff/Values/Log/NodeStatus/NodeInfo/NodeTypes/UiStates/Lock`, ответы с `Pending` (`Select`, `Clipboard`, `Duplicate`, `Files`, `OnPanel`), `want_values`, `widget_input` с удержанием 400 мс, журнал ≤ 1000 строк, `next_free_spot`.
- `LoopbackTransport` в тестах: сессия напрямую с `Hub`.

**Готово, когда:**
- `client.session` зелёный: приём снимка и диффов, ошибка ответа в журнале и `status`, copy/duplicate, файлы, размещение на панели, декларативные подписки, локальное значение виджета, конец соединения и `Rejected`.

**Не делать:** сокеты и очередь отправки (M4-04).

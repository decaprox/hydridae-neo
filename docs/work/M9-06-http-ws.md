# M9-06 `http.request`, `http.server`, `ws.client`

Статус: done (2026-12-03) · Этап: M9 · После: M9-01
Jira: [HYD-93](https://decaprox.atlassian.net/browse/HYD-93)

**Цель.** HTTP- и WebSocket-узлы на Qt Network.

**Читать:**
- `07-python-plugins-devices §4` — строки `http.request`, `http.server`, `ws.client`
- `docs/nodes.md` — порты и описания
- Rust: `crates/hy-io-net` (тесты)

**Сделать:**
- `http.request <url> [@method] [@timeout]` на `QNetworkAccessManager` в IO-потоке: `Bang`/символ/тело, выход — тело (JSON → значения, иначе `String`) и код статуса.
- `http.server <port> [@bind]`: минимальный HTTP/1.1 на `QTcpServer` (без `QtHttpServer`, лицензия); POST/PUT → выход (путь, метод), GET → последнее значение входа (JSON).
- `ws.client <ws://…>` на `QWebSocket`: текст/JSON/байты, переподключение.

**Готово, когда:**
- Тесты на локальных серверах (запрос, POST, таймаут, GET последнего значения, переподключение клиента); `HY_WITH_NET=OFF` собирается.

**Не делать:** mDNS (M9-07).

# M9-07 `mdns.browse`, `mdns.advertise`

Статус: done (2026-12-03) · Этап: M9 · После: M9-01
Jira: [HYD-94](https://decaprox.atlassian.net/browse/HYD-94)

**Цель.** Обнаружение и объявление служб (в том числе `_hydridae._udp` для ESP32).

**Читать:**
- `07-python-plugins-devices §4` — строка `mdns`
- `07-python-plugins-devices §7` — loopback, нет мультикаста — пропуск
- `01-architecture §5` — Avahi (лицензия, запасной вариант — RFC 6762)

**Сделать:**
- Реализация на Avahi (`avahi-client` + `AvahiThreadedPoll`) либо минимальный RFC 6762 на `QUdpSocket` (`224.0.0.251:5353`) — выбрать и записать причину в карточку; без Avahi собирается второй вариант.
- `mdns.browse <type>` выдаёт `{name, host, port, addresses, txt}` при появлении и имя при исчезновении; `mdns.advertise <type> <name> <port> [k=v…]`.

**Готово, когда:**
- Тест browse ↔ advertise на loopback (нет мультикаста — `SKIP` с причиной); `HY_WITH_NET=OFF` собирается.

**Не делать:** OSC/ESP32 (M9-03, M9-10).

**Выбор (2026-12-03):** минимальный RFC 6762 на `QUdpSocket` (`src/io_net/dns.cpp`, `mdns.cpp`), не Avahi: в системе нет `avahi-client`, не нужен `avahi-daemon`, Rust-версия (`mdns-sd`) тоже была самодостаточной. Сокет на 5353 делится с системным ответчиком (`ShareAddress`). Объявление — дважды с интервалом 1 с, ответ на запросы PTR/SRV/TXT/A, при удалении узла — «goodbye» (TTL 0); поиск — запросы PTR с интервалом 1, 2, 4 … 60 с.

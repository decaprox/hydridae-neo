# M8-03 Загрузчик, C++ SDK, пример плагина

Статус: done (2026-12-03) · Этап: M8 · После: M8-02
Jira: [HYD-132](https://decaprox.atlassian.net/browse/HYD-132)

**Цель.** Движок грузит `.so` с ABI v2, узлы плагина работают как обычные; плагин пишется на C++ без ручной работы с C-структурами.

**Читать:**
- `adr/0014-plugin-abi-v2.md`; `07 §2`
- `rust:crates/hy-plugin-api/tests/plugin.rs`, `rust:crates/hy-plugin-example/src/lib.rs` — что портировать

**Сделать:**
- `hy::sys::DynLib` (`dlopen/dlsym/dlclose`, текст `dlerror`).
- `hy::plugin::Host::load(registry, path)` → `PluginInfo` (имя, версия, типы, пропущенные); фабрика и узел-адаптер (`HyHost` на экземпляр, `ctx` — текущий `Ctx` на время вызова, таймеры, `on_attr`, состояние, `emit_async` через `NodeSender`).
- `hy/plugin_sdk.hpp` и `HY_EXPORT_PLUGIN`; цель `hy_plugin_example` (`example.scale`, `example.ticker`, `example.panics`, `example.metro`, `example.accum`, `example.stats`).
- Тесты: порт `plugin.rs` + таймеры, `on_attr`, состояние, массивы и кадры, плагин ABI v1 (тестовая `.so`) отказывается.

**Готово, когда:** тесты `plugin_api.*` зелёные, в том числе под ASan и TSan (`concurrency`).

**Не делать:** перезагрузку и CLI (M8-04).

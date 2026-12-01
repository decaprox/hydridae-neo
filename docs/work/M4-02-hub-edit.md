# M4-02 `hy::hub`: документ, области клиентов, правка графа, undo/redo

Статус: done · Этап: M4 · После: M4-01
Jira: не заведена (Atlassian-коннектор не авторизован в сессии; завести в эпике M4 и вписать ключ)

**Цель.** Hub выполняет запросы правки на движке и ведёт документ, без сокетов.

**Читать:**
- `04 §4–6` (роли, запросы, снимки и диффы)
- `03-engine` (`apply_graph`, `local_path`/`visible_id`)
- Rust: `crates/hy-server/src/hub.rs`; тесты `crates/hy-server/tests/server.rs`

**Сделать:**
- Модуль `src/hub`: сессии, замок редактора, `edit` (копия графа → правка → `apply_graph` → undo), все запросы из таблицы `04 §5`, `resolve` путей, области (`EnterSub/ExitSub`), `Encapsulate`, `Copy/Paste`, `New/Open/Save/ListFiles`.
- `LoopbackTransport` для тестов.

**Готово, когда:**
- Порт сценариев `server.rs` на hub без сети: `edit_sync_subscribe_undo`, `token_and_version_are_checked`, `a_subpatch_is_opened_edited_and_closed`, `only_embedded_subpatches_can_be_opened`, `encapsulating_a_selection_makes_a_working_subpatch`, `undoing_the_creation_of_the_open_subpatch_leaves_it`, `copy_and_paste_work_inside_a_subpatch_and_the_file_keeps_it`, `clients_look_at_different_graphs_of_the_same_document`.

**Не делать:** Подписки и потоки значений (M4-03), сеть (M4-04).

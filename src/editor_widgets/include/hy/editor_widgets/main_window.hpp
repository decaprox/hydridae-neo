// The main window of the editor (06-editor §2, §3, §8, §10, §11, §12; M12-02…04): the central
// widget is a shell (shell.hpp): the connect screen, the patch view or the panel fills it, and the
// menu button, the "Patch | Panel" switch and the log lie over it, with the floating windows
// (Palette and Inspector in the patch mode, Widgets and Inspector in the panel mode, the Log
// window). No menu bar, no status bar, no tool bars, no docks. It owns the session, polls it on a
// timer and routes menu actions to the same `Editor` methods the keys use.
#pragma once

#include <functional>
#include <memory>

#include <QElapsedTimer>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QStackedWidget>
#include <QTimer>

#include "hy/client/session.hpp"
#include "hy/editor_core/editor.hpp"
#include "hy/editor_core/menu.hpp"
#include "hy/editor_core/settings.hpp"
#include "hy/editor_widgets/dialogs.hpp"
#include "hy/editor_widgets/file_tools.hpp"
#include "hy/editor_widgets/floating_window.hpp"
#include "hy/editor_widgets/inspector_view.hpp"
#include "hy/editor_widgets/palette_view.hpp"
#include "hy/editor_widgets/panel_window.hpp"
#include "hy/editor_widgets/patch_view.hpp"
#include "hy/editor_widgets/shell.hpp"
#include "hy/editor_widgets/widgets_list.hpp"

class QLineEdit;
class QScrollArea;
class QShortcut;
class QCheckBox;
class QComboBox;
class QMenu;
class QAction;

namespace hy::client_qt {
class WebSocketTransport;
}

namespace hy::editor_widgets {

class CodeOverlay;
class FirmwareDesigner;
class PythonLsp;

/// What to check after a failed connection, from the reason the transport gave (Qt's socket
/// errors, the transport's own words); empty when there is nothing to add to the reason.
QString explain_connect_error(const QString &reason);

class PresetsPopup;
class CommandLine;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    /// `persist = false`: the settings are not written (tests).
    explicit MainWindow(editor::Settings settings, bool persist = true, QWidget *parent = nullptr);
    ~MainWindow() override;

    /// Connects to an engine over the network (the connect screen's button does this).
    void connect_to(const QString &addr, const QString &token = {});
    /// Uses a ready transport (tests, a loopback to an in-process hub).
    void attach(std::unique_ptr<client::Transport> transport, const std::string &addr);
    void disconnect();

    bool connected() const noexcept { return session_ != nullptr; }
    client::Session *session() noexcept { return session_.get(); }
    editor::Editor *editor() noexcept { return editor_.get(); }
    PatchView *view() noexcept { return view_; }
    const editor::Settings &settings() const noexcept { return settings_; }
    /// The reason the last attempt failed, as the transport or the engine gave it; empty: none.
    QString connect_error() const;
    /// The connect screen's words for it: what went wrong at `address` and what to check.
    QString connect_error_title() const;
    QString connect_error_hint() const;
    /// The addresses under "Recent" on the connect screen (Settings::recent, newest first).
    QStringList recent_shown() const;
    /// Connects to a recent address, as a click on its row does.
    void connect_recent(const QString &address);
    /// Forgets a recent address, as its × does.
    void forget_recent(const QString &address);
    /// Opens the presets window under the presets button (in Present: at the top right corner);
    /// closes it when it is open.
    void open_presets();
    PresetsPopup *presets_popup() noexcept { return presets_popup_; }
    /// Alt+X: the command line at the bottom, every menu command by name.
    CommandLine *command_line() noexcept { return command_line_; }
    void open_command_line();
    /// Ctrl+F: the palette (shown, unfolded) with the focus in its search field.
    void focus_palette_search();
    /// The keys back to the canvas: the patch or the panel, whichever is in front.
    void focus_canvas();
    /// Stores the values now under a name (an existing one is replaced) and makes it active.
    void store_preset_named(const QString &name);
    void delete_preset(const QString &name);
    /// Recalls a preset and makes it the active one.
    void recall_preset(const QString &name);
    /// Ctrl+N: the N-th preset (1-based); false when there is none or recalling is not allowed.
    bool recall_preset_at(int n);
    /// Ctrl+Shift+N: the values now into the N-th preset (replaced), or into a new one when there
    /// are fewer than N; false when storing is not allowed.
    bool store_preset_at(int n);
    /// The preset recalled or stored last (empty: none), and whether a widget moved since.
    QString active_preset() const { return active_preset_; }
    bool active_preset_modified() const;
    /// Runs the action of a menu item by its id (`edit.undo`, `view.run_mode`…).
    void trigger(const QString &id);
    /// Polls the session once (the timer does this every 16 ms).
    void poll();
    InspectorView *inspector() noexcept { return inspector_; }
    /// The breadcrumb buttons of the open subpatches ("main" first), for tests.
    QStringList crumbs() const;
    /// The window of the panel while it is detached (View → Detach panel, F2), else nullptr.
    PanelWindow *panel_window() noexcept { return panel_.get(); }
    PanelView *panel_view() noexcept { return panel_view_; }
    editor::PanelCanvas *panel_canvas() noexcept { return panel_canvas_.get(); }
    /// `Panel` shows the panel in this window (a detached panel is raised instead).
    ModePill::Mode mode() const noexcept { return mode_; }
    void set_mode(ModePill::Mode mode);
    /// Moves the panel into a window of its own / back into this window.
    void detach_panel(bool on);
    bool panel_detached() const noexcept { return panel_ != nullptr; }
    /// F11 in the panel mode: only the sheet, full screen; Esc leaves.
    void set_present(bool on);
    bool presenting() const noexcept { return presenting_; }
    /// `hy-editor --panel` detaches the panel; with `present` this window shows only the panel,
    /// full screen (`--present`).
    void open_panel(bool present = false);
    /// File → Open for reference, once the dialog has given the file (a path of the engine's
    /// machine): asks the engine for its text, and a ReferenceWindow shows it when it comes.
    void open_reference_file(const QString &path);
    /// Help → Help for the selected node (F1): its example patch in a reference window.
    void open_node_help();
    WidgetsList *widgets_list() noexcept { return widgets_; }
    FloatingWindow *widgets_window() noexcept { return widgets_window_; }
    DevicesWindow *devices_window() noexcept { return devices_.get(); }
    /// Asks the engine for the path of a file to open or save (a modal dialog); empty: cancelled.
    QString ask_path(bool saving);
    /// A folder of the engine's machine, in its file dialog (Settings: libraries, venv); `start`:
    /// where it opens (empty: the engine's working folder). "" when cancelled.
    QString ask_folder(const QString &title, const QString &start);
    /// File → Settings…: the editor's and the engine's settings (a modal dialog).
    void open_settings();
    /// The editor's settings from the Settings dialog: the theme, the scale, the completion, at
    /// once; the name from the next connection. Saved.
    void apply_settings(const editor::Settings &s);
    /// The language server client of the `py` code (created on the first connection).
    PythonLsp *lsp() noexcept { return lsp_; }
    PaletteView *palette() noexcept { return palette_; }
    /// The full log (the "Log window"; hidden until View → Log window).
    QPlainTextEdit *console() noexcept { return console_; }
    FloatingWindow *log_window() noexcept { return log_window_; }
    /// The key that locks and unlocks the canvas (Settings::lock_key): the Run mode command, the
    /// patch view, the panel view and its window, the words in their corners. Saved.
    void set_lock_key(const QKeySequence &key);
    QKeySequence lock_key() const;
    /// What already uses `key` (a command of the menus or a key of the canvas); "" if nothing.
    QString key_owner(const QKeySequence &key) const;
    FloatingWindow *palette_window() noexcept { return palette_window_; }
    FloatingWindow *inspector_window() noexcept { return inspector_window_; }
    QAction *action(const QString &id) const;
    // the shell and its parts
    Shell *shell() noexcept { return shell_; }
    /// The code of the selected node edited large (a double click on its field), or null.
    CodeOverlay *code_overlay() noexcept { return code_overlay_; }
    FirmwareDesigner *firmware_designer() noexcept { return firmware_; }
    /// The firmware designer of the `esp32` node `id`.
    void open_firmware(NodeId id);
    MenuButton *menu_button() noexcept { return shell_->menu_button(); }
    ModePill *mode_pill() noexcept { return shell_->mode_pill(); }
    LogMark *log_mark() noexcept { return shell_->log_mark(); }
    CrumbBar *crumb_bar() noexcept { return shell_->crumb_bar(); }
    MenuHeader *menu_header() noexcept { return header_; }
    QMenu *main_menu() noexcept { return main_menu_; }

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    void build_menus();
    void build_windows();
    void save_layout();
    void apply_layouts();
    void show_window(FloatingWindow *w, bool on);
    void apply_mode();
    /// The patch (run mode) or the panel (out of Arrange) is locked.
    bool locked() const;
    /// Palette and Inspector are not available while the canvas is locked.
    void apply_lock();
    void teardown_panel();
    void toggle_panel_arrange();
    QString layout_key(const FloatingWindow *w) const;
    void build_connect_page();
    void update_menus();
    /// The presets window: from Session::presets, asked again when unknown and every few seconds
    /// (another editor may have changed them).
    void update_presets();
    void open_presets(const QPoint &global);
    void update_palette();
    void update_status();
    void update_shell();
    void update_console();
    void header_action();
    void add_from_palette(const QString &type);
    void show_connect_page(const QString &error, bool refused = false);
    void rebuild_recent();
    /// Connects with what the connect screen says.
    void start_from_page();
    void apply_theme();
    /// The theme to draw with: Dark, Light, or the desktop's scheme for "System".
    editor::Theme theme() const;
    void open_code_overlay();
    void picture_parent();
    void update_inset();
    void update_crumbs();
    void apply_scale();
    /// Gives Settings::lock_key to the Run mode command and the views.
    void apply_lock_key();

    editor::Settings settings_;
    bool persist_;
    Shell *shell_;
    QStackedWidget *stack_;
    QWidget *connect_page_ = nullptr;
    QLineEdit *addr_edit_ = nullptr, *name_edit_ = nullptr, *token_edit_ = nullptr;
    QCheckBox *want_edit_ = nullptr;
    QCheckBox *compress_ = nullptr; // X-41
    QComboBox *rate_ = nullptr;
    QLabel *error_label_ = nullptr; // the reason as it came
    QLabel *error_title_ = nullptr, *error_hint_ = nullptr;
    QWidget *error_box_ = nullptr;
    QWidget *recent_box_ = nullptr;
    PatchView *view_ = nullptr;
    InspectorView *inspector_ = nullptr;
    PythonLsp *lsp_ = nullptr;             // completion of `py` code, started on the first request
    CodeOverlay *code_overlay_ = nullptr;  // the code of a node edited large
    FirmwareDesigner *firmware_ = nullptr; // the firmware of an `esp32` node
    FloatingWindow *palette_window_ = nullptr, *inspector_window_ = nullptr;
    FileHistory history_; // the folders of the file dialogs, in settings_
    FloatingWindow *widgets_window_ = nullptr;
    WidgetsList *widgets_ = nullptr;
    ModePill::Mode mode_ = ModePill::Mode::Patch;
    bool presenting_ = false;
    QShortcut *esc_ = nullptr;
    PanelView *panel_view_ = nullptr;
    std::unique_ptr<editor::PanelCanvas> panel_canvas_;
    QScrollArea *inspector_scroll_ = nullptr;
    int palette_prev_width_ = 0; // the width before a search widened the palette
    bool had_target_ = true;     // something was selected at the last poll (the inspector unfolds)
    std::unique_ptr<DevicesWindow> devices_;
    std::unique_ptr<PanelWindow> panel_;
    MenuHeader *header_ = nullptr;
    QMenu *main_menu_ = nullptr;
    PresetsPopup *presets_popup_ = nullptr;
    CommandLine *command_line_ = nullptr;
    FloatingWindow *log_window_ = nullptr;
    std::vector<NodeId> shown_scope_;
    PaletteView *palette_ = nullptr;
    QPlainTextEdit *console_ = nullptr;
    std::vector<LogMark::Line> marks_; // the watermark: the last lines of the log
    QTimer timer_;
    std::map<QString, QAction *> actions_;
    std::map<editor::Menu, QMenu *> menus_;

    std::unique_ptr<client::Transport> transport_;
    // X-46: a lost connection is made again while the window stays as it is
    std::function<std::unique_ptr<client::Transport>()> make_transport_; // none: no reconnecting
    QTimer *reconnect_timer_ = nullptr;
    int reconnect_attempt_ = 0;
    bool reconnecting_ = false;
    QString lost_reason_;
    QString last_attempt_reason_; // logged once while it stays the same
    QString active_preset_;
    std::uint64_t inputs_at_preset_ = 0;
    bool preset_storing_ = false; // a store was sent; the names have not come back with it yet
    QElapsedTimer presets_asked_;
    std::vector<NodeId> lost_scope_; // the open subpatches when it was lost
    std::uint64_t lost_session_ = 0; // the engine's session then
    int seen_restarts_ = 0;
    QLabel *banner_ = nullptr;
    QTimer *banner_timer_ = nullptr;
    void start_reconnect(const QString &why);
    void reconnect_now();
    void reconnected();
    void show_banner(const QString &text, int hide_after_ms = 0);
    void place_banner();
    std::unique_ptr<client::Session> session_;
    std::unique_ptr<editor::Editor> editor_;
    std::size_t logged_ = 0;
    std::size_t types_seen_ = 0;
    std::uint64_t seen_revision_ = ~std::uint64_t{0};
    std::uint64_t seen_structure_ = ~std::uint64_t{0};
    /// The fragment the session copied last that is on the system clipboard (its serial).
    std::uint64_t seen_clipboard_ = 0;
    /// File → Open for reference: the file asked of the engine, until its text comes.
    std::optional<std::string> reference_wanted_;
    QElapsedTimer reference_asked_;
    void open_reference(const std::string &path, const std::string &json);
};

} // namespace hy::editor_widgets

// The main window of the editor (06-editor §2, §3, §8, §10, §12): the connect screen, the patch
// view with its docks (palette, console), the menu bar and the status line. It owns the session,
// polls it on a timer and routes menu actions to the same `Editor` methods the keys use.
#pragma once

#include <functional>
#include <memory>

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
#include "hy/editor_widgets/inspector_view.hpp"
#include "hy/editor_widgets/panel_window.hpp"
#include "hy/editor_widgets/patch_view.hpp"

class QLineEdit;
class QDockWidget;
class QToolBar;
class QCheckBox;
class QMenu;
class QAction;

namespace hy::client_qt {
class WebSocketTransport;
}

namespace hy::editor_widgets {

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
    QString connect_error() const;
    /// Runs the action of a menu item by its id (`edit.undo`, `view.run_mode`…).
    void trigger(const QString &id);
    /// Polls the session once (the timer does this every 16 ms).
    void poll();
    InspectorView *inspector() noexcept { return inspector_; }
    /// The breadcrumb buttons of the open subpatches ("main" first), for tests and the status.
    QStringList crumbs() const;
    PanelWindow *panel_window() noexcept { return panel_.get(); }
    /// Opens (and raises) the panel window; `present`: straight to full screen.
    void open_panel(bool present = false);
    DevicesWindow *devices_window() noexcept { return devices_.get(); }
    /// Asks the engine for the path of a file to open or save (a modal dialog); empty: cancelled.
    QString ask_path(bool saving);
    QListWidget *palette_list() noexcept { return palette_list_; }
    QLineEdit *palette_search() noexcept { return palette_search_; }
    QPlainTextEdit *console() noexcept { return console_; }
    QAction *action(const QString &id) const;

private:
    void build_menus();
    void build_docks();
    void build_connect_page();
    void update_menus();
    void update_palette();
    void update_status();
    void update_console();
    void add_from_palette(const QString &type);
    void show_connect_page(const QString &error);
    void apply_theme();
    void update_crumbs();
    void apply_scale();

    editor::Settings settings_;
    bool persist_;
    QStackedWidget *stack_;
    QWidget *connect_page_ = nullptr;
    QLineEdit *addr_edit_ = nullptr, *name_edit_ = nullptr, *token_edit_ = nullptr;
    QCheckBox *want_edit_ = nullptr;
    QLabel *error_label_ = nullptr;
    PatchView *view_ = nullptr;
    InspectorView *inspector_ = nullptr;
    QDockWidget *inspector_dock_ = nullptr;
    std::unique_ptr<DevicesWindow> devices_;
    std::unique_ptr<PanelWindow> panel_;
    QToolBar *crumb_bar_ = nullptr;
    QByteArray default_layout_;
    std::vector<NodeId> shown_scope_;
    QLineEdit *palette_search_ = nullptr;
    QListWidget *palette_list_ = nullptr;
    QPlainTextEdit *console_ = nullptr;
    QLabel *status_ = nullptr;
    QTimer timer_;
    std::map<QString, QAction *> actions_;
    std::map<editor::Menu, QMenu *> menus_;

    std::unique_ptr<client::Transport> transport_;
    std::unique_ptr<client::Session> session_;
    std::unique_ptr<editor::Editor> editor_;
    std::size_t logged_ = 0;
    std::size_t types_seen_ = 0;
};

} // namespace hy::editor_widgets

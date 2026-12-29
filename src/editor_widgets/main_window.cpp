#include "hy/editor_widgets/main_window.hpp"
#include "hy/editor_core/devices.hpp"
#include "hy/editor_widgets/code_overlay.hpp"
#include "hy/editor_widgets/command_line.hpp"
#include "hy/editor_widgets/file_tools.hpp"
#include "hy/editor_widgets/firmware_designer.hpp"
#include "hy/editor_widgets/node_help.hpp"
#include "hy/editor_widgets/python_lsp.hpp"
#include "hy/editor_widgets/reference_window.hpp"

#include <cmath>
#include <functional>
#include <map>

#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QStyleHints>
#include <QTextEdit>
#include <QTime>
#include <QToolButton>
#include <QToolTip>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>

#include "hy/client_qt/websocket_transport.hpp"
#include "hy/editor_core/palette.hpp"
#include "hy/editor_widgets/palette_view.hpp"
#include "hy/editor_widgets/presets_popup.hpp"
#include "hy/editor_widgets/style.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;

namespace {

/// A widget the keys go to for typing: a line, a text, a number field, an editable combo box.
bool is_text_input(const QWidget *w)
{
    if (const auto *c = qobject_cast<const QComboBox *>(w))
        return c->isEditable();
    return qobject_cast<const QLineEdit *>(w) || qobject_cast<const QAbstractSpinBox *>(w) ||
           qobject_cast<const QTextEdit *>(w) || qobject_cast<const QPlainTextEdit *>(w);
}

} // namespace

MainWindow::MainWindow(Settings settings, bool persist, QWidget *parent)
    : QMainWindow(parent)
    , settings_(std::move(settings))
    , persist_(persist)
    , shell_(new Shell(this))
    , stack_(shell_->stack())
{
    setWindowTitle(QStringLiteral("Hydridae"));
    resize(1100, 700);
    // where it was and how big (maximized too): before the windows inside take their places
    if (!settings_.window.empty())
        restoreGeometry(QByteArray::fromBase64(QByteArray::fromStdString(settings_.window)));
    setCentralWidget(shell_);
    build_connect_page();
    build_windows();
    build_menus();
    // a click on a level of the breadcrumbs leaves the subpatches below it
    connect(shell_->crumb_bar(), &CrumbBar::level_clicked, this, [this](int level) {
        const int up = static_cast<int>(crumbs().size()) - 1 - level;
        for (int k = 0; k < up && editor_; ++k)
            editor_->close_subpatch();
    });
    connect(shell_, &Shell::backdrop_clicked, this, [this] {
        if (editor_)
            editor_->close_subpatch(); // a click outside the subpatch: back to its parent
    });
    connect(shell_->mode_pill(), &ModePill::patch_clicked, this,
            [this] { set_mode(ModePill::Mode::Patch); });
    connect(shell_->mode_pill(), &ModePill::panel_clicked, this,
            [this] { set_mode(ModePill::Mode::Panel); });
    // Ctrl+Tab: the patch and the panel, back and forth (in the detached panel window too)
    auto *tab = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab), this);
    tab->setContext(Qt::ApplicationShortcut);
    connect(tab, &QShortcut::activated, this, [this] {
        if (session_ && view_)
            set_mode(mode_ == ModePill::Mode::Panel ? ModePill::Mode::Patch
                                                    : ModePill::Mode::Panel);
    });
    // F11 in the panel mode shows only the sheet; Esc leaves (it is a shortcut only while
    // presenting)
    auto *f11 = new QShortcut(QKeySequence(Qt::Key_F11), this);
    connect(f11, &QShortcut::activated, this, [this] {
        if (mode_ == ModePill::Mode::Panel && !panel_)
            set_present(!presenting_);
    });
    // Alt+X: the command line at the bottom, as Emacs's M-x (owner, 2026-12-08)
    command_line_ = new CommandLine(shell_);
    connect(command_line_, &CommandLine::run, this, [this](const QString &id) { trigger(id); });
    auto *alt_x = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_X), this);
    alt_x->setContext(Qt::WindowShortcut);
    connect(alt_x, &QShortcut::activated, this, [this] { open_command_line(); });
    // Ctrl+F: the search of the palette; `?`: the keyboard shortcuts (a field that is typed in
    // keeps its `?`)
    auto *ctrl_f = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_F), this);
    ctrl_f->setContext(Qt::WindowShortcut);
    connect(ctrl_f, &QShortcut::activated, this, [this] { focus_palette_search(); });
    // with Shift or without, as the layout gives it (xkb finds both: an ambiguity of the shortcut
    // with itself)
    auto *help = new QShortcut(this);
    help->setKeys({QKeySequence(Qt::Key_Question), QKeySequence(Qt::SHIFT | Qt::Key_Question)});
    help->setContext(Qt::WindowShortcut);
    for (auto sig : {&QShortcut::activated, &QShortcut::activatedAmbiguously})
        connect(help, sig, this, [this] { trigger(QStringLiteral("help.shortcuts")); });
    esc_ = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    esc_->setEnabled(false);
    connect(esc_, &QShortcut::activated, this, [this] { set_present(false); });
    connect(shell_->mode_pill(), &ModePill::run_clicked, this,
            [this] { trigger(QStringLiteral("view.run_mode")); });
    // presets (X-43): the window under the presets button of the switch (in Present: from the top
    // right corner), and Ctrl+1…9 / Ctrl+Shift+1…9 everywhere (the detached panel and Present too)
    connect(shell_->mode_pill(), &ModePill::presets_clicked, this, [this] { open_presets(); });
    connect(shell_, &Shell::corner_entered, this, [this] {
        if (presenting_ && !(presets_popup_ && presets_popup_->isVisible()))
            open_presets();
    });
    for (int n = 1; n <= 9; ++n) {
        const auto digit = static_cast<Qt::Key>(Qt::Key_0 + n);
        auto *recall = new QShortcut(QKeySequence(Qt::CTRL | digit), this);
        recall->setContext(Qt::ApplicationShortcut);
        connect(recall, &QShortcut::activated, this, [this, n] { recall_preset_at(n); });
        auto *store = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | digit), this);
        store->setContext(Qt::ApplicationShortcut);
        connect(store, &QShortcut::activated, this, [this, n] { store_preset_at(n); });
    }
    show_connect_page({});
    apply_scale();
    apply_theme();
    apply_layouts();
    apply_lock_key();
    // no tooltip stays on the screen once the application loses the focus
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [](Qt::ApplicationState st) {
        if (st != Qt::ApplicationActive)
            QToolTip::hideText();
    });
    // "System" follows the desktop when it changes its scheme
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (settings_.theme == "System")
            apply_theme();
    });
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        QToolTip::hideText();
        // the palette and the inspector keep the focus only in a field one types in: a click on
        // a list, a button or a check box leaves the keys to the patch
        if (!now || is_text_input(now))
            return;
        for (QWidget *w :
             {static_cast<QWidget *>(palette_window_), static_cast<QWidget *>(inspector_window_)})
            if (w && (w == now || w->isAncestorOf(now))) {
                QMetaObject::invokeMethod(
                    this,
                    [this] {
                        QWidget *f = QApplication::focusWidget();
                        if (f && is_text_input(f))
                            return; // a field took it meanwhile
                        focus_canvas();
                    },
                    Qt::QueuedConnection);
                return;
            }
    });
    timer_.setInterval(16);
    connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
    timer_.start();
    // every file dialog opens where the last one was left and lists the recent folders
    history_ = {&settings_.recent_dirs, &settings_.recent_local_dirs, &settings_.bookmarks, [this] {
                    if (persist_)
                        settings_.save(Settings::default_path());
                }};
    set_file_history(&history_);
}

MainWindow::~MainWindow()
{
    timer_.stop();
    if (file_history() == &history_)
        set_file_history(nullptr);
    // the views refer to the editor and the session: they go first
    teardown_panel();
    if (inspector_) {
        inspector_scroll_->takeWidget();
        delete inspector_;
        inspector_ = nullptr;
    }
    if (view_) {
        stack_->removeWidget(view_);
        delete view_;
        view_ = nullptr;
    }
}

QString MainWindow::connect_error() const
{
    return error_label_ ? error_label_->text() : QString();
}

QAction *MainWindow::action(const QString &id) const
{
    const auto it = actions_.find(id);
    return it == actions_.end() ? nullptr : it->second;
}

// ------------------------------------------------------------------ the connect screen

void MainWindow::build_connect_page()
{
    connect_page_ = new QWidget(stack_);
    auto *outer = new QVBoxLayout(connect_page_);
    outer->addStretch();
    auto *column = new QWidget(connect_page_);
    auto *col = new QVBoxLayout(column);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(12);
    // why the last attempt failed: a tray with heavy rules, what happened, what to check, and the
    // reason as it came (dim)
    error_box_ = new QFrame(column);
    error_box_->setObjectName(QStringLiteral("connerror"));
    auto *elay = new QVBoxLayout(error_box_);
    elay->setContentsMargins(10, 8, 10, 8);
    elay->setSpacing(4);
    error_title_ = new QLabel(error_box_);
    error_title_->setObjectName(QStringLiteral("connerrortitle"));
    error_title_->setWordWrap(true);
    error_hint_ = new QLabel(error_box_);
    error_hint_->setWordWrap(true);
    error_label_ = new QLabel(error_box_);
    error_label_->setObjectName(QStringLiteral("dim"));
    error_label_->setWordWrap(true);
    error_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    elay->addWidget(error_title_);
    elay->addWidget(error_hint_);
    elay->addWidget(error_label_);
    error_box_->hide();
    col->addWidget(error_box_);

    auto *form_box = new QWidget(column);
    auto *form = new QFormLayout(form_box);
    form->setContentsMargins(0, 0, 0, 0);
    addr_edit_ = new QLineEdit(QString::fromStdString(settings_.addr), form_box);
    addr_edit_->setPlaceholderText(QStringLiteral("host:port"));
    name_edit_ = new QLineEdit(QString::fromStdString(settings_.client_name()), form_box);
    token_edit_ = new QLineEdit(form_box);
    token_edit_->setEchoMode(QLineEdit::Password);
    want_edit_ = new QCheckBox(QStringLiteral("want edit"), form_box);
    want_edit_->setChecked(settings_.want_edit);
    // a slow link (X-41): compression and fewer updates per second
    compress_ = new QCheckBox(QStringLiteral("compress (slow link)"), form_box);
    compress_->setChecked(settings_.compress);
    rate_ = new QComboBox(form_box);
    for (const int hz : {0, 20, 10, 5, 2, 1})
        rate_->addItem(hz == 0 ? QStringLiteral("as the engine sends")
                               : QStringLiteral("%1 per second").arg(hz),
                       hz);
    const int rate_at = rate_->findData(static_cast<int>(std::lround(settings_.max_rate_hz)));
    if (rate_at >= 0)
        rate_->setCurrentIndex(rate_at);
    form->addRow(QStringLiteral("Address"), addr_edit_);
    form->addRow(QStringLiteral("Name"), name_edit_);
    form->addRow(QStringLiteral("Token"), token_edit_);
    form->addRow(want_edit_);
    form->addRow(compress_);
    form->addRow(QStringLiteral("Updates"), rate_);
    auto *go = new QPushButton(QStringLiteral("Connect"), form_box);
    form->addRow(go);
    col->addWidget(form_box);

    // the engines this editor was connected to, newest first: a click connects again
    recent_box_ = new QWidget(column);
    col->addWidget(recent_box_);

    column->setFixedWidth(420);
    outer->addWidget(column, 0, Qt::AlignHCenter);
    outer->addStretch();
    connect(go, &QPushButton::clicked, this, [this] { start_from_page(); });
    connect(addr_edit_, &QLineEdit::returnPressed, this, [this] { start_from_page(); });
    stack_->addWidget(connect_page_);
    rebuild_recent();
}

void MainWindow::start_from_page()
{
    settings_.name = name_edit_->text().toStdString();
    settings_.want_edit = want_edit_->isChecked();
    settings_.compress = compress_->isChecked();
    settings_.max_rate_hz = rate_->currentData().toDouble();
    connect_to(addr_edit_->text().trimmed(), token_edit_->text());
}

void MainWindow::rebuild_recent()
{
    if (!recent_box_)
        return;
    delete recent_box_->layout();
    for (QObject *o : recent_box_->children())
        if (o->isWidgetType())
            delete o;
    auto *lay = new QVBoxLayout(recent_box_);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    recent_box_->setVisible(!settings_.recent.empty());
    if (settings_.recent.empty())
        return;
    auto *caption = new QLabel(QStringLiteral("RECENT"), recent_box_);
    caption->setObjectName(QStringLiteral("section"));
    lay->addWidget(caption);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (const std::string &a : settings_.recent) {
        const QString addr = QString::fromStdString(a);
        auto *row = new QWidget(recent_box_);
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        rl->setSpacing(0);
        auto *b = new QPushButton(row);
        b->setObjectName(QStringLiteral("recent"));
        b->setFlat(true);
        b->setText(addr);
        b->setFont(mono);
        b->setToolTip(QStringLiteral("Connect to %1").arg(addr));
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setCursor(Qt::PointingHandCursor);
        auto *x = new QToolButton(row);
        x->setObjectName(QStringLiteral("recentforget"));
        x->setText(QStringLiteral("×"));
        x->setToolTip(QStringLiteral("Forget %1").arg(addr));
        rl->addWidget(b, 1);
        rl->addWidget(x);
        lay->addWidget(row);
        connect(b, &QPushButton::clicked, this, [this, addr] { connect_recent(addr); });
        // later: the row goes away under the click
        connect(x, &QToolButton::clicked, this, [this, addr] {
            QTimer::singleShot(0, this, [this, addr] { forget_recent(addr); });
        });
    }
}

QStringList MainWindow::recent_shown() const
{
    QStringList out;
    for (const std::string &a : settings_.recent)
        out << QString::fromStdString(a);
    return out;
}

void MainWindow::connect_recent(const QString &address)
{
    addr_edit_->setText(address);
    start_from_page();
}

void MainWindow::forget_recent(const QString &address)
{
    std::erase(settings_.recent, address.toStdString());
    if (persist_)
        settings_.save(Settings::default_path());
    rebuild_recent();
}

QString explain_connect_error(const QString &reason)
{
    const QString r = reason.toLower();
    const auto has = [&r](const char *s) { return r.contains(QLatin1String(s)); };
    if (has("refused"))
        return QStringLiteral("The host is there, but nothing listens on this port. Is the engine "
                              "running (hyd serve), and on this port?");
    if (has("host not found") || has("not known") || has("no such host") || has("name resolution"))
        return QStringLiteral("No host by this name. Check the spelling, or use its IP address.");
    if (has("network is unreachable") || has("network unreachable") || has("no route"))
        return QStringLiteral("This computer has no route to that network. Check the network "
                              "connection (Wi-Fi, cable, VPN).");
    if (has("no answer") || has("timed out") || has("timeout"))
        return QStringLiteral("No answer. The host may be off or asleep, on another network, or a "
                              "firewall drops the port.");
    if (has("stopped answering"))
        return QStringLiteral("The engine went silent: the host or the network went down.");
    if (has("closed") || has("remote host"))
        return QStringLiteral("The connection was closed before the engine answered. Is it a "
                              "Hydridae engine, of a version this editor understands?");
    if (has("ssl") || has("tls") || has("certificate"))
        return QStringLiteral("A secure connection could not be made: check ws:// against "
                              "wss://.");
    if (has("token"))
        return QStringLiteral("Check the token (the Token field, or HYD_TOKEN).");
    return {};
}

QString MainWindow::connect_error_title() const
{
    return error_title_ ? error_title_->text() : QString();
}

QString MainWindow::connect_error_hint() const
{
    return error_hint_ ? error_hint_->text() : QString();
}

void MainWindow::show_connect_page(const QString &error, bool refused)
{
    error_label_->setText(error);
    const QString addr = QString::fromStdString(settings_.addr);
    error_title_->setText(refused
                              ? QStringLiteral("The engine at %1 refused the connection").arg(addr)
                              : QStringLiteral("Could not connect to %1").arg(addr));
    QString hint = explain_connect_error(error);
    if (refused && hint.isEmpty())
        hint = QStringLiteral("It answered, but did not let this editor in.");
    error_hint_->setText(hint);
    error_hint_->setVisible(!hint.isEmpty());
    error_box_->setVisible(!error.isEmpty());
    addr_edit_->setText(addr);
    rebuild_recent();
    stack_->setCurrentWidget(connect_page_);
    update_menus();
    update_status();
}

void MainWindow::connect_to(const QString &addr, const QString &token)
{
    disconnect();
    protocol::Hello hello;
    hello.client = settings_.client_name();
    hello.role = settings_.want_edit ? protocol::Role::Editor : protocol::Role::Viewer;
    QString t = token;
    if (t.isEmpty())
        t = qEnvironmentVariable("HYD_TOKEN");
    if (!t.isEmpty())
        hello.token = t.toStdString();
    settings_.addr = addr.toStdString();
    // X-41: an engine of this repository sends charts as new points and widget arrays as f32;
    // the rest as the settings say (another engine skips the message)
    protocol::Options options;
    options.series = true;
    options.f32 = true;
    options.compress = settings_.compress;
    options.max_rate_hz = static_cast<float>(settings_.max_rate_hz);
    attach(std::make_unique<client_qt::WebSocketTransport>(addr, hello, options),
           addr.toStdString());
    // X-46: the same again, when the connection is lost
    make_transport_ = [addr, hello, options] {
        return std::make_unique<client_qt::WebSocketTransport>(addr, hello, options);
    };
}

void MainWindow::attach(std::unique_ptr<client::Transport> transport, const std::string &addr)
{
    disconnect();
    transport_ = std::move(transport);
    session_ = std::make_unique<client::Session>(*transport_, addr);
    editor_ = std::make_unique<Editor>(*session_);
    editor_->clipboard_text = system_clipboard_patch; // a fragment copied in another window
    seen_clipboard_ = 0;
    reference_wanted_.reset();
    view_ = new PatchView(*editor_, stack_);
    connect(view_, &PatchView::entering_subpatch, this, [this] { picture_parent(); });
    connect(view_, &PatchView::firmware_requested, this, [this](NodeId id) { open_firmware(id); });
    connect(view_, &PatchView::code_requested, this, [this](NodeId) {
        // after this event: the next poll has the inspector show the node just selected
        QTimer::singleShot(0, this, [this] {
            poll();
            open_code_overlay();
        });
    });
    apply_theme();
    stack_->addWidget(view_);
    panel_canvas_ = std::make_unique<PanelCanvas>(*editor_);
    panel_view_ = new PanelView(*editor_, *panel_canvas_, stack_);
    panel_view_->set_look(view_->look());
    stack_->addWidget(panel_view_);
    apply_lock_key();
    mode_ = ModePill::Mode::Patch;
    stack_->setCurrentWidget(view_);
    logged_ = 0;
    types_seen_ = 0;
    console_->clear();
    marks_.clear();
    shell_->log_mark()->set_lines({});
    inspector_ = new InspectorView(*editor_, inspector_scroll_);
    inspector_->set_look(Look::of(theme()));
    if (!lsp_)
        lsp_ = new PythonLsp(this);
    lsp_->set_remote(session_.get()); // completion by the engine's own server when it has one
    inspector_->set_lsp(lsp_);
    connect(inspector_, &InspectorView::expand_code, this, [this] { open_code_overlay(); });
    connect(inspector_, &InspectorView::left, this, [this] { focus_canvas(); });
    connect(inspector_, &InspectorView::open_firmware, this,
            [this](NodeId id) { open_firmware(id); });
    inspector_->set_panel_mode(mode_ == ModePill::Mode::Panel);
    connect(inspector_, &InspectorView::show_in_patch, this, [this](NodeId id) {
        set_mode(ModePill::Mode::Patch);
        if (editor_ && view_)
            editor_->focus_node(
                id, {static_cast<float>(view_->width()), static_cast<float>(view_->height())});
    });
    inspector_scroll_->setWidget(inspector_);
    inspector_->show(); // created after the window was shown
    had_target_ = true; // the first poll folds the window while nothing is selected
    view_->setFocus();
    apply_mode();
    update_menus();
    update_shell();
}

void MainWindow::open_panel(bool present)
{
    if (!editor_)
        return;
    if (present) { // `--present`: this window shows only the panel, full screen
        detach_panel(false);
        set_mode(ModePill::Mode::Panel);
        set_present(true);
    } else { // `--panel`: the panel in a window of its own
        detach_panel(true);
    }
}

void MainWindow::set_mode(ModePill::Mode mode)
{
    if (!editor_ || !panel_view_)
        return;
    if (mode == ModePill::Mode::Panel && panel_) { // the panel is in its own window: bring it up
        panel_->show();
        panel_->raise();
        panel_->activateWindow();
        return;
    }
    if (mode_ == mode)
        return;
    if (presenting_)
        set_present(false);
    save_layout(); // the windows of the mode we leave
    mode_ = mode;
    stack_->setCurrentWidget(mode == ModePill::Mode::Panel ? static_cast<QWidget *>(panel_view_)
                                                           : static_cast<QWidget *>(view_));
    (mode == ModePill::Mode::Panel ? static_cast<QWidget *>(panel_view_)
                                   : static_cast<QWidget *>(view_))
        ->setFocus();
    apply_mode();
    update_menus();
    update_shell();
}

void MainWindow::apply_mode()
{
    const bool panel = mode_ == ModePill::Mode::Panel;
    apply_lock();
    // the inspector keeps a layout of its own in each mode
    const auto it = settings_.layout.find(layout_key(inspector_window_).toStdString());
    if (it != settings_.layout.end())
        inspector_window_->apply_layout(it->second);
    else
        inspector_window_->reset();
    if (inspector_) { // folded while nothing is selected; the saved fold is the user's
        had_target_ = inspector_->has_target();
        inspector_window_->set_auto_folded(!had_target_);
    }
    shell_->mode_pill()->set_mode(mode_);
    if (inspector_)
        inspector_->set_panel_mode(panel);
}

QKeySequence MainWindow::lock_key() const
{
    const QKeySequence k(QString::fromStdString(settings_.lock_key), QKeySequence::PortableText);
    return k.isEmpty()
               ? QKeySequence(QString::fromLatin1(default_lock_key.data(),
                                                  static_cast<qsizetype>(default_lock_key.size())))
               : k;
}

void MainWindow::apply_lock_key()
{
    const QKeySequence k = lock_key();
    if (QAction *a = action(QStringLiteral("view.run_mode")))
        a->setShortcut(k);
    if (view_)
        view_->set_lock_key(k);
    if (panel_view_)
        panel_view_->set_lock_key(k);
    if (panel_)
        panel_->set_lock_key(k);
}

void MainWindow::set_lock_key(const QKeySequence &key)
{
    if (key.isEmpty())
        return;
    settings_.lock_key = key.toString(QKeySequence::PortableText).toStdString();
    apply_lock_key();
    if (persist_)
        settings_.save(Settings::default_path());
    update_menus();
}

QString MainWindow::key_owner(const QKeySequence &key) const
{
    for (const auto &[id, a] : actions_)
        if (id != QStringLiteral("view.run_mode") && !a->shortcut().isEmpty() &&
            a->shortcut() == key)
            return a->text().remove(QLatin1Char('&'));
    // the keys of the canvas and the window that are not menu commands (N, B, F11, Esc…)
    for (const auto &[keys, what] : shortcut_list(settings_.lock_key)) {
        if (keys == settings_.lock_key)
            continue;
        for (const QString &one : QString::fromStdString(keys).split(QStringLiteral(" / ")))
            if (QKeySequence(one.trimmed(), QKeySequence::PortableText) == key)
                return QString::fromStdString(what);
    }
    return {};
}

bool MainWindow::locked() const
{
    // the patch in run mode, the panel out of Arrange (Ctrl+E either way)
    return mode_ == ModePill::Mode::Panel ? panel_canvas_ && !panel_canvas_->arrange
                                          : editor_ && editor_->run_mode;
}

void MainWindow::apply_lock()
{
    // locked, the canvas is for running: Palette and Inspector step aside; they come back as
    // they were (shown, place, size) when it is unlocked
    if (!palette_window_ || !widgets_window_ || !inspector_window_)
        return; // not built yet
    const bool panel = mode_ == ModePill::Mode::Panel;
    const bool lock = locked();
    palette_window_->set_available(!panel && !lock);
    // the Widgets list only while the panel is edited (Arrange; owner, 2026-12-03)
    widgets_window_->set_available(panel && !lock && session_ && session_->can_edit());
    inspector_window_->set_available(!lock);
}

QString MainWindow::layout_key(const FloatingWindow *w) const
{
    if (w == inspector_window_ && mode_ == ModePill::Mode::Panel)
        return QStringLiteral("panel.inspector");
    return w->id();
}

void MainWindow::detach_panel(bool on)
{
    if (!editor_ || !panel_view_)
        return;
    if (on == (panel_ != nullptr)) {
        if (on) {
            panel_->show();
            panel_->raise();
        }
        return;
    }
    if (on) {
        if (presenting_)
            set_present(false);
        if (mode_ == ModePill::Mode::Panel)
            set_mode(ModePill::Mode::Patch); // before the view leaves the stack
        stack_->removeWidget(panel_view_);
        panel_ = std::make_unique<PanelWindow>(panel_view_);
        connect(panel_.get(), &PanelWindow::toggle_arrange_requested, this,
                [this] { toggle_panel_arrange(); });
        connect(panel_.get(), &PanelWindow::attach_requested, this,
                [this] { detach_panel(false); });
        panel_->set_lock_key(lock_key());
        panel_->show();
        panel_->raise();
    } else {
        PanelWindow *w = panel_.release();
        w->hide();
        stack_->addWidget(w->release_view());
        w->deleteLater();
    }
    update_menus();
    update_shell();
}

void MainWindow::set_present(bool on)
{
    if (on == presenting_)
        return;
    if (on && (!panel_view_ || mode_ != ModePill::Mode::Panel || panel_))
        return;
    presenting_ = on;
    panel_view_->set_present(on);
    shell_->set_present(on);
    esc_->setEnabled(on);
    if (on) {
        showFullScreen();
        panel_view_->setFocus();
    } else {
        showNormal();
    }
    update_menus();
}

void MainWindow::toggle_panel_arrange()
{
    if (!panel_canvas_ || !session_ || !session_->can_edit() || presenting_)
        return;
    panel_canvas_->arrange = !panel_canvas_->arrange;
    if (!panel_canvas_->arrange)
        panel_canvas_->selected.reset();
    panel_view_->refresh(); // the bars and the aids follow the mode
    update_menus();
    update_shell();
}

void MainWindow::teardown_panel()
{
    if (presenting_)
        set_present(false);
    if (panel_) { // the view is not the window's: it goes with the rest
        panel_->release_view();
        panel_.reset();
    }
    if (panel_view_) {
        stack_->removeWidget(panel_view_);
        delete panel_view_;
        panel_view_ = nullptr;
    }
    panel_canvas_.reset();
    mode_ = ModePill::Mode::Patch;
}

QString MainWindow::ask_path(bool saving)
{
    if (!session_)
        return {};
    FileDialog dlg(*session_, saving, this);
    dlg.set_look(Look::of(theme()));
    // where the last file was taken from or put (any dialog; kept in editor.json); else the
    // folder of the patch that is open
    prepare_dialog(dlg);
    if (!std::ranges::any_of(settings_.recent_dirs,
                             [](const std::string &d) { return d.starts_with('/'); }) &&
        session_->snapshot.doc.path && session_->snapshot.doc.path->starts_with('/'))
        dlg.start_in(QString::fromStdString(parent_dir(*session_->snapshot.doc.path)));
    // the listing comes from the engine: poll until it has arrived
    QTimer pump;
    connect(&pump, &QTimer::timeout, &dlg, [this, &dlg] {
        session_->poll();
        dlg.refresh();
    });
    pump.start(10);
    const bool ok = dlg.exec() == QDialog::Accepted;
    remember_dialog(dlg, ok); // the folder goes first among the recent ones
    return ok ? dlg.accepted_path() : QString();
}

QString MainWindow::ask_folder(const QString &title, const QString &start)
{
    if (!session_)
        return {};
    FileDialog dlg(*session_, false, this);
    dlg.choose_folder(title);
    dlg.set_look(Look::of(theme()));
    prepare_dialog(dlg); // the last folder, unless the field names one
    if (start.startsWith(QLatin1Char('/')))
        dlg.start_in(start);
    QTimer pump; // the listing comes from the engine
    connect(&pump, &QTimer::timeout, &dlg, [this, &dlg] {
        session_->poll();
        dlg.refresh();
    });
    pump.start(10);
    const bool ok = dlg.exec() == QDialog::Accepted;
    remember_dialog(dlg, ok);
    return ok ? dlg.accepted_path() : QString();
}

void MainWindow::open_settings()
{
    SettingsDialog dlg(settings_, session_.get(), lsp_ ? lsp_->server() : QString(), this);
    if (session_)
        dlg.set_browse_folder([this](const QString &title, const QString &start) {
            return ask_folder(title, start);
        });
    // the engine's answer comes through the session: poll until the dialog closes
    QTimer pump;
    connect(&pump, &QTimer::timeout, &dlg, [this, &dlg] {
        if (session_)
            session_->poll();
        dlg.refresh();
    });
    pump.start(10);
    if (dlg.exec() == QDialog::Accepted)
        apply_settings(dlg.settings());
}

void MainWindow::apply_settings(const editor::Settings &s)
{
    const bool theme = s.theme != settings_.theme, scale = s.scale != settings_.scale;
    settings_.name = s.name;
    settings_.theme = s.theme;
    settings_.scale = s.scale;
    if (name_edit_)
        name_edit_->setText(QString::fromStdString(settings_.client_name()));
    if (scale)
        apply_scale();
    if (theme)
        apply_theme();
    if (persist_)
        settings_.save(Settings::default_path());
    update_menus();
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    settings_.window = saveGeometry().toBase64().toStdString();
    save_layout(); // the floating windows too, and the file is written
    QMainWindow::closeEvent(e);
}

void MainWindow::disconnect()
{
    // X-46: no more tries (connect_to sets the maker again after this)
    make_transport_ = nullptr;
    active_preset_.clear();
    preset_storing_ = false;
    presets_asked_.invalidate();
    reconnecting_ = false;
    reconnect_attempt_ = 0;
    if (reconnect_timer_)
        reconnect_timer_->stop();
    if (banner_)
        banner_->hide();
    if (lsp_)
        lsp_->set_remote(nullptr); // the session goes
    teardown_panel();
    devices_.reset();
    if (firmware_)
        firmware_->close_back(false); // it holds the editor that goes now
    if (inspector_) {
        inspector_scroll_->takeWidget();
        delete inspector_;
        inspector_ = nullptr;
        inspector_window_->set_caption(QString());
    }
    if (view_) {
        stack_->removeWidget(view_);
        delete view_;
        view_ = nullptr;
    }
    editor_.reset();
    session_.reset();
    transport_.reset();
}

void MainWindow::picture_parent()
{
    // the parent patch behind an open subpatch; a deeper one keeps the picture of the top
    if (view_ && !shell_->inset())
        shell_->set_backdrop(view_->grab());
}

void MainWindow::open_code_overlay()
{
    if (!inspector_ || !inspector_->code_edit() || editor_->selection.size() != 1)
        return;
    const protocol::NodeView *n = session_->snapshot.node(*editor_->selection.begin());
    if (!n)
        return;
    if (!code_overlay_) {
        code_overlay_ = new CodeOverlay(shell_);
        code_overlay_->set_look(Look::of(theme()));
    }
    const NodeId id = n->id;
    // back into the inspector with what was typed; applied only by Ctrl+Enter (as there)
    code_overlay_->on_close = [this, id](const QString &text, int cursor) {
        if (!inspector_ || !inspector_->code_edit() || editor_->selection.size() != 1 ||
            *editor_->selection.begin() != id)
            return;
        QPlainTextEdit *e = inspector_->code_edit();
        if (e->toPlainText() != text)
            e->setPlainText(text);
        QTextCursor c = e->textCursor();
        c.setPosition(std::clamp(cursor, 0, static_cast<int>(text.size())));
        e->setTextCursor(c);
        e->setFocus();
    };
    code_overlay_->on_apply = [this, id](const QString &text) {
        if (!inspector_ || !inspector_->code_edit() || editor_->selection.size() != 1 ||
            *editor_->selection.begin() != id)
            return;
        inspector_->code_edit()->setPlainText(text);
        if (inspector_->apply_button() && inspector_->apply_button()->isEnabled())
            inspector_->apply_button()->click();
    };
    QPlainTextEdit *e = inspector_->code_edit();
    code_overlay_->open(e->toPlainText(), e->textCursor().position(), n->ty == "py", lsp_);
    code_overlay_->editor()->setReadOnly(!editor_->free());
}

void MainWindow::open_firmware(NodeId id)
{
    if (!editor_ || !session_ || !session_->snapshot.node(id))
        return;
    if (!firmware_) {
        firmware_ = new FirmwareDesigner(shell_);
        firmware_->set_look(Look::of(theme()));
    }
    firmware_->open(*editor_, id);
}

Theme MainWindow::theme() const
{
    if (settings_.theme == "Light")
        return Theme::Light;
    // System: the scheme of the desktop (owner, 2026-12-04); one that does not say (no portal)
    // is taken as light, as most are
    if (settings_.theme == "System")
        return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark ? Theme::Dark
                                                                                     : Theme::Light;
    return Theme::Dark;
}

void MainWindow::apply_theme()
{
    const Theme t = theme();
    const Look look = Look::of(t);
    install_app_style(look);
    qApp->setStyleSheet(app_stylesheet(look, settings_.scale));
    shell_->set_look(look);
    if (command_line_)
        command_line_->set_look(look);
    if (presets_popup_)
        presets_popup_->set_look(look);
    if (header_)
        header_->set_look(look);
    if (palette_)
        palette_->set_look(look);
    if (inspector_)
        inspector_->set_look(look);
    if (code_overlay_)
        code_overlay_->set_look(look);
    if (firmware_)
        firmware_->set_look(look);
    if (view_)
        view_->set_theme(t);
    for (ReferenceWindow *w : findChildren<ReferenceWindow *>(Qt::FindDirectChildrenOnly))
        w->set_theme(t);
    if (panel_view_)
        panel_view_->set_look(look);
    if (widgets_)
        widgets_->set_look(look);
}

// ------------------------------------------------------------------ docks

void MainWindow::build_windows()
{
    // Palette, Inspector and the full log are floating windows over the canvas (M12-03): children
    // of the shell, not docks. Where they go by default, from the size of the main window.
    const auto px = [](int v, double sc) { return static_cast<int>(v * sc + 0.5); };
    palette_window_ = shell_->add_window(QStringLiteral("palette"), QStringLiteral("Palette"));
    palette_window_->set_min_size({160, 120});
    palette_window_->set_default_rect([px](const QSize &p, double sc) {
        return QRect(px(8, sc), px(42, sc), px(198, sc),
                     std::max(px(120, sc), std::min(px(460, sc), p.height() - px(50, sc))));
    });
    palette_ = new PaletteView(palette_window_);
    palette_window_->set_content(palette_);
    connect(palette_, &PaletteView::chosen, this,
            [this](const QString &t) { add_from_palette(t); });
    connect(palette_, &PaletteView::left, this, [this] { focus_canvas(); });
    // a query widens the window to 240 px for the hits; it narrows again when the query is cleared
    connect(palette_, &PaletteView::searching, this, [this, px](bool on) {
        const QRect r = palette_window_->normal_rect();
        if (on && palette_prev_width_ == 0) {
            palette_prev_width_ = r.width();
            palette_window_->resize_normal(
                {std::max(r.width(), px(240, settings_.scale)), r.height()});
        } else if (!on && palette_prev_width_ > 0) {
            palette_window_->resize_normal({palette_prev_width_, r.height()});
            palette_prev_width_ = 0;
        }
    });

    inspector_window_ =
        shell_->add_window(QStringLiteral("inspector"), QStringLiteral("Inspector"));
    inspector_window_->set_min_size({220, 60});
    inspector_window_->set_default_rect([px](const QSize &p, double sc) {
        // under the row of the host name (top right), as the palette is under the menu button
        return QRect(p.width() - px(288, sc), px(42, sc), px(280, sc),
                     std::max(px(120, sc), std::min(px(380, sc), p.height() - px(50, sc))));
    });
    inspector_scroll_ = new QScrollArea(inspector_window_);
    inspector_scroll_->setWidgetResizable(true);
    inspector_scroll_->setFrameShape(QFrame::NoFrame);
    inspector_scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    inspector_window_->set_content(inspector_scroll_);
    inspector_window_->set_caption(QString());

    // the Widgets window of the panel mode: the widgets of the patch with the flag On panel
    widgets_window_ = shell_->add_window(QStringLiteral("widgets"), QStringLiteral("Widgets"));
    widgets_window_->set_min_size({180, 120});
    widgets_window_->set_default_rect([px](const QSize &p, double sc) {
        return QRect(px(8, sc), px(42, sc), px(220, sc),
                     std::max(px(120, sc), std::min(px(320, sc), p.height() - px(50, sc))));
    });
    widgets_ = new WidgetsList(widgets_window_);
    widgets_window_->set_content(widgets_);
    widgets_window_->set_available(false); // the patch mode comes first
    connect(widgets_, &WidgetsList::on_panel_toggled, this, [this](NodeId id, bool on) {
        // a widget gets on the panel from the patch: with this flag, never from the panel itself
        if (!panel_canvas_)
            return;
        if (on)
            panel_canvas_->put_on_panel(id);
        else
            panel_canvas_->remove_from_panel(id);
    });
    connect(widgets_, &WidgetsList::row_clicked, this, [this](NodeId id) {
        if (!panel_canvas_ || !editor_)
            return;
        const auto *n = session_->snapshot.node(id);
        panel_canvas_->selected = n && n->panel ? std::optional<NodeId>(id) : std::nullopt;
        editor_->selection = {id}; // the inspector shows it
    });
    connect(widgets_, &WidgetsList::go_to_patch, this, [this] { set_mode(ModePill::Mode::Patch); });
    connect(widgets_, &WidgetsList::note_requested, this, [this] {
        // a note at the free place under the other objects, then opened for writing
        if (panel_canvas_)
            panel_canvas_->new_note_free();
    });

    // the full log: hidden until View → Log window (the log in the corner of the canvas shows only
    // the last lines, M12-02)
    log_window_ = shell_->add_window(QStringLiteral("log"), QStringLiteral("Log"));
    log_window_->set_default_shown(false);
    log_window_->set_shown(false);
    log_window_->set_min_size({240, 120});
    log_window_->set_default_rect([px](const QSize &p, double sc) {
        const int w = std::min(px(560, sc), p.width() - px(16, sc));
        const int h = std::min(px(300, sc), p.height() - px(60, sc));
        return QRect((p.width() - w) / 2, p.height() - h - px(24, sc), w, h);
    });
    auto *cbox = new QWidget(log_window_);
    auto *clay = new QVBoxLayout(cbox);
    clay->setContentsMargins(6, 6, 6, 6);
    console_ = new QPlainTextEdit(cbox);
    console_->setReadOnly(true);
    console_->setMaximumBlockCount(1000);
    auto *clear = new QPushButton(QStringLiteral("clear"), cbox);
    clay->addWidget(console_);
    clay->addWidget(clear, 0, Qt::AlignRight);
    connect(clear, &QPushButton::clicked, this, [this] {
        console_->clear();
        marks_.clear();
        shell_->log_mark()->set_lines({});
    });
    log_window_->set_content(cbox);

    for (FloatingWindow *w : {palette_window_, inspector_window_, widgets_window_, log_window_})
        connect(w, &FloatingWindow::changed, this, [this] {
            save_layout();
            update_menus();
        });
}

void MainWindow::save_layout()
{
    for (FloatingWindow *w : shell_->windows()) {
        editor::WindowLayout l = w->layout();
        if (w == palette_window_ && palette_prev_width_ > 0)
            l.w = palette_prev_width_; // the width a search borrowed is not the user's
        settings_.layout[layout_key(w).toStdString()] = l;
    }
    if (persist_)
        settings_.save(Settings::default_path());
}

void MainWindow::apply_layouts()
{
    for (FloatingWindow *w : shell_->windows()) {
        const auto it = settings_.layout.find(w->id().toStdString());
        if (it != settings_.layout.end())
            w->apply_layout(it->second);
    }
}

void MainWindow::show_window(FloatingWindow *w, bool on)
{
    w->set_shown(on);
    if (on)
        shell_->raise_window(w);
    save_layout();
}

void MainWindow::update_palette()
{
    palette_->set_types(session_ ? session_->node_types : std::vector<NodeDoc>{});
    palette_->set_read_only(!session_ || !session_->can_edit());
}

void MainWindow::add_from_palette(const QString &type)
{
    if (!editor_ || !view_)
        return;
    editor_->add_from_palette(
        type.toStdString(),
        {static_cast<float>(view_->width()), static_cast<float>(view_->height())},
        // under the mouse: over the canvas now, else where it was over the canvas last (a click
        // in the palette is over the palette)
        view_->mouse_over() ? view_->mouse_over() : view_->last_cursor());
}

void MainWindow::update_console()
{
    if (!session_)
        return;
    // the session keeps at most 1000 lines; print what is new
    const auto &logs = session_->logs;
    const Look look = Look::of(theme());
    if (logged_ > logs.size())
        logged_ = 0;
    const bool any_new = logged_ < logs.size();
    for (std::size_t i = logged_; i < logs.size(); ++i) {
        QString line = QString::fromStdString(logs[i].text);
        if (logs[i].node)
            line = QStringLiteral("#%1  ").arg(logs[i].node->v) + line;
        // an error line is brighter than the others, not red (M12-01): `error` against `weak`
        const Rgba col = logs[i].error ? look.error : look.weak;
        console_->appendHtml(QStringLiteral("<span style=\"color:#%1%2%3\">%4</span>")
                                 .arg(col.r, 2, 16, QLatin1Char('0'))
                                 .arg(col.g, 2, 16, QLatin1Char('0'))
                                 .arg(col.b, 2, 16, QLatin1Char('0'))
                                 .arg(line.toHtmlEscaped()));
        // the watermark: one line each, with the time of arrival
        LogMark::Line m;
        m.time = QTime::currentTime().toString(QStringLiteral("HH:mm:ss"));
        if (logs[i].node)
            m.node = QStringLiteral("#%1").arg(logs[i].node->v);
        m.text = QString::fromStdString(logs[i].text).simplified();
        m.error = logs[i].error;
        marks_.push_back(std::move(m));
        if (marks_.size() > static_cast<std::size_t>(LogMark::max_lines))
            marks_.erase(marks_.begin());
    }
    logged_ = logs.size();
    if (any_new)
        shell_->log_mark()->set_lines(marks_);
}

// ------------------------------------------------------------------ menus

void MainWindow::build_menus()
{
    // one popup menu behind the menu button: the header (LED, address, role, action), then the
    // four menus as submenus that open to the right (no menu bar, M12-02)
    main_menu_ = new QMenu(this);
    main_menu_->setObjectName(QStringLiteral("mainmenu"));
    main_menu_->setAttribute(Qt::WA_NoMouseReplay); // a second click on the button closes the menu
    header_ = new MenuHeader(main_menu_);
    auto *header_action = new QWidgetAction(main_menu_);
    header_action->setDefaultWidget(header_);
    main_menu_->addAction(header_action);
    main_menu_->addSeparator();
    connect(header_, &MenuHeader::action_clicked, this, [this] {
        main_menu_->hide();
        this->header_action();
    });
    connect(shell_->menu_button(), &MenuButton::pressed, this, [this] {
        if (main_menu_->isVisible()) {
            main_menu_->hide();
            return;
        }
        shell_->menu_button()->set_open(true);
        auto *b = shell_->menu_button();
        main_menu_->popup(b->mapToGlobal(QPoint(0, b->height() + 4)));
    });
    connect(main_menu_, &QMenu::aboutToShow, this, [this] {
        update_menus();
        update_shell();
    });
    connect(main_menu_, &QMenu::aboutToHide, this,
            [this] { shell_->menu_button()->set_open(false); });

    struct Def
    {
        Menu menu;
        const char *title;
    };
    const MenuState none;
    const auto add_item = [this](QMenu *m, const MenuItem &it) {
        if (it.separator) {
            m->addSeparator();
            return;
        }
        auto *a = m->addAction(QString::fromStdString(it.label));
        a->setData(QString::fromStdString(it.id));
        if (!it.shortcut.empty())
            a->setShortcut(QKeySequence(QString::fromStdString(it.shortcut)));
        a->setShortcutContext(Qt::WindowShortcut);
        a->setCheckable(it.checkable);
        const QString id = QString::fromStdString(it.id);
        actions_[id] = a;
        addAction(a); // the shortcuts work while the menu is closed
        connect(a, &QAction::triggered, this, [this, id] { trigger(id); });
    };
    for (const Def &d : {Def{Menu::File, "File"}, Def{Menu::Edit, "Edit"}, Def{Menu::View, "View"},
                         Def{Menu::Help, "Help"}}) {
        QMenu *m = main_menu_->addMenu(QString::fromLatin1(d.title));
        menus_[d.menu] = m;
        for (const MenuItem &it : menu_items(d.menu, none))
            add_item(m, it);
        connect(m, &QMenu::aboutToShow, this, [this] { update_menus(); });
    }
    // Settings and Disconnect right in the main menu, under the submenus (owner, 2026-12-07)
    main_menu_->addSeparator();
    menus_[Menu::Top] = main_menu_;
    for (const MenuItem &it : menu_items(Menu::Top, none))
        add_item(main_menu_, it);
    // View -> Scale
    QMenu *scale = menus_[Menu::View]->addMenu(QStringLiteral("Scale"));
    for (const char *sc : {"75", "100", "125", "150", "175", "200"}) {
        auto *a = scale->addAction(QString::fromLatin1(sc) + QStringLiteral(" %"));
        const QString id = QStringLiteral("view.scale.") + QString::fromLatin1(sc);
        a->setCheckable(true);
        actions_[id] = a;
        connect(a, &QAction::triggered, this, [this, id] { trigger(id); });
    }
    // View -> Theme
    QMenu *theme = menus_[Menu::View]->addMenu(QStringLiteral("Theme"));
    for (const char *t : {"Dark", "Light", "System"}) {
        auto *a = theme->addAction(QString::fromLatin1(t));
        const QString id = QStringLiteral("view.theme.") + QString::fromLatin1(t);
        a->setCheckable(true);
        actions_[id] = a;
        connect(a, &QAction::triggered, this, [this, id] { trigger(id); });
    }
}

void MainWindow::focus_canvas()
{
    if (QWidget *v = stack_ ? stack_->currentWidget() : nullptr;
        v && (v == view_ || v == panel_view_))
        v->setFocus(Qt::OtherFocusReason);
}

void MainWindow::focus_palette_search()
{
    if (!palette_ || !palette_window_ || !palette_window_->available())
        return; // the panel mode, or locked: no palette
    if (palette_window_->collapsed())
        palette_window_->set_collapsed(false);
    if (!palette_window_->shown() || !palette_window_->isVisible()) {
        show_window(palette_window_, true);
        update_menus();
    } else {
        shell_->raise_window(palette_window_);
    }
    palette_->search_field()->setFocus(Qt::ShortcutFocusReason);
    palette_->search_field()->selectAll();
}

void MainWindow::open_command_line()
{
    update_menus(); // what is enabled now
    std::map<const QAction *, QString> ids;
    for (const auto &[id, a] : actions_)
        ids[a] = id;
    std::vector<CommandLine::Command> commands;
    const std::function<void(const QMenu *, const QString &)> walk = [&](const QMenu *m,
                                                                         const QString &path) {
        for (const QAction *a : m->actions()) {
            if (a->isSeparator() || !a->isVisible())
                continue;
            const QString label = a->text().remove(QLatin1Char('&'));
            if (a->menu()) {
                walk(a->menu(), path.isEmpty() ? label : path + QStringLiteral(" › ") + label);
                continue;
            }
            const auto it = ids.find(a);
            if (it == ids.end() || !a->isEnabled())
                continue;
            commands.push_back({it->second,
                                QString::fromStdString(command_name(it->second.toStdString())),
                                path.isEmpty() ? label : path + QStringLiteral(" › ") + label,
                                a->shortcut().toString(QKeySequence::NativeText)});
        }
    };
    walk(main_menu_, QString());
    command_line_->set_look(Look::of(theme()));
    command_line_->open(std::move(commands));
}

bool MainWindow::active_preset_modified() const
{
    return session_ && !active_preset_.isEmpty() && session_->widget_inputs != inputs_at_preset_;
}

void MainWindow::recall_preset(const QString &name)
{
    if (!session_ || !session_->supports_panel_batch() ||
        !(session_->can_edit() || session_->viewers_control))
        return;
    session_->recall_preset(name.toStdString());
    session_->note("preset recalled: " + name.toStdString());
    active_preset_ = name;
    inputs_at_preset_ = session_->widget_inputs;
    update_presets();
}

bool MainWindow::recall_preset_at(int n)
{
    if (!session_ || !session_->presets || n < 1 ||
        n > static_cast<int>(session_->presets->size()) ||
        !(session_->can_edit() || session_->viewers_control))
        return false;
    const QString name =
        QString::fromStdString((*session_->presets)[static_cast<std::size_t>(n - 1)]);
    recall_preset(name);
    show_banner(QStringLiteral("Preset %1: %2").arg(n).arg(name), 1200);
    return true;
}

bool MainWindow::store_preset_at(int n)
{
    if (!session_ || !session_->can_edit() || !session_->supports_panel_batch() ||
        !session_->presets || n < 1)
        return false;
    const auto &names = *session_->presets;
    QString name;
    if (n <= static_cast<int>(names.size())) {
        name = QString::fromStdString(names[static_cast<std::size_t>(n - 1)]);
    } else { // a new one, at the end
        for (int i = static_cast<int>(names.size()) + 1;; ++i) {
            name = QStringLiteral("preset %1").arg(i);
            if (std::ranges::find(names, name.toStdString()) == names.end())
                break;
        }
    }
    store_preset_named(name);
    show_banner(QStringLiteral("Stored into preset %1: %2")
                    .arg(std::min(n, static_cast<int>(names.size()) + 1))
                    .arg(name),
                1500);
    return true;
}

void MainWindow::store_preset_named(const QString &name)
{
    if (!session_ || !session_->can_edit() || !session_->supports_panel_batch())
        return;
    const QString n = name.trimmed();
    if (n.isEmpty())
        return;
    const bool replaced =
        session_->presets &&
        std::ranges::find(*session_->presets, n.toStdString()) != session_->presets->end();
    session_->store_preset(n.toStdString());
    session_->note((replaced ? "preset replaced with the values now: " : "preset stored: ") +
                   n.toStdString());
    preset_storing_ = true; // until the names come back with it
    active_preset_ = n;
    inputs_at_preset_ = session_->widget_inputs;
    update_presets();
}

void MainWindow::delete_preset(const QString &name)
{
    if (!session_ || !session_->can_edit())
        return;
    session_->delete_preset(name.toStdString());
    session_->note("preset deleted: " + name.toStdString());
    if (active_preset_ == name)
        active_preset_.clear();
    update_presets();
}

void MainWindow::open_presets(const QPoint &global)
{
    if (!presets_popup_) {
        presets_popup_ = new PresetsPopup(this);
        presets_popup_->set_look(Look::of(theme()));
        connect(presets_popup_, &PresetsPopup::recall, this,
                [this](const QString &n) { recall_preset(n); });
        connect(presets_popup_, &PresetsPopup::store, this,
                [this](const QString &n) { store_preset_named(n); });
        connect(presets_popup_, &PresetsPopup::remove, this,
                [this](const QString &n) { delete_preset(n); });
        connect(presets_popup_, &PresetsPopup::closed, this,
                [this] { shell_->mode_pill()->set_presets_open(false); });
    }
    if (session_)
        session_->ask_presets();
    presets_asked_.restart();
    update_presets();
    shell_->mode_pill()->set_presets_open(true);
    presets_popup_->open_at(global);
}

void MainWindow::open_presets()
{
    if (presets_popup_ && presets_popup_->isVisible()) {
        presets_popup_->hide();
        return;
    }
    if (presenting_) { // from the top right corner, its right edge at the edge of the window
        const QPoint corner = shell_->mapToGlobal(QPoint(shell_->width(), 0));
        open_presets(QPoint(corner.x() - 300 - 8, corner.y() + 8));
        return;
    }
    ModePill *pill = shell_->mode_pill();
    const QRect b = pill->part_rect(ModePill::Part::Presets);
    open_presets(pill->mapToGlobal(QPoint(b.left(), pill->height() + 4)));
}

void MainWindow::update_presets()
{
    PresetsPopup::State st;
    if (!session_ || !session_->welcomed || reconnecting_) {
        st.note = QStringLiteral("Not connected.");
    } else if (!session_->supports_panel_batch()) {
        st.note = QStringLiteral("This engine has no presets.");
    } else {
        // unknown (a new document, a new connection) or old: asked again; often while the
        // window is open, another editor may change them
        const int every = !session_->presets                                ? 500
                          : (presets_popup_ && presets_popup_->isVisible()) ? 1000
                                                                            : 5000;
        if (!presets_asked_.isValid() || presets_asked_.elapsed() > every) {
            presets_asked_.restart();
            session_->ask_presets();
        }
        if (session_->presets)
            for (const std::string &n : *session_->presets)
                st.names << QString::fromStdString(n);
        else
            st.note = QStringLiteral("…");
        if (st.names.contains(active_preset_))
            preset_storing_ = false;
        else if (session_->presets && !preset_storing_)
            active_preset_.clear(); // deleted, or another document
        st.active = active_preset_;
        st.modified = active_preset_modified();
        st.can_store = session_->can_edit();
        st.can_recall = session_->can_edit() || session_->viewers_control;
    }
    if (presets_popup_ && presets_popup_->isVisible())
        presets_popup_->set_state(st);
    else if (presets_popup_)
        presets_popup_->set_state(st); // cheap when unchanged; ready for the next open
}

void MainWindow::update_menus()
{
    MenuState st;
    if (editor_)
        st = editor_->menu_state();
    st.devices_open = devices_ && devices_->isVisible();
    st.panel_detached = panel_ != nullptr;
    st.snap_on = !view_ || view_->canvas().snapping;
    st.log_shown = shell_->log_shown();
    st.lock_key = settings_.lock_key;
    st.log_window_open = log_window_ && log_window_->shown();
    st.palette_open = palette_window_ && palette_window_->shown();
    st.inspector_open = inspector_window_ && inspector_window_->shown();
    for (const auto &[menu, qm] : menus_) {
        for (const MenuItem &it : menu_items(menu, st)) {
            if (it.separator)
                continue;
            if (QAction *a = action(QString::fromStdString(it.id))) {
                a->setEnabled(it.enabled &&
                              (editor_ != nullptr || it.id.starts_with("file.quit") ||
                               it.id.starts_with("help.") || it.id.starts_with("view.log") ||
                               it.id == "file.settings" || it.id == "view.palette" ||
                               it.id == "view.inspector" || it.id == "view.lock_key"));
                if (it.checkable)
                    a->setChecked(it.checked);
            }
        }
    }
    // Ctrl+E: in the panel it arranges and locks the panel, in the patch it runs and locks the
    // patch
    if (QAction *a = action(QStringLiteral("view.run_mode")))
        a->setChecked(mode_ == ModePill::Mode::Panel ? panel_canvas_ && !panel_canvas_->arrange
                                                     : editor_ && editor_->run_mode);
    if (QAction *a = action(QStringLiteral("edit.select_all"));
        a && mode_ == ModePill::Mode::Panel) // the lock of the panel counts, not the patch's
        a->setEnabled(panel_canvas_ && panel_canvas_->arrange && session_ && session_->can_edit());
    for (const char *t : {"Dark", "Light", "System"})
        if (QAction *a = action(QStringLiteral("view.theme.") + QString::fromLatin1(t)))
            a->setChecked(settings_.theme == t);
    for (const char *sc : {"75", "100", "125", "150", "175", "200"})
        if (QAction *a = action(QStringLiteral("view.scale.") + QString::fromLatin1(sc)))
            a->setChecked(std::fabs(settings_.scale * 100 - QString::fromLatin1(sc).toDouble()) <
                          1);
}

void MainWindow::trigger(const QString &id)
{
    struct Repaint // what an action changes locally (the selection, the mode) shows at once
    {
        MainWindow *w;
        ~Repaint()
        {
            if (w->view_)
                w->view_->refresh();
        }
    } repaint{this};
    if (id == QStringLiteral("file.quit")) {
        close();
        return;
    }
    if (id == QStringLiteral("file.settings")) {
        open_settings();
        return;
    }
    if (id == QStringLiteral("file.copy_files")) { // between this computer and the engine's (X-48)
        if (!session_)
            return;
        FileCopyDialog dlg(*session_, Look::of(theme()), this);
        dlg.exec();
        return;
    }
    if (id == QStringLiteral("file.disconnect")) {
        disconnect();
        show_connect_page({});
        return;
    }
    if (id == QStringLiteral("view.detach_panel")) {
        detach_panel(!panel_);
        return;
    }
    if (id == QStringLiteral("view.snap")) { // guides and equal gaps, for the patch and the panel
        const bool on = !(view_ && view_->canvas().snapping);
        if (view_)
            view_->canvas().snapping = on;
        if (panel_canvas_)
            panel_canvas_->snapping = on;
        update_menus();
        return;
    }
    if (id == QStringLiteral("view.log")) {
        shell_->set_log_shown(!shell_->log_shown());
        update_menus();
        return;
    }
    if (id == QStringLiteral("view.log_window")) {
        show_window(log_window_, !log_window_->shown());
        update_menus();
        return;
    }
    if (id == QStringLiteral("view.palette") || id == QStringLiteral("view.inspector")) {
        FloatingWindow *w =
            id == QStringLiteral("view.palette") ? palette_window_ : inspector_window_;
        show_window(w, !w->shown());
        update_menus();
        return;
    }
    if (id == QStringLiteral("view.devices")) {
        if (devices_ && devices_->isVisible()) {
            devices_->hide();
        } else if (session_) {
            if (!devices_)
                devices_ = std::make_unique<DevicesWindow>(*session_);
            devices_->show();
            devices_->raise();
        }
        update_menus();
        return;
    }
    if (id.startsWith(QStringLiteral("view.scale."))) {
        settings_.scale = id.mid(11).toDouble() / 100.0;
        apply_scale();
        if (persist_)
            settings_.save(Settings::default_path());
        update_menus();
        return;
    }
    if (id.startsWith(QStringLiteral("view.theme."))) {
        settings_.theme = id.mid(11).toStdString();
        apply_theme();
        if (persist_)
            settings_.save(Settings::default_path());
        update_menus();
        return;
    }
    if (id == QStringLiteral("view.lock_key")) {
        LockKeyDialog d(lock_key(), [this](const QKeySequence &k) { return key_owner(k); }, this);
        if (d.exec() == QDialog::Accepted)
            set_lock_key(d.key());
        return;
    }
    if (id == QStringLiteral("help.guide")) {
        QDesktopServices::openUrl(QUrl(QStringLiteral(
            "https://github.com/decaprox/hydridae-neo/blob/main/docs/guide/README.md")));
        return;
    }
    if (id == QStringLiteral("help.shortcuts")) {
        QString text;
        for (const auto &[keys, what] : shortcut_list(settings_.lock_key))
            text += QString::fromStdString(keys) + QStringLiteral("\t") +
                    QString::fromStdString(what) + QLatin1Char('\n');
        QMessageBox::information(this, QStringLiteral("Keyboard shortcuts"), text);
        return;
    }
    if (id == QStringLiteral("help.about")) {
        QMessageBox::about(this, QStringLiteral("Hydridae"),
                           QStringLiteral("Hydridae editor\nEngine: %1")
                               .arg(session_ ? QString::fromStdString(session_->engine_version)
                                             : QStringLiteral("not connected")));
        return;
    }
    if (!editor_)
        return;
    Editor &e = *editor_;
    if (id == QStringLiteral("help.node")) {
        open_node_help();
        return;
    }
    if (id == QStringLiteral("file.open_reference")) {
        if (!session_->supports_panel_batch()) {
            session_->note("open for reference: this engine cannot send patch files", true);
            return;
        }
        const QString path = ask_path(false);
        if (!path.isEmpty())
            open_reference_file(path);
        return;
    }
    if (id == QStringLiteral("file.new")) {
        if (session_->can_edit()) // in run mode too, as Open
            session_->req(protocol::req::New{});
    } else if (id == QStringLiteral("file.open") || id == QStringLiteral("file.save_as")) {
        const bool saving = id == QStringLiteral("file.save_as");
        const QString path = ask_path(saving); // the engine's files, with previews (X-31)
        if (!path.isEmpty()) {
            if (saving)
                session_->req(protocol::req::Save{path.toStdString()});
            else
                session_->req(protocol::req::Open{path.toStdString()});
        }
    } else if (id == QStringLiteral("file.save")) {
        if (session_->snapshot.doc.path)
            e.save();
        else
            trigger(QStringLiteral("file.save_as"));
    } else if (id == QStringLiteral("edit.undo")) {
        e.undo();
    } else if (id == QStringLiteral("edit.redo")) {
        e.redo();
    } else if (id == QStringLiteral("edit.cut")) {
        e.cut();
    } else if (id == QStringLiteral("edit.copy")) {
        e.copy();
    } else if (id == QStringLiteral("edit.paste")) {
        e.paste();
    } else if (id == QStringLiteral("edit.duplicate")) {
        e.duplicate();
    } else if (id == QStringLiteral("edit.delete")) {
        e.delete_selection();
    } else if (id == QStringLiteral("edit.select_all")) {
        if (mode_ == ModePill::Mode::Panel) { // what is on the panel, not the whole patch
            panel_canvas_->select_all();
            panel_view_->refresh();
        } else {
            e.select_all();
        }
    } else if (id == QStringLiteral("edit.edit_text")) {
        if (view_)
            view_->canvas().key(Key::Enter, {}, {});
    } else if (id == QStringLiteral("edit.encapsulate")) {
        e.encapsulate_selection();
    } else if (id == QStringLiteral("edit.open_sub")) {
        picture_parent();
        e.open_subpatch();
    } else if (id == QStringLiteral("edit.close_sub")) {
        e.close_subpatch();
    } else if (id == QStringLiteral("view.run_mode")) {
        if (mode_ == ModePill::Mode::Panel) // in the panel Ctrl+E arranges and locks the panel
            toggle_panel_arrange();
        else
            e.toggle_run_mode();
        apply_lock(); // at once, not on the next tick
    } else if (id == QStringLiteral("view.reset_zoom")) {
        e.reset_zoom();
    } else if (id == QStringLiteral("view.reset_layout")) {
        shell_->reset_layout(); // every window back to its default place
        settings_.layout.clear();
        if (persist_)
            settings_.save(Settings::default_path());
    }
    if (view_)
        view_->refresh();
    update_menus();
    update_shell(); // the run button follows the mode
}

// ------------------------------------------------------------------ scale, breadcrumbs

void MainWindow::apply_scale()
{
    // one factor for the interface font; the canvas follows through its own zoom
    static const double base =
        QApplication::font().pointSizeF() > 0 ? QApplication::font().pointSizeF() : 9.0;
    QFont f = QApplication::font();
    f.setPointSizeF(base * settings_.scale);
    QApplication::setFont(f);
    shell_->set_scale(settings_.scale);
    apply_theme(); // paddings follow the scale
    update_menus();
}

QStringList MainWindow::crumbs() const
{
    QStringList out;
    if (!session_)
        return out;
    out << QStringLiteral("main");
    for (const auto &s : session_->snapshot.scope)
        out << QString::fromStdString(s.name);
    return out;
}

void MainWindow::update_crumbs()
{
    std::vector<NodeId> scope;
    if (session_)
        for (const auto &s : session_->snapshot.scope)
            scope.push_back(s.node);
    if (scope == shown_scope_)
        return;
    shown_scope_ = scope;
    shell_->set_crumbs(scope.empty() ? QStringList() : crumbs());
}

void MainWindow::update_inset()
{
    // an open subpatch is a frame over its parent (06 §10); the panel and Present are whole
    shell_->set_inset(session_ && view_ && mode_ == ModePill::Mode::Patch && !presenting_ &&
                      !session_->snapshot.scope.empty());
}

// ------------------------------------------------------------------ polling

void MainWindow::start_reconnect(const QString &why)
{
    if (!reconnecting_) {
        session_->note("connection to " + session_->addr + " lost: " + why.toStdString() +
                           "; reconnecting",
                       true);
        last_attempt_reason_ = why;
    } else if (why != last_attempt_reason_) { // the same reason again says nothing new
        session_->note(QStringLiteral("reconnect attempt %1: %2")
                           .arg(reconnect_attempt_)
                           .arg(why)
                           .toStdString(),
                       true);
        last_attempt_reason_ = why;
    }
    if (!reconnecting_) {
        reconnecting_ = true;
        reconnect_attempt_ = 0;
        lost_reason_ = why;
        lost_scope_.clear();
        for (const auto &s : session_->snapshot.scope)
            lost_scope_.push_back(s.node);
        lost_session_ = session_->engine_session;
        session_->lost();
    }
    ++reconnect_attempt_;
    if (!reconnect_timer_) {
        reconnect_timer_ = new QTimer(this);
        reconnect_timer_->setSingleShot(true);
        connect(reconnect_timer_, &QTimer::timeout, this, [this] { reconnect_now(); });
    }
    // 0.5, 1, 2, 4, then every 5 s, as long as it takes
    const int delay = std::min(5000, 250 << std::min(reconnect_attempt_, 5));
    reconnect_timer_->start(delay);
    show_banner(QStringLiteral("Connection lost (%1). Reconnecting… attempt %2")
                    .arg(lost_reason_)
                    .arg(reconnect_attempt_));
    update_menus();
    update_shell();
}

void MainWindow::reconnect_now()
{
    if (!reconnecting_ || !session_ || !make_transport_)
        return;
    auto fresh = make_transport_();
    session_->reattach(*fresh);
    transport_ = std::move(fresh); // the old one goes after the session let go of it
}

void MainWindow::reconnected()
{
    const int attempts = reconnect_attempt_;
    reconnecting_ = false;
    reconnect_attempt_ = 0;
    if (reconnect_timer_)
        reconnect_timer_->stop();
    const bool restarted = session_->engine_session != lost_session_;
    seen_restarts_ = session_->engine_restarts;
    session_->note(QStringLiteral("connected to %1 again after %2 attempt(s)%3")
                       .arg(QString::fromStdString(session_->addr))
                       .arg(attempts)
                       .arg(restarted ? QStringLiteral("; the engine restarted") : QString())
                       .toStdString());
    if (restarted) {
        show_banner(QStringLiteral("Connected again. The engine restarted: what it shows now is "
                                   "its resumed session."),
                    8000);
    } else {
        show_banner(QStringLiteral("Connected again."), 3000);
        // the same engine: the same ids, so the open subpatches open again (an editor's request)
        if (session_->can_edit())
            for (const NodeId n : lost_scope_)
                session_->req(protocol::req::EnterSub{n});
    }
    lost_scope_.clear();
    update_menus();
    update_shell();
}

void MainWindow::show_banner(const QString &text, int hide_after_ms)
{
    if (!banner_) {
        banner_ = new QLabel(shell_);
        banner_->setObjectName(QStringLiteral("connbanner"));
        banner_->setAlignment(Qt::AlignCenter);
        banner_->setWordWrap(true);
        banner_->setAttribute(Qt::WA_TransparentForMouseEvents);
        banner_->setStyleSheet(
            QStringLiteral("#connbanner { background: rgba(40, 40, 40, 220); color: #f0f0f0; "
                           "border-radius: 6px; padding: 6px 12px; }"));
        banner_timer_ = new QTimer(this);
        banner_timer_->setSingleShot(true);
        connect(banner_timer_, &QTimer::timeout, this, [this] { banner_->hide(); });
    }
    banner_->setText(text);
    banner_timer_->stop();
    if (hide_after_ms > 0)
        banner_timer_->start(hide_after_ms);
    place_banner();
    banner_->show();
    banner_->raise();
}

void MainWindow::place_banner()
{
    if (!banner_)
        return;
    const int w = std::min(560, std::max(200, shell_->width() - 32));
    banner_->setFixedWidth(w);
    banner_->adjustSize();
    banner_->move((shell_->width() - w) / 2, 46);
}

void MainWindow::open_reference_file(const QString &path)
{
    if (!session_ || !session_->supports_panel_batch())
        return;
    reference_wanted_ = path.toStdString();
    session_->patch_texts.erase(*reference_wanted_); // a preview's copy may be old
    session_->ask_patch(*reference_wanted_);
    reference_asked_.start();
}

void MainWindow::open_reference(const std::string &path, const std::string &json)
{
    auto patch = Patch::from_json_str(json);
    if (!patch) {
        session_->note("open for reference: " + path + ": " + patch.error().message, true);
        return;
    }
    client::NodeHints hints; // ports and widgets as the engine has them in the patch it runs
    hints.learn(session_->snapshot);
    for (const std::string_view k : widget_order())
        hints.widget_kinds.emplace(k);
    auto *w = new ReferenceWindow(std::move(*patch), QString::fromStdString(path),
                                  session_->node_types, std::move(hints), theme(), this);
    w->show();
    session_->note("open for reference: " + path);
}

void MainWindow::open_node_help()
{
    if (!editor_ || !session_ || editor_->selection.size() != 1)
        return;
    const protocol::NodeView *n = session_->snapshot.node(*editor_->selection.begin());
    if (!n)
        return;
    const NodeDoc *doc = nullptr;
    for (const NodeDoc &d : session_->node_types)
        if (d.name == n->ty || std::ranges::contains(d.aliases, n->ty))
            doc = &d;
    auto patch = doc ? node_help(*doc) : std::nullopt;
    if (!patch) {
        session_->note("no help for `" + n->ty + "`", true);
        return;
    }
    client::NodeHints hints;
    hints.learn(session_->snapshot);
    for (const std::string_view k : widget_order())
        hints.widget_kinds.emplace(k);
    auto *w = new ReferenceWindow(std::move(*patch), QString::fromStdString(doc->name),
                                  session_->node_types, std::move(hints), theme(), this);
    w->setWindowTitle(QStringLiteral("Help: %1 (an example to copy from)")
                          .arg(QString::fromStdString(doc->name)));
    w->show();
}

void MainWindow::poll()
{
    if (!session_)
        return;
    const bool was = session_->welcomed;
    if (const auto reason = session_->poll()) {
        const QString why = QString::fromStdString(*reason);
        // X-46: a working session (or one being made again) waits and tries again; a refusal or
        // a first connection that failed goes back to the connect screen
        if (make_transport_ && !session_->rejected && (was || session_->reconnecting)) {
            start_reconnect(why);
            return;
        }
        const bool refused = session_->rejected;
        disconnect();
        show_connect_page(why, refused);
        return;
    }
    if (reconnecting_ && session_->welcomed && !session_->reconnecting)
        reconnected();
    put_on_system_clipboard(*session_, seen_clipboard_);
    if (reference_wanted_) { // File → Open for reference: the text has come, or never will
        const auto it = session_->patch_texts.find(*reference_wanted_);
        if (it != session_->patch_texts.end()) {
            const std::string path = *std::exchange(reference_wanted_, std::nullopt);
            const std::string json = it->second;
            session_->patch_texts.erase(path); // the next open reads the file again
            open_reference(path, json);
        } else if (reference_asked_.elapsed() > 10000) {
            session_->note(
                "open for reference: no answer from the engine for " + *reference_wanted_, true);
            reference_wanted_.reset();
        }
    }
    update_presets();
    if (!was && session_->welcomed) {
        settings_.remember(session_->addr);
        if (persist_)
            settings_.save(Settings::default_path());
    }
    // Repaint only what changed: the timer fires 60 times a second, and the canvas draws every
    // widget. Mouse and key events refresh the view themselves.
    if (lsp_)
        lsp_->poll(); // what the engine's language server said
    const bool changed = session_->revision() != seen_revision_ || session_->echo_pending();
    seen_revision_ = session_->revision();
    // only widget states (a scope at 30 frames a second): repaint those widgets, not the canvas
    const bool structure =
        session_->structure_revision() != seen_structure_ || session_->echo_pending();
    seen_structure_ = session_->structure_revision();
    const std::set<NodeId> widgets = session_->take_changed_widgets();
    if (changed) {
        if (view_) {
            if (structure)
                view_->refresh();
            else
                view_->refresh_widgets(widgets);
        }
        if (devices_ && devices_->isVisible())
            devices_->refresh();
        if (panel_view_ && (mode_ == ModePill::Mode::Panel || panel_))
            panel_view_->refresh();
    }
    if (widgets_ && panel_canvas_ && mode_ == ModePill::Mode::Panel) {
        widgets_->set_rows(panel_canvas_->widget_rows());
        widgets_->set_selected(panel_canvas_->selected);
        widgets_->set_editable(session_->can_edit());
        widgets_->set_note_enabled(session_->can_edit());
    }
    if (inspector_) { // it follows the local selection too
        inspector_->refresh();
        session_->want_values(inspector_->watched());
        // the window says what it shows, and folds itself while nothing is selected
        inspector_window_->set_caption(inspector_->caption());
        if (inspector_->has_target() != had_target_) {
            had_target_ = inspector_->has_target();
            inspector_window_->set_auto_folded(!had_target_);
        }
    }
    if (session_ && session_->node_types.size() != types_seen_) {
        types_seen_ = session_->node_types.size();
        update_palette();
    }
    update_console();
    update_crumbs();
    update_inset();
    update_status();
    update_menus();
}

void MainWindow::update_status()
{
    // what the status line showed: the role is the LED and the header of the menu, the document is
    // the title of the window, the open subpatches are the crumbs; the node count is gone
    if (session_ && session_->welcomed) {
        const auto &doc = session_->snapshot.doc;
        setWindowTitle(
            QStringLiteral("Hydridae — %1%2")
                .arg(doc.path ? QString::fromStdString(*doc.path) : QStringLiteral("untitled"),
                     doc.dirty ? QStringLiteral(" *") : QString()));
    }
    update_shell();
}

void MainWindow::update_shell()
{
    Link link = Link::Lost;
    QString address, role, action, tip;
    if (session_ && reconnecting_) { // X-46: the window waits for the engine
        address = QString::fromStdString(session_->addr);
        role = QStringLiteral("reconnecting… (%1)").arg(reconnect_attempt_);
        action = QStringLiteral("Disconnect");
        tip = lost_reason_;
    } else if (session_ && session_->welcomed) {
        link = session_->can_edit() ? Link::Editor : Link::ReadOnly;
        address = QString::fromStdString(session_->addr);
        role = session_->can_edit() ? QStringLiteral("editor") : QStringLiteral("read-only");
        if (session_->editor && !session_->can_edit())
            role += QStringLiteral(" (editing: %1)").arg(QString::fromStdString(*session_->editor));
        if (!session_->can_edit())
            action = QStringLiteral("Take lock");
    } else if (session_) { // the transport is up, the engine has not said hello yet
        address = QString::fromStdString(session_->addr);
        role = QStringLiteral("connecting…");
        action = QStringLiteral("Cancel");
    } else {
        address = QString::fromStdString(settings_.addr);
        tip = connect_error();
        role = tip.isEmpty() ? QStringLiteral("not connected") : QStringLiteral("connection lost");
        if (!tip.isEmpty())
            action = QStringLiteral("Retry");
    }
    shell_->menu_button()->set_link(link);
    header_->set_state(link, address, role, action);
    header_->setToolTip(tip);
    shell_->set_host(address);
    // the run button is the edit lock's: Ctrl+E locks the canvas for running
    shell_->mode_pill()->set_mode(mode_);
    shell_->mode_pill()->set_run(locked());
    apply_lock();
    shell_->mode_pill()->set_run_enabled(session_ && session_->welcomed && session_->can_edit());
    shell_->set_patch_chrome(view_ != nullptr);
    place_banner();
}

void MainWindow::header_action()
{
    const QString what = header_->action_text();
    if (what == QStringLiteral("Take lock")) {
        if (session_)
            session_->req(protocol::req::TakeLock{});
    } else if (what == QStringLiteral("Cancel") || what == QStringLiteral("Disconnect")) {
        disconnect();
        show_connect_page({});
    } else if (what == QStringLiteral("Retry")) {
        connect_to(QString::fromStdString(settings_.addr), token_edit_->text());
    }
}

} // namespace hy::editor_widgets

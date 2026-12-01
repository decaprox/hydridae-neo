#include "hy/editor_widgets/main_window.hpp"

#include <cmath>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDockWidget>
#include <QFormLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QToolTip>
#include <QToolBar>
#include <QVBoxLayout>

#include "hy/client_qt/websocket_transport.hpp"
#include "hy/editor_core/palette.hpp"
#include "hy/editor_widgets/palette_view.hpp"
#include "hy/editor_widgets/style.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;

MainWindow::MainWindow(Settings settings, bool persist, QWidget *parent)
    : QMainWindow(parent)
    , settings_(std::move(settings))
    , persist_(persist)
    , stack_(new QStackedWidget(this))
{
    setWindowTitle(QStringLiteral("Hydridae"));
    resize(1100, 700);
    setCentralWidget(stack_);
    build_connect_page();
    build_docks();
    build_menus();
    crumb_bar_ = addToolBar(QStringLiteral("Subpatches"));
    crumb_bar_->setObjectName(QStringLiteral("crumbs"));
    crumb_bar_->setMovable(false);
    crumb_bar_->hide();
    status_ = new QLabel(this);
    statusBar()->addPermanentWidget(status_);
    show_connect_page({});
    default_layout_ = saveState();
    apply_scale();
    apply_theme();
    // no tooltip stays on the screen once the application loses the focus
    connect(qApp, &QGuiApplication::applicationStateChanged, this,
            [](Qt::ApplicationState st) {
                if (st != Qt::ApplicationActive)
                    QToolTip::hideText();
            });
    connect(qApp, &QApplication::focusChanged, this, [](QWidget *, QWidget *) { QToolTip::hideText(); });
    timer_.setInterval(16);
    connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
    timer_.start();
}

MainWindow::~MainWindow()
{
    timer_.stop();
    // the views refer to the editor and the session: they go first
    if (inspector_) {
        inspector_dock_->setWidget(nullptr);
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
    auto *form_box = new QWidget(connect_page_);
    auto *form = new QFormLayout(form_box);
    error_label_ = new QLabel(form_box);
    error_label_->setObjectName(QStringLiteral("error"));
    form->addRow(error_label_);
    addr_edit_ = new QLineEdit(QString::fromStdString(settings_.addr), form_box);
    name_edit_ = new QLineEdit(QString::fromStdString(settings_.client_name()), form_box);
    token_edit_ = new QLineEdit(form_box);
    token_edit_->setEchoMode(QLineEdit::Password);
    want_edit_ = new QCheckBox(QStringLiteral("want edit"), form_box);
    want_edit_->setChecked(settings_.want_edit);
    form->addRow(QStringLiteral("Address"), addr_edit_);
    form->addRow(QStringLiteral("Name"), name_edit_);
    form->addRow(QStringLiteral("Token"), token_edit_);
    form->addRow(want_edit_);
    auto *go = new QPushButton(QStringLiteral("Connect"), form_box);
    form->addRow(go);
    form_box->setMaximumWidth(420);
    outer->addWidget(form_box, 0, Qt::AlignHCenter);
    outer->addStretch();
    auto start = [this] {
        settings_.name = name_edit_->text().toStdString();
        settings_.want_edit = want_edit_->isChecked();
        connect_to(addr_edit_->text(), token_edit_->text());
    };
    connect(go, &QPushButton::clicked, this, start);
    connect(addr_edit_, &QLineEdit::returnPressed, this, start);
    stack_->addWidget(connect_page_);
}

void MainWindow::show_connect_page(const QString &error)
{
    error_label_->setText(error);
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
    attach(std::make_unique<client_qt::WebSocketTransport>(addr, hello), addr.toStdString());
}

void MainWindow::attach(std::unique_ptr<client::Transport> transport, const std::string &addr)
{
    disconnect();
    transport_ = std::move(transport);
    session_ = std::make_unique<client::Session>(*transport_, addr);
    editor_ = std::make_unique<Editor>(*session_);
    view_ = new PatchView(*editor_, stack_);
    apply_theme();
    stack_->addWidget(view_);
    stack_->setCurrentWidget(view_);
    logged_ = 0;
    types_seen_ = 0;
    console_->clear();
    inspector_ = new InspectorView(*editor_, inspector_dock_);
    inspector_dock_->setWidget(inspector_);
    inspector_->show(); // created after the dock was shown
    view_->setFocus();
    update_menus();
}

void MainWindow::open_panel(bool present)
{
    if (!editor_)
        return;
    if (!panel_) {
        panel_ = std::make_unique<PanelWindow>(*editor_);
        panel_->set_look(view_ ? view_->look() : Look::graphite());
    }
    panel_->show();
    panel_->raise();
    if (present)
        panel_->set_present(true);
}

QString MainWindow::ask_path(bool saving)
{
    if (!session_)
        return {};
    FileDialog dlg(*session_, saving, this);
    // the listing comes from the engine: poll until it has arrived
    QTimer pump;
    connect(&pump, &QTimer::timeout, &dlg, [this, &dlg] {
        session_->poll();
        dlg.refresh();
    });
    pump.start(10);
    return dlg.exec() == QDialog::Accepted ? dlg.accepted_path() : QString();
}

void MainWindow::disconnect()
{
    panel_.reset();
    devices_.reset();
    if (inspector_) {
        inspector_dock_->setWidget(nullptr);
        delete inspector_;
        inspector_ = nullptr;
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

void MainWindow::apply_theme()
{
    const Theme t = settings_.theme == "Light" ? Theme::Paper : Theme::Graphite;
    const Look look = Look::of(t);
    qApp->setStyleSheet(app_stylesheet(look, settings_.scale));
    if (palette_)
        palette_->set_look(look);
    if (view_)
        view_->set_theme(t);
    if (panel_)
        panel_->set_look(look);
}

// ------------------------------------------------------------------ docks

void MainWindow::build_docks()
{
    auto *pal = new QDockWidget(QStringLiteral("Palette"), this);
    pal->setObjectName(QStringLiteral("palette"));
    palette_ = new PaletteView(pal);
    pal->setWidget(palette_);
    addDockWidget(Qt::LeftDockWidgetArea, pal);
    connect(palette_, &PaletteView::chosen, this, [this](const QString &t) { add_from_palette(t); });

    inspector_dock_ = new QDockWidget(QStringLiteral("Inspector"), this);
    inspector_dock_->setObjectName(QStringLiteral("inspector"));
    addDockWidget(Qt::RightDockWidgetArea, inspector_dock_);

    auto *con = new QDockWidget(QStringLiteral("Console"), this);
    con->setObjectName(QStringLiteral("console"));
    auto *cbox = new QWidget(con);
    auto *clay = new QVBoxLayout(cbox);
    clay->setContentsMargins(4, 4, 4, 4);
    console_ = new QPlainTextEdit(cbox);
    console_->setReadOnly(true);
    console_->setMaximumBlockCount(1000);
    auto *clear = new QPushButton(QStringLiteral("clear"), cbox);
    clay->addWidget(console_);
    clay->addWidget(clear, 0, Qt::AlignRight);
    connect(clear, &QPushButton::clicked, console_, &QPlainTextEdit::clear);
    con->setWidget(cbox);
    addDockWidget(Qt::BottomDockWidgetArea, con);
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
    editor_->add_from_palette(type.toStdString(),
                              {static_cast<float>(view_->width()), static_cast<float>(view_->height())},
                              view_->mouse_over());
}

void MainWindow::update_console()
{
    if (!session_)
        return;
    // the session keeps at most 1000 lines; print what is new
    const auto &logs = session_->logs;
    if (logged_ > logs.size())
        logged_ = 0;
    for (std::size_t i = logged_; i < logs.size(); ++i) {
        QString line = QString::fromStdString(logs[i].text);
        if (logs[i].node)
            line = QStringLiteral("#%1  ").arg(logs[i].node->v) + line;
        console_->appendHtml(logs[i].error
                                 ? QStringLiteral("<span style=\"color:#dc3c3c\">%1</span>")
                                       .arg(line.toHtmlEscaped())
                                 : line.toHtmlEscaped());
    }
    logged_ = logs.size();
}

// ------------------------------------------------------------------ menus

void MainWindow::build_menus()
{
    struct Def
    {
        Menu menu;
        const char *title;
    };
    const MenuState none;
    for (const Def &d : {Def{Menu::File, "&File"}, Def{Menu::Edit, "&Edit"},
                         Def{Menu::View, "&View"}, Def{Menu::Help, "&Help"}}) {
        QMenu *m = menuBar()->addMenu(QString::fromLatin1(d.title));
        menus_[d.menu] = m;
        for (const MenuItem &it : menu_items(d.menu, none)) {
            if (it.separator) {
                m->addSeparator();
                continue;
            }
            auto *a = m->addAction(QString::fromStdString(it.label));
            a->setData(QString::fromStdString(it.id));
            if (!it.shortcut.empty())
                a->setShortcut(QKeySequence(QString::fromStdString(it.shortcut)));
            a->setShortcutContext(Qt::WindowShortcut);
            a->setCheckable(it.checkable);
            const QString id = QString::fromStdString(it.id);
            actions_[id] = a;
            connect(a, &QAction::triggered, this, [this, id] { trigger(id); });
        }
        connect(m, &QMenu::aboutToShow, this, [this] { update_menus(); });
    }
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

void MainWindow::update_menus()
{
    MenuState st;
    if (editor_)
        st = editor_->menu_state();
    st.devices_open = devices_ && devices_->isVisible();
    for (const auto &[menu, qm] : menus_) {
        for (const MenuItem &it : menu_items(menu, st)) {
            if (it.separator)
                continue;
            if (QAction *a = action(QString::fromStdString(it.id))) {
                a->setEnabled(it.enabled && (editor_ != nullptr || it.id.starts_with("file.quit") ||
                                             it.id.starts_with("help.")));
                if (it.checkable)
                    a->setChecked(it.checked);
            }
        }
    }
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
    if (id == QStringLiteral("file.disconnect")) {
        disconnect();
        show_connect_page({});
        return;
    }
    if (id == QStringLiteral("view.panel")) {
        if (panel_ && panel_->isVisible())
            panel_->hide();
        else
            open_panel();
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
    if (id == QStringLiteral("help.shortcuts")) {
        QString text;
        for (const auto &[keys, what] : shortcut_list())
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
    if (id == QStringLiteral("file.new")) {
        if (e.free())
            session_->req(protocol::req::New{});
    } else if (id == QStringLiteral("file.open") || id == QStringLiteral("file.save_as")) {
        bool ok = false;
        const QString path =
            QInputDialog::getText(this, QStringLiteral("Path on the engine"),
                                  QStringLiteral("Patch file:"), QLineEdit::Normal, {}, &ok);
        if (ok && !path.isEmpty()) {
            if (id == QStringLiteral("file.open"))
                session_->req(protocol::req::Open{path.toStdString()});
            else
                session_->req(protocol::req::Save{path.toStdString()});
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
        e.select_all();
    } else if (id == QStringLiteral("edit.new_object")) {
        if (view_)
            view_->canvas().key(Key::N, {},
                                view_->mouse_over().value_or(
                                    Vec2{static_cast<float>(view_->width()) / 2,
                                         static_cast<float>(view_->height()) / 2})); // under the mouse
    } else if (id.startsWith(QStringLiteral("edit.new_")) && id != QStringLiteral("edit.new_object")) {
        static const std::map<QString, Key> keys = {
            {QStringLiteral("edit.new_message"), Key::M}, {QStringLiteral("edit.new_button"), Key::B},
            {QStringLiteral("edit.new_toggle"), Key::T},  {QStringLiteral("edit.new_note"), Key::C},
            {QStringLiteral("edit.new_int"), Key::I},     {QStringLiteral("edit.new_float"), Key::F},
            {QStringLiteral("edit.new_slider"), Key::S},  {QStringLiteral("edit.new_dial"), Key::D},
            {QStringLiteral("edit.new_led"), Key::L}};
        if (view_ && keys.contains(id))
            view_->canvas().key(keys.at(id), {},
                                view_->mouse_over().value_or(
                                    Vec2{static_cast<float>(view_->width()) / 2,
                                         static_cast<float>(view_->height()) / 2}));
    } else if (id == QStringLiteral("edit.edit_text")) {
        if (view_)
            view_->canvas().key(Key::Enter, {}, {});
    } else if (id == QStringLiteral("edit.encapsulate")) {
        e.encapsulate_selection();
    } else if (id == QStringLiteral("edit.open_sub")) {
        e.open_subpatch();
    } else if (id == QStringLiteral("edit.close_sub")) {
        e.close_subpatch();
    } else if (id == QStringLiteral("view.run_mode")) {
        e.toggle_run_mode();
    } else if (id == QStringLiteral("view.reset_zoom")) {
        e.reset_zoom();
    } else if (id == QStringLiteral("view.reset_layout")) {
        restoreState(default_layout_);
    }
    if (view_)
        view_->refresh();
    update_menus();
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
    if (scope == shown_scope_ && crumb_bar_->isVisible() == !scope.empty())
        return;
    shown_scope_ = scope;
    crumb_bar_->clear();
    crumb_bar_->setVisible(!scope.empty());
    const QStringList names = crumbs();
    for (int i = 0; i < names.size(); ++i) {
        // a click on level i leaves the subpatches below it
        auto *a = crumb_bar_->addAction(names[i]);
        const int up = static_cast<int>(names.size()) - 1 - i;
        connect(a, &QAction::triggered, this, [this, up] {
            for (int k = 0; k < up && editor_; ++k)
                editor_->close_subpatch();
        });
        if (i + 1 < names.size())
            crumb_bar_->addAction(QStringLiteral("\u203a"))->setEnabled(false);
    }
}

// ------------------------------------------------------------------ polling

void MainWindow::poll()
{
    if (!session_)
        return;
    const bool was = session_->welcomed;
    if (const auto reason = session_->poll()) {
        const QString why = QString::fromStdString(*reason);
        disconnect();
        show_connect_page(why);
        return;
    }
    if (!was && session_->welcomed) {
        settings_.remember(session_->addr);
        if (persist_)
            settings_.save(Settings::default_path());
    }
    // Repaint only what changed: the timer fires 60 times a second, and the canvas draws every
    // widget. Mouse and key events refresh the view themselves.
    const bool changed = session_->revision() != seen_revision_ || session_->echo_pending();
    seen_revision_ = session_->revision();
    if (changed) {
        if (view_)
            view_->refresh();
        if (devices_ && devices_->isVisible())
            devices_->refresh();
        if (panel_ && panel_->isVisible())
            panel_->refresh();
    }
    if (inspector_) { // it follows the local selection too
        inspector_->refresh();
        session_->want_values(inspector_->watched());
    }
    if (session_ && session_->node_types.size() != types_seen_) {
        types_seen_ = session_->node_types.size();
        update_palette();
    }
    update_console();
    update_crumbs();
    update_status();
    update_menus();
}

void MainWindow::update_status()
{
    if (!session_ || !session_->welcomed) {
        status_->setText(session_ ? QStringLiteral("connecting…")
                                  : QStringLiteral("not connected"));
        return;
    }
    QString text = session_->can_edit() ? QStringLiteral("editor") : QStringLiteral("viewer");
    if (session_->editor && !session_->can_edit())
        text += QStringLiteral(" (editing: %1)").arg(QString::fromStdString(*session_->editor));
    const auto &doc = session_->snapshot.doc;
    text += QStringLiteral("  ·  %1%2  ·  %3 nodes")
                .arg(doc.path ? QString::fromStdString(*doc.path) : QStringLiteral("untitled"),
                     doc.dirty ? QStringLiteral(" *") : QString())
                .arg(session_->snapshot.nodes.size());
    if (!session_->snapshot.scope.empty()) {
        QString crumbs;
        for (const auto &s : session_->snapshot.scope)
            crumbs += QStringLiteral(" › ") + QString::fromStdString(s.name);
        text += QStringLiteral("  ·  main") + crumbs;
    }
    status_->setText(text);
    setWindowTitle(
        QStringLiteral("Hydridae — %1%2")
            .arg(doc.path ? QString::fromStdString(*doc.path) : QStringLiteral("untitled"),
                 doc.dirty ? QStringLiteral(" *") : QString()));
}

} // namespace hy::editor_widgets

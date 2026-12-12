#include "hy/editor_widgets/file_tools.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "hy/core/text.hpp"
#include "hy/editor_core/devices.hpp"
#include "hy/editor_widgets/dialogs.hpp"

namespace hy::editor_widgets {

namespace {

QString q(const std::string &s)
{
    return QString::fromStdString(s);
}

/// Lets the window go on until `done` or the time is up; whether it is done.
template <class Done>
bool wait_for(client::Session &s, Done done, int ms = 120000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 20);
        s.poll();
        if (!done())
            QThread::msleep(5);
    }
    return done();
}

QString name_of(const QString &path)
{
    return path.section(QLatin1Char('/'), -1);
}

QString join(const QString &dir, const QString &name)
{
    return q(editor::join_path(dir.toStdString(), name.toStdString()));
}

QString size_text(std::uint64_t n)
{
    if (n < 1024)
        return QStringLiteral("%1 B").arg(n);
    if (n < 1024 * 1024)
        return QStringLiteral("%1 KiB").arg(static_cast<double>(n) / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MiB").arg(static_cast<double>(n) / (1024.0 * 1024.0), 0, 'f', 1);
}

/// Folders first, then by the column's text (the size and the time by their values).
class Row : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool folder = false;
    std::uint64_t size = 0;
    std::int64_t modified = 0;
    bool operator<(const QTreeWidgetItem &o) const override
    {
        const auto &r = static_cast<const Row &>(o);
        if (folder != r.folder)
            return folder;
        const int c = treeWidget() ? treeWidget()->sortColumn() : 0;
        if (c == 1)
            return modified < r.modified;
        if (c == 2)
            return size < r.size;
        return text(0).toLower() < r.text(0).toLower();
    }
};

std::vector<protocol::res::DirEntry> list_here(const QString &dir)
{
    std::vector<protocol::res::DirEntry> out;
    const QFileInfoList infos = QDir(dir).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot,
                                                        QDir::DirsFirst | QDir::Name);
    for (const QFileInfo &i : infos) {
        protocol::res::DirEntry e;
        e.name = i.fileName().toStdString();
        e.is_dir = i.isDir();
        e.size = e.is_dir ? 0 : static_cast<std::uint64_t>(i.size());
        e.modified = i.lastModified().toSecsSinceEpoch();
        out.push_back(std::move(e));
    }
    return out;
}

} // namespace

namespace {
const FileHistory *history_ = nullptr;
} // namespace

void set_file_history(const FileHistory *h)
{
    history_ = h;
}

const FileHistory *file_history()
{
    return history_;
}

void prepare_dialog(FileDialog &dlg)
{
    if (!history_)
        return;
    if (history_->bookmarks)
        dlg.set_bookmarks(*history_->bookmarks);
    dlg.set_recent(history_->recent ? *history_->recent : std::vector<std::string>{},
                   history_->recent_local ? *history_->recent_local : std::vector<std::string>{});
    dlg.start_at_last();
}

void remember_dialog(const FileDialog &dlg, bool accepted)
{
    if (!history_)
        return;
    bool changed = false;
    if (history_->bookmarks && dlg.bookmarks() != *history_->bookmarks) {
        *history_->bookmarks = dlg.bookmarks();
        changed = true;
    }
    auto *list = dlg.accepted_local() ? history_->recent_local : history_->recent;
    const std::string d = dlg.accepted_folder().toStdString();
    if (accepted && list && d.starts_with('/')) {
        std::erase(*list, d);
        list->insert(list->begin(), d);
        if (list->size() > 8)
            list->resize(8);
        changed = true;
    }
    if (changed && history_->changed)
        history_->changed();
}

std::optional<FilePlace> choose_file(QWidget *parent, client::Session &s, const editor::Look &look,
                                     const FileQuestion &question)
{
    FileDialog dlg(s, question.saving, parent);
    dlg.set_look(look);
    dlg.set_kind(question.kind, question.ext);
    if (!question.title.isEmpty())
        dlg.set_title(question.title);
    if (!question.engine_only)
        dlg.allow_local(question.start_local);
    prepare_dialog(dlg); // the last folder of the side it starts on, the recent ones
    if (question.saving && !question.name.isEmpty())
        dlg.name_edit()->setText(question.name);
    QTimer pump; // the engine's listings come through the session
    QObject::connect(&pump, &QTimer::timeout, &dlg, [&s, &dlg] {
        s.poll();
        dlg.refresh();
    });
    pump.start(10);
    const bool ok = dlg.exec() == QDialog::Accepted && !dlg.accepted_path().isEmpty();
    remember_dialog(dlg, ok);
    if (!ok)
        return std::nullopt;
    return FilePlace{dlg.accepted_local(), dlg.accepted_path()};
}

std::expected<std::vector<std::uint8_t>, QString> read_engine_file(client::Session &s,
                                                                   const QString &path)
{
    const std::string key = path.toStdString();
    if (!s.read_file(key))
        return std::unexpected(QStringLiteral("this engine does not give its files"));
    if (!wait_for(s, [&] { return s.file_reads.contains(key); }))
        return std::unexpected(QStringLiteral("%1: the engine did not answer").arg(path));
    auto got = std::move(s.file_reads.at(key));
    s.file_reads.erase(key);
    if (auto *e = std::get_if<std::string>(&got))
        return std::unexpected(q(*e));
    return std::move(std::get<std::vector<std::uint8_t>>(got));
}

std::expected<void, QString> write_engine_file(client::Session &s, const QString &path,
                                               std::vector<std::uint8_t> data, bool overwrite)
{
    const std::string key = path.toStdString();
    if (!s.write_file(key, std::move(data), overwrite))
        return std::unexpected(QStringLiteral("this engine does not take files"));
    if (!wait_for(s, [&] { return s.file_writes.contains(key); }))
        return std::unexpected(QStringLiteral("%1: the engine did not answer").arg(path));
    const std::string err = s.file_writes.at(key);
    s.file_writes.erase(key);
    if (!err.empty())
        return std::unexpected(q(err));
    return {};
}

bool write_engine_file_asking(QWidget *parent, client::Session &s, const QString &path,
                              std::vector<std::uint8_t> data)
{
    auto r = write_engine_file(s, path, data, false);
    if (!r && r.error().startsWith(QStringLiteral("exists:"))) {
        if (QMessageBox::question(
                parent, QStringLiteral("Replace file"),
                QStringLiteral("%1 is there on the engine's machine. Replace it?").arg(path)) !=
            QMessageBox::Yes)
            return false;
        r = write_engine_file(s, path, std::move(data), true);
    }
    if (!r) {
        QMessageBox::warning(parent, QStringLiteral("Write file"), r.error());
        return false;
    }
    return true;
}

std::expected<std::vector<std::uint8_t>, QString> read_local_file(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return std::unexpected(QStringLiteral("%1: %2").arg(path, f.errorString()));
    if (static_cast<std::size_t>(f.size()) > protocol::req::max_file_bytes)
        return std::unexpected(QStringLiteral("%1: larger than %2 MB")
                                   .arg(path)
                                   .arg(protocol::req::max_file_bytes >> 20));
    const QByteArray b = f.readAll();
    return std::vector<std::uint8_t>(b.begin(), b.end());
}

std::expected<void, QString> write_local_file(const QString &path,
                                              const std::vector<std::uint8_t> &data)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        f.write(reinterpret_cast<const char *>(data.data()), static_cast<qint64>(data.size())) !=
            static_cast<qint64>(data.size()))
        return std::unexpected(QStringLiteral("%1: %2").arg(path, f.errorString()));
    return {};
}

QString engine_upload_dir(const client::Session &s)
{
    const auto &doc = s.snapshot.doc.path;
    if (doc && doc->starts_with('/'))
        return q(editor::parent_dir(*doc));
    if (s.places && !s.places->root.empty())
        return q(s.places->root);
    return QStringLiteral(".");
}

void set_csv_file(client::Session &s, const protocol::NodeView &n, const QString &path)
{
    auto box = parse_box(n.text);
    if (!box)
        return;
    if (box->args.empty())
        box->args.push_back(Value::string(path.toStdString()));
    else
        box->args[0] = Value::string(path.toStdString());
    // the node reads it now, and its box keeps the path (it is not made again)
    s.send_and_set(PortRef{n.id, 0},
                   Value::list({Value::symbol("open"), Value::string(path.toStdString())}),
                   format_box(box->ty, box->args, box->attrs));
}

void choose_csv_file(QWidget *parent, client::Session &s, const editor::Look &look,
                     const protocol::NodeView &n)
{
    FileQuestion question;
    question.title = QStringLiteral("CSV file for %1").arg(q(n.text));
    const auto chosen = choose_file(parent, s, look, question);
    if (!chosen)
        return;
    QString path = chosen->path;
    if (chosen->local) { // the engine reads it on its machine: a copy goes there first
        auto data = read_local_file(path);
        if (!data) {
            QMessageBox::warning(parent, QStringLiteral("CSV file"), data.error());
            return;
        }
        const QString dest = join(engine_upload_dir(s), name_of(path));
        if (!write_engine_file_asking(parent, s, dest, std::move(*data)))
            return;
        path = dest;
    }
    set_csv_file(s, n, path);
}

void choose_csv_write_file(QWidget *parent, client::Session &s, const editor::Look &look,
                           const protocol::NodeView &n)
{
    FileQuestion question;
    question.saving = true;
    question.engine_only = true;
    question.title = QStringLiteral("CSV file %1 appends to").arg(q(n.text));
    if (const auto box = parse_box(n.text); box && !box->args.empty())
        question.name = name_of(q(to_string(box->args[0])));
    const auto chosen = choose_file(parent, s, look, question);
    if (chosen)
        set_csv_file(s, n, chosen->path);
}

// ------------------------------------------------------------------------------- copying

FileCopyDialog::FileCopyDialog(client::Session &s, const editor::Look &look, QWidget *parent)
    : QDialog(parent)
    , s_(&s)
    , local_path_(new QLineEdit(this))
    , engine_path_(new QLineEdit(this))
    , local_(new QTreeWidget(this))
    , engine_(new QTreeWidget(this))
    , to_engine_(new QPushButton(QStringLiteral("Copy →"), this))
    , to_local_(new QPushButton(QStringLiteral("← Copy"), this))
    , status_(new QLabel(this))
    , pump_(new QTimer(this))
{
    setObjectName(QStringLiteral("copyfiles"));
    setWindowTitle(QStringLiteral("Copy files"));
    set_look(look);
    resize(1100, 620);
    auto *lay = new QVBoxLayout(this);
    auto *panes = new QHBoxLayout();
    const auto pane = [this](const QString &title, QLineEdit *path, QTreeWidget *list,
                             auto up_clicked) {
        auto *frame = new QFrame(this);
        frame->setObjectName(QStringLiteral("pane"));
        auto *box = new QVBoxLayout(frame);
        box->setContentsMargins(8, 8, 8, 8);
        auto *head = new QLabel(title, this);
        QFont f = head->font();
        f.setBold(true);
        head->setFont(f);
        box->addWidget(head);
        auto *bar = new QHBoxLayout();
        auto *up = new QToolButton(this);
        up->setObjectName(QStringLiteral("nav"));
        up->setFixedSize(26, 26);
        up->setText(QStringLiteral("↑"));
        up->setToolTip(QStringLiteral("Parent folder"));
        connect(up, &QToolButton::clicked, this, up_clicked);
        bar->addWidget(up);
        bar->addWidget(path, 1);
        box->addLayout(bar);
        list->setColumnCount(3);
        list->setHeaderLabels(
            {QStringLiteral("Name"), QStringLiteral("Date Modified"), QStringLiteral("Size")});
        list->setRootIsDecorated(false);
        list->setUniformRowHeights(true);
        list->setSelectionMode(QAbstractItemView::ExtendedSelection);
        list->setSortingEnabled(true);
        list->sortByColumn(0, Qt::AscendingOrder);
        list->header()->setStretchLastSection(false);
        list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        list->setObjectName(QStringLiteral("files"));
        path->setObjectName(QStringLiteral("field"));
        box->addWidget(list, 1);
        return frame;
    };
    panes->addWidget(
        pane(QStringLiteral("This computer"), local_path_, local_,
             [this] { go_local(QDir(local_dir_).absoluteFilePath(QStringLiteral(".."))); }),
        1);
    auto *mid = new QVBoxLayout();
    mid->addStretch(1);
    to_engine_->setToolTip(QStringLiteral("Copy the selected files to the engine's folder"));
    to_local_->setToolTip(QStringLiteral("Copy the selected files to this computer's folder"));
    to_engine_->setObjectName(QStringLiteral("accent"));
    to_local_->setObjectName(QStringLiteral("accent"));
    mid->addWidget(to_engine_);
    mid->addWidget(to_local_);
    mid->addStretch(1);
    panes->addLayout(mid);
    panes->addWidget(pane(QStringLiteral("Engine's machine"), engine_path_, engine_,
                          [this] {
                              const QString up = q(editor::parent_dir(engine_dir_.toStdString()));
                              go_engine(up.isEmpty() ? QStringLiteral(".") : up);
                          }),
                     1);
    lay->addLayout(panes, 1);
    auto *bottom = new QHBoxLayout();
    status_->setWordWrap(true);
    bottom->addWidget(status_, 1);
    auto *close = new QPushButton(QStringLiteral("Close"), this);
    close->setObjectName(QStringLiteral("plain"));
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    bottom->addWidget(close);
    lay->addLayout(bottom);

    connect(local_path_, &QLineEdit::returnPressed, this,
            [this] { go_local(local_path_->text().trimmed()); });
    connect(engine_path_, &QLineEdit::returnPressed, this,
            [this] { go_engine(engine_path_->text().trimmed()); });
    connect(local_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *i, int) {
        if (static_cast<Row *>(i)->folder)
            go_local(QDir(local_dir_).absoluteFilePath(i->text(0)));
    });
    connect(engine_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *i, int) {
        if (static_cast<Row *>(i)->folder)
            go_engine(join(engine_dir_, i->text(0)));
    });
    connect(to_engine_, &QPushButton::clicked, this, [this] { copy_to_engine(); });
    connect(to_local_, &QPushButton::clicked, this, [this] { copy_to_local(); });
    connect(pump_, &QTimer::timeout, this, [this] {
        s_->poll();
        refresh();
    });
    pump_->start(20);
    s_->ask_places();
    go_local(QDir::homePath());
    go_engine(engine_upload_dir(s));
}

void FileCopyDialog::set_look(const editor::Look &look)
{
    // the shades of the file dialog: each side a panel, its fields and list an inset
    const auto col = [](editor::Rgba x) { return QColor(x.r, x.g, x.b); };
    const QColor window = col(look.panel), deep = col(look.bg), ink = col(look.text);
    const bool dark = window.lightness() < 128;
    const QColor panel = dark ? window.lighter(118) : window.darker(104);
    const QColor button = dark ? window.lighter(150) : window.darker(112);
    const QColor field = dark ? deep.lighter(110) : deep;
    const QColor chosen = dark ? window.lighter(190) : window.darker(125);
    const QColor accent(71, 114, 179);
    const auto c = [](const QColor &x) { return x.name(); };
    setStyleSheet(
        QStringLiteral(
            "#copyfiles { background: %1; }"
            "#copyfiles QLabel { background: transparent; color: %6; }"
            "QFrame#pane { background: %2; border: 1px solid %9; border-radius: 5px; }"
            "QToolButton#nav { background: %3; color: %6; border: 1px solid %9; "
            "border-radius: 4px; }"
            "QToolButton#nav:hover { background: %8; }"
            "QLineEdit#field { background: %4; color: %6; border: 1px solid %9; "
            "border-radius: 4px; padding: 3px 6px; }"
            "QLineEdit#field:focus { border: 1px solid %7; }"
            "QTreeWidget#files { background: %4; border: 1px solid %9; border-radius: 4px; "
            "outline: none; color: %6; }"
            "QTreeWidget#files::item { padding: 2px 4px; border: none; }"
            "QTreeWidget#files::item:selected { background: %8; color: %6; }"
            "QHeaderView::section { background: %2; color: %6; border: none; "
            "border-right: 1px solid %9; border-bottom: 1px solid %9; padding: 4px 8px; }"
            "QPushButton#plain { background: %3; color: %6; border: 1px solid %9; "
            "border-radius: 4px; padding: 5px 14px; }"
            "QPushButton#plain:hover { background: %8; }"
            "QPushButton#accent { background: %7; color: white; border: none; "
            "border-radius: 4px; padding: 6px 14px; }"
            "QPushButton#accent:hover { background: %5; }")
            .arg(c(window), c(panel), c(button), c(field), c(accent.lighter(120)), c(ink),
                 c(accent), c(chosen), c(col(look.rule))));
}

void FileCopyDialog::go_local(const QString &dir)
{
    local_dir_ = QDir(dir).absolutePath();
    local_path_->setText(local_dir_);
    fill(local_, list_here(local_dir_));
}

void FileCopyDialog::go_engine(const QString &dir)
{
    engine_dir_ = dir.isEmpty() ? QStringLiteral(".") : dir;
    engine_path_->setText(engine_dir_);
    engine_filled_ = false;
    engine_->clear();
    s_->dirs.erase(engine_dir_.toStdString());
    s_->ask_dir(engine_dir_.toStdString());
}

void FileCopyDialog::refresh()
{
    // the root by its absolute path once the engine has said where it is
    if (engine_dir_ == QStringLiteral(".") && s_->places && !s_->places->root.empty()) {
        go_engine(q(s_->places->root));
        return;
    }
    const auto it = s_->dirs.find(engine_dir_.toStdString());
    if (it == s_->dirs.end() || (engine_filled_ && it->second == engine_shown_))
        return;
    engine_shown_ = it->second;
    engine_filled_ = true;
    fill(engine_, engine_shown_);
}

void FileCopyDialog::fill(QTreeWidget *list, const std::vector<protocol::res::DirEntry> &entries)
{
    list->setSortingEnabled(false);
    list->clear();
    for (const auto &e : entries) {
        auto *r = new Row(list);
        r->folder = e.is_dir;
        r->size = e.size;
        r->modified = e.modified;
        r->setText(0, e.is_dir ? q(e.name) + QLatin1Char('/') : q(e.name));
        r->setData(0, Qt::UserRole, q(e.name));
        r->setText(1, e.modified > 0 ? QDateTime::fromSecsSinceEpoch(e.modified)
                                           .toString(QStringLiteral("dd MMM yyyy HH:mm"))
                                     : QString());
        r->setText(2, e.is_dir ? QString() : size_text(e.size));
        r->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
    }
    list->setSortingEnabled(true);
}

std::vector<QString> FileCopyDialog::selected(QTreeWidget *list) const
{
    std::vector<QString> out;
    for (QTreeWidgetItem *i : list->selectedItems())
        if (!static_cast<Row *>(i)->folder)
            out.push_back(i->data(0, Qt::UserRole).toString());
    return out;
}

int FileCopyDialog::copy_to_engine()
{
    const auto names = selected(local_);
    if (names.empty()) {
        status_->setText(QStringLiteral("Select files on the left (folders are not copied)."));
        return 0;
    }
    int done = 0;
    QStringList problems;
    for (const QString &name : names) {
        auto bytes = read_local_file(QDir(local_dir_).absoluteFilePath(name));
        if (!bytes) {
            problems << bytes.error();
            continue;
        }
        if (write_engine_file_asking(this, *s_, join(engine_dir_, name), std::move(*bytes)))
            ++done;
    }
    status_->setText(QStringLiteral("Copied %1 of %2 to the engine's machine.%3")
                         .arg(done)
                         .arg(names.size())
                         .arg(problems.isEmpty()
                                  ? QString()
                                  : QLatin1Char(' ') + problems.join(QStringLiteral("; "))));
    go_engine(engine_dir_);
    return done;
}

int FileCopyDialog::copy_to_local()
{
    const auto names = selected(engine_);
    if (names.empty()) {
        status_->setText(QStringLiteral("Select files on the right (folders are not copied)."));
        return 0;
    }
    int done = 0;
    QStringList problems;
    for (const QString &name : names) {
        const QString target = QDir(local_dir_).absoluteFilePath(name);
        if (QFileInfo::exists(target) &&
            QMessageBox::question(
                this, QStringLiteral("Replace file"),
                QStringLiteral("%1 is there on this computer. Replace it?").arg(target)) !=
                QMessageBox::Yes)
            continue;
        auto bytes = read_engine_file(*s_, join(engine_dir_, name));
        if (!bytes) {
            problems << bytes.error();
            continue;
        }
        if (auto w = write_local_file(target, *bytes); !w) {
            problems << w.error();
            continue;
        }
        ++done;
    }
    status_->setText(QStringLiteral("Copied %1 of %2 to this computer.%3")
                         .arg(done)
                         .arg(names.size())
                         .arg(problems.isEmpty()
                                  ? QString()
                                  : QLatin1Char(' ') + problems.join(QStringLiteral("; "))));
    go_local(local_dir_);
    return done;
}

} // namespace hy::editor_widgets

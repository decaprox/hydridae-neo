#include "hy/editor_widgets/dialogs.hpp"

#include <QHBoxLayout>

#include "hy/editor_widgets/patch_preview.hpp"

#include <QDateTime>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStyle>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "hy/editor_core/devices.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;

namespace {
QString q(const std::string &s)
{
    return QString::fromStdString(s);
}
} // namespace

DevicesWindow::DevicesWindow(client::Session &session, QWidget *parent)
    : QWidget(parent, Qt::Window)
    , s_(&session)
    , table_(new QTableWidget(this))
    , empty_(new QLabel(QStringLiteral("No device or protocol nodes in this patch."), this))
{
    setWindowTitle(QStringLiteral("Devices"));
    resize(560, 280);
    auto *lay = new QVBoxLayout(this);
    table_->setColumnCount(3);
    table_->setHorizontalHeaderLabels(
        {QStringLiteral("node"), QStringLiteral("status"), QStringLiteral("error")});
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    lay->addWidget(empty_);
    lay->addWidget(table_);
    refresh();
}

QString DevicesWindow::empty_text() const
{
    return empty_->isHidden() ? QString() : empty_->text();
}

void DevicesWindow::refresh()
{
    const auto rows = device_rows(s_->snapshot, s_->node_types);
    empty_->setVisible(rows.empty());
    table_->setVisible(!rows.empty());
    table_->setRowCount(static_cast<int>(rows.size()));
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        const DeviceRow &r = rows[static_cast<std::size_t>(i)];
        table_->setItem(i, 0,
                        new QTableWidgetItem(QStringLiteral("#%1  %2").arg(r.id.v).arg(q(r.text))));
        table_->setItem(i, 1, new QTableWidgetItem(q(r.status)));
        // an error is text in its own column: the interface has no red (M12-01)
        table_->setItem(i, 2, new QTableWidgetItem(q(r.error)));
    }
}

namespace {
QString size_text(std::uint64_t n)
{
    if (n < 1024)
        return QStringLiteral("%1 B").arg(n);
    if (n < 1024 * 1024)
        return QStringLiteral("%1 KiB").arg(static_cast<double>(n) / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MiB").arg(static_cast<double>(n) / (1024.0 * 1024.0), 0, 'f', 1);
}
bool is_patch(const QString &name)
{
    return name.endsWith(QStringLiteral(".hyp"));
}

/// A row of the file list: folders before files whatever the column, then by the column's value.
class FileItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool folder = false;
    std::int64_t modified = 0;
    std::uint64_t size = 0;
    bool operator<(const QTreeWidgetItem &o) const override
    {
        const auto &b = static_cast<const FileItem &>(o);
        const bool up = treeWidget()->header()->sortIndicatorOrder() == Qt::AscendingOrder;
        if (folder != b.folder)
            return up ? folder : !folder; // folders first both ways
        switch (treeWidget()->sortColumn()) {
        case 1:
            return modified < b.modified;
        case 2:
            return size < b.size;
        default:
            return text(0).compare(b.text(0), Qt::CaseInsensitive) < 0;
        }
    }
};
} // namespace

FileDialog::FileDialog(client::Session &session, bool saving, QWidget *parent)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint)
    , s_(&session)
    , saving_(saving)
    , title_(new QLabel(saving ? QStringLiteral("Save as") : QStringLiteral("Open"), this))
    , back_button_(new QToolButton(this))
    , forward_button_(new QToolButton(this))
    , up_button_(new QToolButton(this))
    , reload_button_(new QToolButton(this))
    , path_(new QLineEdit(this))
    , search_(new QLineEdit(this))
    , bookmarks_list_(nullptr)
    , system_(nullptr)
    , volumes_(nullptr)
    , recent_(nullptr)
    , files_(new QTreeWidget(this))
    , name_(new QLineEdit(this))
    , filter_(new QComboBox(this))
    , preview_(new PatchPreview(this))
    , caption_(new QLabel(this))
{
    setObjectName(QStringLiteral("filedialog"));
    setAttribute(Qt::WA_StyledBackground, true);
    setWindowTitle(title_->text());
    resize(1180, 680);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(10, 6, 10, 10);
    lay->setSpacing(6);
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    title_->setCursor(Qt::SizeAllCursor);
    title_->installEventFilter(this); // the window has no frame: it is dragged by its title
    lay->addWidget(title_);

    auto *body = new QHBoxLayout();
    body->setSpacing(10);
    // the sections on the left
    auto *side = new QWidget(this);
    side->setFixedWidth(220);
    auto *sl = new QVBoxLayout(side);
    sl->setContentsMargins(0, 0, 0, 0);
    sl->setSpacing(4);
    auto *add = new QPushButton(QStringLiteral("+  Add Bookmark"), side);
    connect(add, &QPushButton::clicked, this, [this] { add_bookmark(); });
    bookmarks_list_ = section(sl, QStringLiteral("Bookmarks"), add);
    bookmarks_list_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(bookmarks_list_, &QListWidget::customContextMenuRequested, this,
            [this](const QPoint &at) {
                QListWidgetItem *i = bookmarks_list_->itemAt(at);
                if (!i)
                    return;
                QMenu menu(this);
                menu.addAction(QStringLiteral("Remove bookmark"), this, [this, i] {
                    std::erase(bookmarks_, i->data(Qt::UserRole).toString().toStdString());
                    fill_bookmarks();
                });
                menu.exec(bookmarks_list_->viewport()->mapToGlobal(at));
            });
    system_ = section(sl, QStringLiteral("System"));
    volumes_ = section(sl, QStringLiteral("Volumes"));
    recent_ = section(sl, QStringLiteral("Recent"));
    sl->addStretch(1);
    body->addWidget(side);

    // the bar, the list and the picture
    auto *main = new QVBoxLayout();
    auto *bar = new QHBoxLayout();
    bar->setSpacing(4);
    const struct
    {
        QToolButton *b;
        QStyle::StandardPixmap icon;
        const char *tip;
    } buttons[] = {{back_button_, QStyle::SP_ArrowBack, "Back"},
                   {forward_button_, QStyle::SP_ArrowForward, "Forward"},
                   {up_button_, QStyle::SP_ArrowUp, "Parent folder"},
                   {reload_button_, QStyle::SP_BrowserReload, "Reload"}};
    for (const auto &b : buttons) {
        b.b->setIcon(style()->standardIcon(b.icon));
        b.b->setToolTip(QString::fromLatin1(b.tip));
        b.b->setFixedSize(28, 26);
        bar->addWidget(b.b);
    }
    connect(back_button_, &QToolButton::clicked, this, [this] {
        if (back_.empty())
            return;
        forward_.push_back(dir_);
        const QString d = back_.back();
        back_.pop_back();
        visit(d, false);
    });
    connect(forward_button_, &QToolButton::clicked, this, [this] {
        if (forward_.empty())
            return;
        back_.push_back(dir_);
        const QString d = forward_.back();
        forward_.pop_back();
        visit(d, false);
    });
    connect(up_button_, &QToolButton::clicked, this, [this] {
        const QString up = q(parent_dir(dir_.toStdString()));
        if (up != dir_)
            go_to(up.isEmpty() ? QStringLiteral(".") : up);
    });
    connect(reload_button_, &QToolButton::clicked, this, [this] { visit(dir_, false); });
    bar->addSpacing(6);
    bar->addWidget(path_, 3);
    connect(path_, &QLineEdit::returnPressed, this, [this] { type_path(); });
    search_->setPlaceholderText(QStringLiteral("Search"));
    search_->setClearButtonEnabled(true);
    connect(search_, &QLineEdit::textChanged, this, [this] { fill_files(); });
    bar->addWidget(search_, 1);
    filter_->addItems({QStringLiteral("All files"), QStringLiteral("Patches (*.hyp)")});
    connect(filter_, &QComboBox::currentIndexChanged, this, [this](int) { fill_files(); });
    bar->addWidget(filter_);
    main->addLayout(bar);

    auto *split = new QSplitter(Qt::Horizontal, this);
    files_->setColumnCount(3);
    files_->setHeaderLabels(
        {QStringLiteral("Name"), QStringLiteral("Date Modified"), QStringLiteral("Size")});
    files_->setRootIsDecorated(false);
    files_->setUniformRowHeights(true);
    files_->setAllColumnsShowFocus(true);
    files_->setSortingEnabled(true);
    files_->sortByColumn(0, Qt::AscendingOrder);
    files_->header()->setStretchLastSection(false);
    files_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    files_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    files_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    connect(files_, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem *i, int) { activate(i); });
    connect(files_, &QTreeWidget::itemActivated, this,
            [this](QTreeWidgetItem *i, int) { activate(i); });
    connect(files_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *i, QTreeWidgetItem *) { show_preview(i); });
    split->addWidget(files_);
    auto *right = new QWidget(split);
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->addWidget(preview_, 1);
    caption_->setObjectName(QStringLiteral("weak"));
    caption_->setWordWrap(true);
    rl->addWidget(caption_);
    split->addWidget(right);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    main->addWidget(split, 1);

    // the name and the buttons
    auto *bottom = new QHBoxLayout();
    name_->setPlaceholderText(saving ? QStringLiteral("file name (.hyp)") : QString());
    bottom->addWidget(name_, 1);
    auto *cancel = new QPushButton(QStringLiteral("Cancel"), this);
    auto *ok = new QPushButton(saving ? QStringLiteral("Save") : QStringLiteral("Open"), this);
    ok->setObjectName(QStringLiteral("accent"));
    ok->setDefault(true);
    for (QPushButton *b : {cancel, ok})
        b->setMinimumWidth(130);
    bottom->addWidget(cancel);
    bottom->addWidget(ok);
    main->addLayout(bottom);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, [this] { accept_name(); });
    connect(name_, &QLineEdit::returnPressed, this, [this] { accept_name(); });
    body->addLayout(main, 1);
    lay->addLayout(body, 1);

    for (QListWidget *l : {bookmarks_list_, system_, volumes_, recent_})
        connect(l, &QListWidget::itemClicked, this,
                [this](QListWidgetItem *i) { go_to(i->data(Qt::UserRole).toString()); });
    // the engine's working folder: by its absolute path once the engine has said it (X-33)
    go_to(QStringLiteral("."));
    s_->ask_places();
    fill_bookmarks();
    fill_places();
    fill_recent();
}

QListWidget *FileDialog::section(QVBoxLayout *into, const QString &title, QWidget *extra)
{
    // a section: its title (a click folds it), what goes above its list, the list
    auto *head = new QToolButton(this);
    head->setText(title);
    head->setCheckable(true);
    head->setChecked(true);
    head->setArrowType(Qt::DownArrow);
    head->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    head->setObjectName(QStringLiteral("section"));
    QFont f = head->font();
    f.setBold(true);
    head->setFont(f);
    into->addWidget(head);
    if (extra)
        into->addWidget(extra);
    auto *list = new QListWidget(this);
    list->setObjectName(QStringLiteral("places"));
    list->setFrameShape(QFrame::NoFrame);
    list->setIconSize({16, 16});
    list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    into->addWidget(list);
    connect(head, &QToolButton::toggled, this, [head, list, extra](bool open) {
        head->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        list->setVisible(open);
        if (extra)
            extra->setVisible(open);
    });
    return list;
}

namespace {
/// A list of places as tall as its rows (the side scrolls as a whole, not each list).
void fit_rows(QListWidget *l)
{
    l->setFixedHeight(std::max(1, l->count()) * 22 + 4);
}
} // namespace

void FileDialog::set_look(const editor::Look &look)
{
    preview_->set_look(look);
    const auto c = [](editor::Rgba x) { return QColor(x.r, x.g, x.b).name(); };
    dim_ = QColor(look.dim.r, look.dim.g, look.dim.b);
    // a table, like the floating windows: heavy rules above and below, no sides (M13-03); the
    // chosen row in the hover colour with a mark at the left; the default button in that of the
    // selection
    setStyleSheet(
        QStringLiteral(
            "#filedialog { background: %1; border: none; border-top: 2px solid %2; "
            "border-bottom: 2px solid %2; }"
            "QPushButton#accent { background: %3; color: %4; border: none; }"
            "QTreeWidget, QListWidget#places { background: %4; border: none; outline: none; }"
            "QTreeWidget::item, QListWidget#places::item { padding: 2px 4px; color: %5; }"
            "QTreeWidget::item:selected { background: %6; color: %5; }"
            "QListWidget#places::item:selected { background: %6; color: %5; "
            "border-left: 2px solid %3; }"
            "QTreeWidget::item:hover, QListWidget#places::item:hover { background: %6; }"
            "QHeaderView::section { background: %1; color: %7; border: none; "
            "border-bottom: 1px solid %2; padding: 3px 6px; }"
            "QToolButton#section { border: none; background: transparent; padding: 2px 0; "
            "color: %7; }")
            .arg(c(look.panel), c(look.rule), c(look.selection), c(look.bg), c(look.text),
                 c(look.hover), c(look.weak)));
}

QString FileDialog::absolute(const QString &dir) const
{
    if (dir.startsWith(QLatin1Char('/')))
        return dir;
    const QString root = s_->places ? q(s_->places->root) : QString();
    if (dir.isEmpty() || dir == QStringLiteral("."))
        return root.isEmpty() ? QStringLiteral(".") : root;
    return root.isEmpty() ? dir : q(join_path(root.toStdString(), dir.toStdString()));
}

void FileDialog::type_path()
{
    // any path of the engine's machine: an absolute one as it is, a relative one from here
    QString t = path_->text().trimmed();
    if (t.isEmpty())
        return;
    if (!t.startsWith(QLatin1Char('/')))
        t = q(join_path(absolute(dir_).toStdString(), t.toStdString()));
    while (t.size() > 1 && t.endsWith(QLatin1Char('/')))
        t.chop(1);
    go_to(t);
}

void FileDialog::set_bookmarks(std::vector<std::string> b)
{
    bookmarks_ = std::move(b);
    fill_bookmarks();
}

void FileDialog::set_recent(std::vector<std::string> r)
{
    recent_dirs_ = std::move(r);
    fill_recent();
}

void FileDialog::add_bookmark()
{
    const std::string d = absolute(dir_).toStdString();
    if (std::ranges::find(bookmarks_, d) == bookmarks_.end()) {
        bookmarks_.push_back(d);
        fill_bookmarks();
    }
}

void FileDialog::fill_bookmarks()
{
    bookmarks_list_->clear();
    for (const std::string &b : bookmarks_) {
        const QString d = q(b);
        auto *i = new QListWidgetItem(
            style()->standardIcon(QStyle::SP_DirIcon),
            d == QStringLiteral("/") ? d : d.section(QLatin1Char('/'), -1), bookmarks_list_);
        i->setToolTip(absolute(d));
        i->setData(Qt::UserRole, d);
    }
    fit_rows(bookmarks_list_);
}

void FileDialog::fill_recent()
{
    recent_->clear();
    for (const std::string &r : recent_dirs_) {
        const QString d = q(r);
        auto *i = new QListWidgetItem(
            style()->standardIcon(QStyle::SP_DirIcon),
            d == QStringLiteral("/") ? d : d.section(QLatin1Char('/'), -1), recent_);
        i->setToolTip(absolute(d));
        i->setData(Qt::UserRole, d);
    }
    fit_rows(recent_);
}

void FileDialog::fill_places()
{
    system_->clear();
    volumes_->clear();
    const auto add = [this](QListWidget *l, QStyle::StandardPixmap icon, const QString &name,
                            const QString &path) {
        auto *i = new QListWidgetItem(style()->standardIcon(icon), name, l);
        i->setToolTip(path);
        i->setData(Qt::UserRole, path);
    };
    if (!s_->places) { // an engine without X-33: its working folder only
        add(system_, QStyle::SP_DirOpenIcon, QStringLiteral("Work folder"), QStringLiteral("."));
    } else {
        const QString root = q(s_->places->root);
        add(system_, QStyle::SP_DirOpenIcon,
            QStringLiteral("Work folder (%1)").arg(root.section(QLatin1Char('/'), -1)), root);
        for (const protocol::res::Place &p : s_->places->places)
            if (p.section == "system")
                add(system_, p.name == "Home" ? QStyle::SP_DirHomeIcon : QStyle::SP_DriveHDIcon,
                    q(p.name), q(p.path));
            else
                add(volumes_, QStyle::SP_DriveHDIcon, q(p.name), q(p.path));
        places_shown_ = true;
        if (dir_ == QStringLiteral(".")) // the start by its absolute path
            visit(root, false);
    }
    fit_rows(system_);
    fit_rows(volumes_);
    volumes_->setVisible(volumes_->count() > 0);
}

bool FileDialog::eventFilter(QObject *o, QEvent *e)
{
    if (o == title_) { // the window has no frame: it is dragged by its title
        if (e->type() == QEvent::MouseButtonPress) {
            dragging_ = true;
            drag_from_ = static_cast<QMouseEvent *>(e)->globalPosition().toPoint() - pos();
            return true;
        }
        if (e->type() == QEvent::MouseMove && dragging_) {
            move(static_cast<QMouseEvent *>(e)->globalPosition().toPoint() - drag_from_);
            return true;
        }
        if (e->type() == QEvent::MouseButtonRelease) {
            dragging_ = false;
            return true;
        }
    }
    return QDialog::eventFilter(o, e);
}

void FileDialog::go_to(const QString &dir)
{
    visit(dir, true);
}

void FileDialog::visit(const QString &dir, bool record)
{
    if (record && dir != dir_) {
        back_.push_back(dir_);
        forward_.clear();
    }
    dir_ = dir.isEmpty() ? QStringLiteral(".") : dir;
    path_->setText(absolute(dir_));
    back_button_->setEnabled(!back_.empty());
    forward_button_->setEnabled(!forward_.empty());
    up_button_->setEnabled(dir_ != QStringLiteral("/"));
    shown_dir_ = QStringLiteral("\x01"); // anything: the list is made again when the answer comes
    s_->dirs.erase(dir_.toStdString());
    s_->ask_dir(dir_.toStdString());
    fill_files();
}

void FileDialog::fill_files()
{
    const std::string key = dir_.toStdString();
    std::vector<protocol::res::DirEntry> entries;
    if (const auto it = s_->dirs.find(key); it != s_->dirs.end())
        entries = it->second;
    else if (const auto old = s_->listings.find(key); old != s_->listings.end())
        for (const protocol::FileEntry &f : old->second) // an engine without X-32
            entries.push_back({f.name, f.is_dir, 0, 0});
    else
        return;
    if (shown_dir_ == dir_ && shown_ == entries && shown_filter_ == filter_->currentIndex() &&
        shown_search_ == search_->text())
        return; // nothing new: the cursor stays where it is
    shown_dir_ = dir_;
    shown_ = entries;
    shown_filter_ = filter_->currentIndex();
    shown_search_ = search_->text();
    files_->setSortingEnabled(false);
    files_->clear();
    const bool only_patches = filter_->currentIndex() == 1;
    const QString needle = search_->text().trimmed();
    const QIcon folder = style()->standardIcon(QStyle::SP_DirIcon);
    const QIcon file = style()->standardIcon(QStyle::SP_FileIcon);
    for (const protocol::res::DirEntry &e : entries) {
        const QString name = q(e.name);
        if (only_patches && !e.is_dir && !is_patch(name))
            continue;
        if (!needle.isEmpty() && !name.contains(needle, Qt::CaseInsensitive))
            continue;
        auto *item = new FileItem(files_);
        item->folder = e.is_dir;
        item->modified = e.modified;
        item->size = e.size;
        item->setIcon(0, e.is_dir ? folder : file);
        item->setText(0, name);
        item->setText(1, e.modified > 0 ? QDateTime::fromSecsSinceEpoch(e.modified)
                                              .toString(QStringLiteral("dd MMM yyyy HH:mm"))
                                        : QString());
        item->setText(2, e.is_dir ? QString() : size_text(e.size));
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setData(0, Qt::UserRole, e.is_dir);
        item->setData(0, Qt::UserRole + 1, q(join_path(dir_.toStdString(), e.name)));
        if (!e.is_dir && !is_patch(name)) // a file that is not a patch: shown, not opened
            for (int c = 0; c < 3; ++c)
                item->setForeground(c, dim_);
    }
    files_->setSortingEnabled(true);
    for (int r = 0; r < files_->topLevelItemCount(); ++r) // the first patch is pictured at once
        if (is_patch(files_->topLevelItem(r)->text(0))) {
            files_->setCurrentItem(files_->topLevelItem(r));
            break;
        }
}

void FileDialog::refresh()
{
    if (!places_shown_ && s_->places)
        fill_places();
    update_preview(); // the text of the patch under the cursor may have arrived
    fill_files();
    s_->files.reset();
}

void FileDialog::show_preview(QTreeWidgetItem *item)
{
    preview_shown_.clear();
    if (!item || item->data(0, Qt::UserRole).toBool()) { // a folder: nothing to picture
        preview_->clear();
        caption_->clear();
        return;
    }
    const QString path = item->data(0, Qt::UserRole + 1).toString();
    name_->setText(path.section(QLatin1Char('/'), -1));
    if (!is_patch(path)) {
        preview_->clear();
        caption_->setText(QStringLiteral("not a patch"));
        return;
    }
    preview_shown_ = path;
    s_->ask_patch(path.toStdString());
    update_preview();
}

void FileDialog::update_preview()
{
    if (preview_shown_.isEmpty())
        return;
    const auto it = s_->patch_texts.find(preview_shown_.toStdString());
    if (it == s_->patch_texts.end()) {
        preview_->set_patch(preview_shown_, {}); // "loading…"
        caption_->clear();
        return;
    }
    if (preview_->has_patch() && preview_name_ == preview_shown_)
        return;
    preview_name_ = preview_shown_;
    preview_->set_patch(preview_shown_, it->second);
    caption_->setText(preview_->caption());
}

void FileDialog::activate(QTreeWidgetItem *item)
{
    if (!item)
        return;
    const QString target = item->data(0, Qt::UserRole + 1).toString();
    if (item->data(0, Qt::UserRole).toBool()) {
        go_to(target);
        return;
    }
    if (!saving_ && !is_patch(target))
        return; // only a patch opens
    path_out_ = target;
    accept();
}

void FileDialog::accept_name()
{
    QString name = name_->text().trimmed();
    if (name.isEmpty()) {
        if (!saving_ && files_->currentItem())
            activate(files_->currentItem());
        return;
    }
    if (saving_ && !name.contains(QLatin1Char('.')))
        name += QStringLiteral(".hyp"); // the patch extension when none is given
    if (!saving_ && !is_patch(name))
        return;
    path_out_ = q(join_path(dir_.toStdString(), name.toStdString()));
    accept();
}

LockKeyDialog::LockKeyDialog(const QKeySequence &current,
                             std::function<QString(const QKeySequence &)> taken, QWidget *parent)
    : QDialog(parent)
    , taken_(std::move(taken))
{
    setWindowTitle(QStringLiteral("Lock key"));
    auto *root = new QVBoxLayout(this);
    root->addWidget(new QLabel(
        QStringLiteral("Press the key that locks and unlocks the patch and the panel:"), this));
    edit_ = new QKeySequenceEdit(current, this);
    edit_->setMaximumSequenceLength(1); // one combination, not a chord of several
    edit_->setClearButtonEnabled(true);
    root->addWidget(edit_);
    problem_ = new QLabel(this);
    problem_->setObjectName(QStringLiteral("weak"));
    root->addWidget(problem_);
    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, this);
    ok_ = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this,
            [this] { edit_->setKeySequence(QKeySequence(QStringLiteral("Ctrl+E"))); });
    root->addWidget(buttons);
    connect(edit_, &QKeySequenceEdit::keySequenceChanged, this, [this] { check(); });
    check();
    edit_->setFocus();
}

QKeySequence LockKeyDialog::key() const
{
    return edit_->keySequence();
}

void LockKeyDialog::check()
{
    QString why;
    const QKeySequence k = key();
    if (k.isEmpty())
        why = QStringLiteral("Press a key.");
    else if (k[0].key() == Qt::Key_Escape)
        why = QStringLiteral("Esc leaves Present and editors; choose another key.");
    else if (const QString owner = taken_ ? taken_(k) : QString(); !owner.isEmpty())
        why = QStringLiteral("Already used: %1.").arg(owner);
    problem_->setText(why);
    ok_->setEnabled(why.isEmpty());
}

} // namespace hy::editor_widgets

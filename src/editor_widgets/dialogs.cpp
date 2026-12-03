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
        return QStringLiteral("%1 KB").arg(static_cast<double>(n) / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(static_cast<double>(n) / (1024.0 * 1024.0), 0, 'f', 1);
}
bool is_patch(const QString &name)
{
    return name.endsWith(QStringLiteral(".hyp"));
}
} // namespace

FileDialog::FileDialog(client::Session &session, bool saving, QWidget *parent)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint)
    , s_(&session)
    , saving_(saving)
    , title_(new QLabel(saving ? QStringLiteral("Save as") : QStringLiteral("Open"), this))
    , back_button_(new QToolButton(this))
    , forward_button_(new QToolButton(this))
    , up_button_(new QToolButton(this))
    , path_(new QLineEdit(this))
    , places_(new QListWidget(this))
    , files_(new QTreeWidget(this))
    , name_(new QLineEdit(this))
    , filter_(new QComboBox(this))
    , preview_(new PatchPreview(this))
    , caption_(new QLabel(this))
{
    setObjectName(QStringLiteral("filedialog"));
    setAttribute(Qt::WA_StyledBackground, true);
    setWindowTitle(title_->text());
    resize(1040, 600);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(14, 10, 14, 12);
    lay->setSpacing(8);
    // the title (the window has no frame: it is dragged by it)
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    title_->setCursor(Qt::SizeAllCursor);
    title_->installEventFilter(this);
    lay->addWidget(title_);
    // back, forward, up, the path
    auto *nav = new QHBoxLayout();
    back_button_->setText(QStringLiteral("‹"));
    back_button_->setToolTip(QStringLiteral("Back"));
    forward_button_->setText(QStringLiteral("›"));
    forward_button_->setToolTip(QStringLiteral("Forward"));
    up_button_->setText(QStringLiteral("↑"));
    up_button_->setToolTip(QStringLiteral("Up"));
    for (QToolButton *b : {back_button_, forward_button_, up_button_}) {
        b->setFixedWidth(28);
        nav->addWidget(b);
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
        if (!dir_.isEmpty())
            go_to(q(parent_dir(dir_.toStdString())));
    });
    nav->addWidget(path_, 1);
    connect(path_, &QLineEdit::returnPressed, this, [this] {
        QString d = path_->text().trimmed();
        while (d.startsWith(QLatin1Char('/')))
            d.remove(0, 1);
        go_to(d);
    });
    lay->addLayout(nav);
    // the places, the files, the picture
    auto *row = new QHBoxLayout();
    auto *left = new QVBoxLayout();
    places_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(places_, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *i) { go_to(i->data(Qt::UserRole).toString()); });
    connect(places_, &QListWidget::customContextMenuRequested, this, [this](const QPoint &at) {
        QListWidgetItem *i = places_->itemAt(at);
        if (!i || i->data(Qt::UserRole + 1).toBool() == false)
            return; // the root stays
        QMenu menu(this);
        menu.addAction(QStringLiteral("Remove bookmark"), this, [this, i] {
            const std::string d = i->data(Qt::UserRole).toString().toStdString();
            std::erase(bookmarks_, d);
            fill_places();
        });
        menu.exec(places_->viewport()->mapToGlobal(at));
    });
    left->addWidget(places_, 1);
    auto *add = new QPushButton(QStringLiteral("+ Bookmark"), this);
    connect(add, &QPushButton::clicked, this, [this] { add_bookmark(); });
    left->addWidget(add);
    row->addLayout(left, 2);
    files_->setColumnCount(3);
    files_->setHeaderLabels(
        {QStringLiteral("Name"), QStringLiteral("Size"), QStringLiteral("Modified")});
    files_->setRootIsDecorated(false);
    files_->setUniformRowHeights(true);
    files_->setAllColumnsShowFocus(true);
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
    row->addWidget(files_, 5);
    auto *right = new QVBoxLayout();
    right->addWidget(preview_, 1);
    caption_->setObjectName(QStringLiteral("weak"));
    caption_->setWordWrap(true);
    right->addWidget(caption_);
    row->addLayout(right, 5);
    lay->addLayout(row, 1);
    // the name, the filter, the buttons
    auto *bottom = new QHBoxLayout();
    bottom->addWidget(new QLabel(QStringLiteral("Name:"), this));
    name_->setPlaceholderText(saving ? QStringLiteral("file name (.hyp)") : QString());
    bottom->addWidget(name_, 1);
    filter_->addItems({QStringLiteral("All files"), QStringLiteral("Patches (*.hyp)")});
    connect(filter_, &QComboBox::currentIndexChanged, this, [this](int) { fill_files(); });
    bottom->addWidget(filter_);
    auto *buttons = new QDialogButtonBox(this);
    auto *ok = buttons->addButton(saving ? QStringLiteral("Save") : QStringLiteral("Open"),
                                  QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    ok->setDefault(true);
    bottom->addWidget(buttons);
    lay->addLayout(bottom);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, [this] { accept_name(); });
    connect(name_, &QLineEdit::returnPressed, this, [this] { accept_name(); });
    fill_places();
    go_to(QString());
}

void FileDialog::set_look(const editor::Look &look)
{
    preview_->set_look(look);
    const auto c = [](editor::Rgba x) { return QColor(x.r, x.g, x.b).name(); };
    // a table, like the floating windows: heavy rules above and below, no sides (M13-03)
    setStyleSheet(QStringLiteral("#filedialog { background: %1; border: none; "
                                 "border-top: 2px solid %2; border-bottom: 2px solid %2; }")
                      .arg(c(look.panel), c(look.rule)));
}

void FileDialog::set_bookmarks(std::vector<std::string> b)
{
    bookmarks_ = std::move(b);
    fill_places();
}

void FileDialog::add_bookmark()
{
    const std::string d = dir_.toStdString();
    if (!dir_.isEmpty() && std::ranges::find(bookmarks_, d) == bookmarks_.end()) {
        bookmarks_.push_back(d);
        fill_places();
    }
}

void FileDialog::fill_places()
{
    places_->clear();
    auto *root = new QListWidgetItem(QStringLiteral("Root"), places_);
    root->setData(Qt::UserRole, QString());
    root->setData(Qt::UserRole + 1, false);
    for (const std::string &b : bookmarks_) {
        const QString d = q(b);
        auto *i = new QListWidgetItem(d.section(QLatin1Char('/'), -1), places_);
        i->setToolTip(d);
        i->setData(Qt::UserRole, d);
        i->setData(Qt::UserRole + 1, true);
    }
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
    visit(dir == QStringLiteral(".") ? QString() : dir, true);
}

void FileDialog::visit(const QString &dir, bool record)
{
    if (record && dir != dir_) {
        back_.push_back(dir_);
        forward_.clear();
    }
    dir_ = dir;
    path_->setText(QStringLiteral("/") + dir_);
    back_button_->setEnabled(!back_.empty());
    forward_button_->setEnabled(!forward_.empty());
    up_button_->setEnabled(!dir_.isEmpty());
    shown_dir_ = QStringLiteral("\x01"); // anything: the list is made again when the answer comes
    s_->ask_dir(dir_.isEmpty() ? "." : dir_.toStdString());
    fill_files();
}

void FileDialog::fill_files()
{
    const std::string key = dir_.isEmpty() ? "." : dir_.toStdString();
    std::vector<protocol::res::DirEntry> entries;
    if (const auto it = s_->dirs.find(key); it != s_->dirs.end())
        entries = it->second;
    else if (const auto old = s_->listings.find(key); old != s_->listings.end())
        for (const protocol::FileEntry &f : old->second) // an engine without X-32
            entries.push_back({f.name, f.is_dir, 0, 0});
    else
        return;
    if (shown_dir_ == dir_ && shown_ == entries && shown_filter_ == filter_->currentIndex())
        return; // nothing new: the cursor stays where it is
    shown_dir_ = dir_;
    shown_ = entries;
    shown_filter_ = filter_->currentIndex();
    files_->clear();
    const bool only_patches = filter_->currentIndex() == 1;
    for (const protocol::res::DirEntry &e : entries) {
        const QString name = q(e.name);
        if (only_patches && !e.is_dir && !is_patch(name))
            continue;
        auto *item = new QTreeWidgetItem(files_);
        item->setText(0, e.is_dir ? name + QStringLiteral("/") : name);
        item->setText(1, e.is_dir ? QString() : size_text(e.size));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setText(2, e.modified > 0 ? QDateTime::fromSecsSinceEpoch(e.modified)
                                              .toString(QStringLiteral("yyyy-MM-dd HH:mm"))
                                        : QString());
        item->setData(0, Qt::UserRole, e.is_dir);
        item->setData(0, Qt::UserRole + 1, q(join_path(dir_.toStdString(), e.name)));
        if (!e.is_dir && !is_patch(name)) // a file that is not a patch: shown, not opened
            for (int c = 0; c < 3; ++c)
                item->setForeground(c, palette().color(QPalette::PlaceholderText));
    }
    for (int r = 0; r < files_->topLevelItemCount(); ++r) // the first patch is pictured at once
        if (is_patch(files_->topLevelItem(r)->text(0))) {
            files_->setCurrentItem(files_->topLevelItem(r));
            break;
        }
}

void FileDialog::refresh()
{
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

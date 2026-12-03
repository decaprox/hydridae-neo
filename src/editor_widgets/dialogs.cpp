#include "hy/editor_widgets/dialogs.hpp"

#include <QHBoxLayout>

#include "hy/editor_widgets/patch_preview.hpp"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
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

FileDialog::FileDialog(client::Session &session, bool saving, QWidget *parent)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint)
    , s_(&session)
    , saving_(saving)
    , title_(new QLabel(saving ? QStringLiteral("Save as") : QStringLiteral("Open"), this))
    , crumbs_(new QWidget(this))
    , tree_(new QTreeWidget(this))
    , list_(new QListWidget(this))
    , name_(new QLineEdit(this))
    , preview_(new PatchPreview(this))
    , caption_(new QLabel(this))
{
    setObjectName(QStringLiteral("filedialog"));
    setAttribute(Qt::WA_StyledBackground, true);
    setWindowTitle(title_->text());
    resize(980, 560);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(14, 10, 14, 12);
    // the title (the window is dragged by it) and the path as buttons
    auto *head = new QHBoxLayout();
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    title_->setCursor(Qt::SizeAllCursor);
    title_->installEventFilter(this);
    head->addWidget(title_);
    head->addSpacing(16);
    new QHBoxLayout(crumbs_);
    crumbs_->layout()->setContentsMargins(0, 0, 0, 0);
    crumbs_->layout()->setSpacing(0);
    head->addWidget(crumbs_, 1);
    auto *up = new QPushButton(QStringLiteral("Up"), this);
    connect(up, &QPushButton::clicked, this, [this] {
        if (!dir_.isEmpty() && dir_ != QStringLiteral("."))
            go_to(q(parent_dir(dir_.toStdString())));
    });
    head->addWidget(up);
    lay->addLayout(head);
    // the folders, what is in the current one, the picture of the patch under the cursor
    auto *row = new QHBoxLayout();
    tree_->setHeaderHidden(true);
    tree_->setColumnCount(1);
    auto *root = new QTreeWidgetItem(tree_, {QStringLiteral("root")});
    root->setData(0, Qt::UserRole, QStringLiteral("."));
    root->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    connect(tree_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *i) {
        ask_listing(i->data(0, Qt::UserRole).toString());
        fill_tree(i);
    });
    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *i, int) {
        const QString d = i->data(0, Qt::UserRole).toString();
        go_to(d == QStringLiteral(".") ? QString() : d);
    });
    row->addWidget(tree_, 2);
    row->addWidget(list_, 3);
    auto *right = new QVBoxLayout();
    right->addWidget(preview_, 1);
    caption_->setObjectName(QStringLiteral("weak"));
    caption_->setWordWrap(true);
    right->addWidget(caption_);
    row->addLayout(right, 5);
    lay->addLayout(row, 1);
    name_->setPlaceholderText(QStringLiteral("file name (.hyp)"));
    if (saving)
        lay->addWidget(name_);
    else
        name_->hide();
    auto *buttons = new QDialogButtonBox(this);
    auto *ok = buttons->addButton(saving ? QStringLiteral("Save") : QStringLiteral("Open"),
                                  QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    ok->setDefault(true);
    lay->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(list_, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *i) { activate(i); });
    connect(list_, &QListWidget::itemActivated, this, [this](QListWidgetItem *i) { activate(i); });
    connect(list_, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem *i, QListWidgetItem *) { show_preview(i); });
    connect(ok, &QPushButton::clicked, this, [this] {
        if (saving_)
            accept_name();
        else if (list_->currentItem())
            activate(list_->currentItem());
    });
    connect(name_, &QLineEdit::returnPressed, this, [this] { accept_name(); });
    go_to(QString());
    root->setExpanded(true);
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

void FileDialog::ask_listing(const QString &dir)
{
    s_->request(protocol::req::ListFiles{dir.isEmpty() ? "." : dir.toStdString()},
                client::Pending{client::Pending::Kind::Files});
}

void FileDialog::go_to(const QString &dir)
{
    dir_ = dir == QStringLiteral(".") ? QString() : dir;
    shown_.erase(dir_); // shown again when its (fresh) listing comes
    ask_listing(dir_);
    update_crumbs();
    fill_list();
    if (QTreeWidgetItem *i = tree_item(dir_.isEmpty() ? QStringLiteral(".") : dir_)) {
        tree_->setCurrentItem(i);
        i->setExpanded(true);
    }
}

void FileDialog::update_crumbs()
{
    QLayout *l = crumbs_->layout();
    while (QLayoutItem *it = l->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    QStringList parts{QStringLiteral("root")};
    if (!dir_.isEmpty())
        parts += dir_.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (int i = 0; i < parts.size(); ++i) {
        if (i > 0)
            l->addWidget(new QLabel(QStringLiteral(" › "), crumbs_));
        auto *b = new QToolButton(crumbs_);
        b->setText(parts[i]);
        b->setObjectName(QStringLiteral("crumb"));
        const QString target = i == 0 ? QString() : parts.mid(1, i).join(QLatin1Char('/'));
        connect(b, &QToolButton::clicked, this, [this, target] { go_to(target); });
        l->addWidget(b);
    }
    static_cast<QHBoxLayout *>(l)->addStretch(1);
}

QTreeWidgetItem *FileDialog::tree_item(const QString &dir) const
{
    QList<QTreeWidgetItem *> todo{tree_->topLevelItem(0)};
    while (!todo.isEmpty()) {
        QTreeWidgetItem *i = todo.takeFirst();
        if (!i)
            continue;
        if (i->data(0, Qt::UserRole).toString() == dir)
            return i;
        for (int k = 0; k < i->childCount(); ++k)
            todo.push_back(i->child(k));
    }
    return nullptr;
}

void FileDialog::fill_tree(QTreeWidgetItem *item)
{
    const QString dir = item->data(0, Qt::UserRole).toString();
    const auto it = s_->listings.find(dir.toStdString());
    if (it == s_->listings.end())
        return;
    QStringList have;
    for (int k = 0; k < item->childCount(); ++k)
        have << item->child(k)->text(0);
    QStringList want;
    for (const protocol::FileEntry &e : it->second)
        if (e.is_dir)
            want << q(e.name);
    if (have == want)
        return;
    qDeleteAll(item->takeChildren());
    for (const QString &name : want) {
        auto *c = new QTreeWidgetItem(item, {name});
        c->setData(0, Qt::UserRole,
                   dir == QStringLiteral(".")
                       ? name
                       : q(join_path(dir.toStdString(), name.toStdString())));
        c->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    }
    if (want.isEmpty())
        item->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicator);
}

void FileDialog::fill_list()
{
    const std::string key = dir_.isEmpty() ? "." : dir_.toStdString();
    const auto it = s_->listings.find(key);
    if (it == s_->listings.end())
        return;
    if (const auto was = shown_.find(dir_); was != shown_.end() && was->second == it->second)
        return; // nothing new: the cursor stays where it is
    shown_.insert_or_assign(dir_, it->second);
    list_->clear();
    if (!dir_.isEmpty()) {
        auto *upi = new QListWidgetItem(QStringLiteral(".."));
        upi->setData(Qt::UserRole, true);
        upi->setData(Qt::UserRole + 1, q(parent_dir(dir_.toStdString())));
        list_->addItem(upi);
    }
    for (const protocol::FileEntry &e : it->second) {
        auto *item = new QListWidgetItem((e.is_dir ? QStringLiteral("▸ ") : QString()) + q(e.name));
        item->setData(Qt::UserRole, e.is_dir);
        item->setData(Qt::UserRole + 1, q(join_path(dir_.toStdString(), e.name)));
        list_->addItem(item);
    }
    // the first patch is pictured at once
    for (int r = 0; r < list_->count(); ++r)
        if (!list_->item(r)->data(Qt::UserRole).toBool()) {
            list_->setCurrentRow(r);
            break;
        }
}

void FileDialog::refresh()
{
    update_preview(); // the text of the patch under the cursor may have arrived
    fill_list();
    // the folders opened in the tree whose listings came
    QList<QTreeWidgetItem *> todo{tree_->topLevelItem(0)};
    while (!todo.isEmpty()) {
        QTreeWidgetItem *i = todo.takeFirst();
        if (!i || !i->isExpanded())
            continue;
        fill_tree(i);
        for (int k = 0; k < i->childCount(); ++k)
            todo.push_back(i->child(k));
    }
    s_->files.reset();
}

void FileDialog::show_preview(QListWidgetItem *item)
{
    preview_shown_.clear();
    if (!item || item->data(Qt::UserRole).toBool()) { // a directory: nothing to picture
        preview_->clear();
        caption_->clear();
        return;
    }
    const QString path = item->data(Qt::UserRole + 1).toString();
    preview_shown_ = path;
    if (saving_)
        name_->setText(path.section(QLatin1Char('/'), -1));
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

void FileDialog::activate(QListWidgetItem *item)
{
    const QString target = item->data(Qt::UserRole + 1).toString();
    if (item->data(Qt::UserRole).toBool()) {
        go_to(target);
        return;
    }
    if (saving_) {
        name_->setText(target);
        return;
    }
    path_ = target;
    accept();
}

void FileDialog::accept_name()
{
    if (name_->text().trimmed().isEmpty())
        return;
    QString name = name_->text().trimmed();
    if (!name.contains(QLatin1Char('.')))
        name += QStringLiteral(".hyp"); // the patch extension when none is given
    path_ = q(join_path(dir_.toStdString(), name.toStdString()));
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

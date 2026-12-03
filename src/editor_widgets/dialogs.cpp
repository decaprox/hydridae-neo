#include "hy/editor_widgets/dialogs.hpp"

#include <QHBoxLayout>

#include "hy/editor_widgets/patch_preview.hpp"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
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
    : QDialog(parent)
    , s_(&session)
    , saving_(saving)
    , list_(new QListWidget(this))
    , name_(new QLineEdit(this))
    , where_(new QLabel(this))
    , preview_(new PatchPreview(this))
    , caption_(new QLabel(this))
{
    setWindowTitle(saving ? QStringLiteral("Save as") : QStringLiteral("Open"));
    resize(780, 480);
    auto *lay = new QVBoxLayout(this);
    where_->setObjectName(QStringLiteral("weak"));
    lay->addWidget(where_);
    // the files on the left, the picture of the one under the cursor on the right
    auto *row = new QHBoxLayout();
    row->addWidget(list_, 2);
    auto *right = new QVBoxLayout();
    right->addWidget(preview_, 1);
    caption_->setObjectName(QStringLiteral("weak"));
    caption_->setWordWrap(true);
    right->addWidget(caption_);
    row->addLayout(right, 3);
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
}

void FileDialog::set_look(const editor::Look &look)
{
    preview_->set_look(look);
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

void FileDialog::go_to(const QString &dir)
{
    dir_ = dir;
    s_->request(protocol::req::ListFiles{dir.isEmpty() ? "." : dir.toStdString()},
                client::Pending{client::Pending::Kind::Files});
}

void FileDialog::refresh()
{
    update_preview(); // the text of the patch under the cursor may have arrived
    if (!s_->files)
        return;
    const auto &[dir, entries] = *s_->files;
    list_->clear();
    if (!dir_.isEmpty() && dir_ != QStringLiteral(".")) {
        auto *up = new QListWidgetItem(QStringLiteral(".."));
        up->setData(Qt::UserRole, true);
        up->setData(Qt::UserRole + 1, q(parent_dir(dir_.toStdString())));
        list_->addItem(up);
    }
    for (const protocol::FileEntry &e : entries) {
        auto *item = new QListWidgetItem((e.is_dir ? QStringLiteral("▸ ") : QString()) + q(e.name));
        item->setData(Qt::UserRole, e.is_dir);
        item->setData(Qt::UserRole + 1, q(join_path(dir_.toStdString(), e.name)));
        list_->addItem(item);
    }
    s_->files.reset();
    where_->setText(
        QStringLiteral("on the engine: %1/").arg(dir_.isEmpty() ? QStringLiteral(".") : dir_));
    if (list_->count() > 0)
        list_->setCurrentRow(0); // the first entry is previewed at once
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

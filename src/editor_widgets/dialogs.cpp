#include "hy/editor_widgets/dialogs.hpp"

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
        auto *err = new QTableWidgetItem(q(r.error));
        if (!r.error.empty())
            err->setForeground(QColor(220, 60, 60));
        table_->setItem(i, 2, err);
    }
}

FileDialog::FileDialog(client::Session &session, bool saving, QWidget *parent)
    : QDialog(parent)
    , s_(&session)
    , saving_(saving)
    , list_(new QListWidget(this))
    , name_(new QLineEdit(this))
{
    setWindowTitle(saving ? QStringLiteral("Save as") : QStringLiteral("Open"));
    resize(420, 380);
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(list_);
    if (saving)
        lay->addWidget(name_);
    else
        name_->hide();
    auto *ok = new QPushButton(saving ? QStringLiteral("Save") : QStringLiteral("Open"), this);
    lay->addWidget(ok);
    connect(list_, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *i) { activate(i); });
    connect(ok, &QPushButton::clicked, this, [this] {
        if (saving_)
            accept_name();
        else if (list_->currentItem())
            activate(list_->currentItem());
    });
    connect(name_, &QLineEdit::returnPressed, this, [this] { accept_name(); });
    go_to(QString());
}

void FileDialog::go_to(const QString &dir)
{
    dir_ = dir;
    s_->request(protocol::req::ListFiles{dir.isEmpty() ? "." : dir.toStdString()},
                client::Pending{client::Pending::Kind::Files});
}

void FileDialog::refresh()
{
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
    path_ = q(join_path(dir_.toStdString(), name_->text().trimmed().toStdString()));
    accept();
}

} // namespace hy::editor_widgets

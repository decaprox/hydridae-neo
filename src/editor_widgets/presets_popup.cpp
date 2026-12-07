#include "hy/editor_widgets/presets_popup.hpp"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace hy::editor_widgets {

PresetsPopup::PresetsPopup(QWidget *parent)
    : QFrame(parent, Qt::Popup)
{
    setObjectName(QStringLiteral("presetspopup"));
    setAttribute(Qt::WA_NoMouseReplay); // a click on the button that opened it only closes it
    setFixedWidth(300);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(10, 8, 10, 10);
    lay->setSpacing(6);
    auto *title = new QLabel(QStringLiteral("Presets"), this);
    title->setObjectName(QStringLiteral("presetstitle"));
    lay->addWidget(title);
    note_ = new QLabel(this);
    note_->setObjectName(QStringLiteral("weak"));
    note_->setWordWrap(true);
    lay->addWidget(note_);
    rows_ = new QWidget(this);
    rows_lay_ = new QVBoxLayout(rows_);
    rows_lay_->setContentsMargins(0, 0, 0, 0);
    rows_lay_->setSpacing(0);
    lay->addWidget(rows_);
    // a new preset: the values of the widgets now, under a name (an existing name: replaced)
    store_row_ = new QWidget(this);
    auto *sl = new QHBoxLayout(store_row_);
    sl->setContentsMargins(0, 4, 0, 0);
    sl->setSpacing(6);
    name_ = new QLineEdit(store_row_);
    name_->setObjectName(QStringLiteral("presetname"));
    store_ = new QPushButton(QStringLiteral("Store"), store_row_);
    store_->setObjectName(QStringLiteral("presetstore"));
    sl->addWidget(name_, 1);
    sl->addWidget(store_);
    lay->addWidget(store_row_);
    auto *keys =
        new QLabel(QStringLiteral("Ctrl+1…9 recall · Ctrl+Shift+1…9 store into 1…9"), this);
    keys->setObjectName(QStringLiteral("dim"));
    lay->addWidget(keys);
    const auto do_store = [this] {
        const QString n =
            name_->text().trimmed().isEmpty() ? fresh_name() : name_->text().trimmed();
        Q_EMIT store(n);
        name_->clear();
    };
    connect(store_, &QPushButton::clicked, this, do_store);
    connect(name_, &QLineEdit::returnPressed, this, do_store);
    connect(name_, &QLineEdit::textChanged, this, [this] { update_store_button(); });
}

void PresetsPopup::set_look(const editor::Look &look)
{
    look_ = look;
    update();
}

QString PresetsPopup::fresh_name() const
{
    for (int i = static_cast<int>(state_.names.size()) + 1;; ++i) {
        const QString n = QStringLiteral("preset %1").arg(i);
        if (!state_.names.contains(n))
            return n;
    }
}

void PresetsPopup::update_store_button()
{
    const QString n = name_->text().trimmed();
    store_->setText(!n.isEmpty() && state_.names.contains(n) ? QStringLiteral("Replace")
                                                             : QStringLiteral("Store"));
    name_->setPlaceholderText(fresh_name());
}

void PresetsPopup::set_state(const State &state)
{
    if (built_ && state == state_)
        return;
    state_ = state;
    built_ = true;
    if (!state_.names.contains(confirm_delete_))
        confirm_delete_.clear();
    rebuild();
}

void PresetsPopup::rebuild()
{
    while (QLayoutItem *it = rows_lay_->takeAt(0)) {
        if (QWidget *w = it->widget()) {
            w->hide();
            w->setObjectName(QString()); // gone: findChildren does not see it
            w->deleteLater();            // a button of it may be the sender of this change
        }
        delete it;
    }
    QString note = state_.note;
    if (note.isEmpty() && state_.names.isEmpty())
        note = state_.can_store ? QStringLiteral("No presets yet: store the values of the "
                                                 "widgets now under a name.")
                                : QStringLiteral("No presets.");
    else if (note.isEmpty() && !state_.can_recall)
        note = QStringLiteral("Read-only: recalling needs the edit lock.");
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    const bool listed = state_.note.isEmpty();
    for (int i = 0; listed && i < state_.names.size(); ++i) {
        const QString name = state_.names[i];
        const bool active = name == state_.active;
        auto *row = new QWidget(rows_);
        row->setObjectName(QStringLiteral("presetrow"));
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        rl->setSpacing(0);
        auto *num = new QLabel(i < 9 ? QString::number(i + 1) : QString(), row);
        num->setObjectName(QStringLiteral("dim"));
        num->setFont(mono);
        num->setFixedWidth(16);
        auto *b = new QPushButton(row);
        b->setObjectName(active ? QStringLiteral("presetactive") : QStringLiteral("preset"));
        b->setFlat(true);
        b->setText(name + (active && state_.modified ? QStringLiteral(" •") : QString()));
        b->setEnabled(state_.can_recall);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setToolTip(i < 9 ? QStringLiteral("Recall (Ctrl+%1)").arg(i + 1)
                            : QStringLiteral("Recall"));
        rl->addWidget(num);
        rl->addWidget(b, 1);
        connect(b, &QPushButton::clicked, this, [this, name] { Q_EMIT recall(name); });
        if (state_.can_store) {
            auto *rep = new QPushButton(QStringLiteral("↻"), row);
            rep->setObjectName(QStringLiteral("presetreplace"));
            rep->setFlat(true);
            rep->setToolTip(
                i < 9 ? QStringLiteral("Replace with the values now (Ctrl+Shift+%1)").arg(i + 1)
                      : QStringLiteral("Replace with the values now"));
            auto *del = new QPushButton(
                confirm_delete_ == name ? QStringLiteral("delete?") : QStringLiteral("×"), row);
            del->setObjectName(QStringLiteral("presetdelete"));
            del->setFlat(true);
            del->setToolTip(confirm_delete_ == name ? QStringLiteral("Click again to delete")
                                                    : QStringLiteral("Delete"));
            rl->addWidget(rep);
            rl->addWidget(del);
            connect(rep, &QPushButton::clicked, this, [this, name] { Q_EMIT store(name); });
            connect(del, &QPushButton::clicked, this, [this, name] {
                if (confirm_delete_ == name) {
                    confirm_delete_.clear();
                    Q_EMIT remove(name);
                } else {
                    confirm_delete_ = name;
                    rebuild();
                }
            });
        }
        rows_lay_->addWidget(row);
        row->show(); // made while the window may be open
    }
    rows_->setVisible(listed && !state_.names.isEmpty());
    store_row_->setVisible(listed && state_.can_store);
    update_store_button();
    adjustSize();
}

QStringList PresetsPopup::row_texts() const
{
    QStringList out;
    for (int i = 0; i < rows_lay_->count(); ++i)
        if (QWidget *row = rows_lay_->itemAt(i)->widget()) {
            const auto *num = row->findChild<QLabel *>(QStringLiteral("dim"));
            QPushButton *b = row->findChild<QPushButton *>(QStringLiteral("preset"));
            if (!b)
                b = row->findChild<QPushButton *>(QStringLiteral("presetactive"));
            out << (num ? num->text() + QStringLiteral("  ") : QString()) +
                       (b ? b->text() : QString());
        }
    return out;
}

QPushButton *PresetsPopup::recall_button(int i) const
{
    if (i < 0 || i >= rows_lay_->count())
        return nullptr;
    QWidget *row = rows_lay_->itemAt(i)->widget();
    QPushButton *b = row->findChild<QPushButton *>(QStringLiteral("preset"));
    return b ? b : row->findChild<QPushButton *>(QStringLiteral("presetactive"));
}

QPushButton *PresetsPopup::replace_button(int i) const
{
    if (i < 0 || i >= rows_lay_->count())
        return nullptr;
    return rows_lay_->itemAt(i)->widget()->findChild<QPushButton *>(
        QStringLiteral("presetreplace"));
}

QPushButton *PresetsPopup::delete_button(int i) const
{
    if (i < 0 || i >= rows_lay_->count())
        return nullptr;
    return rows_lay_->itemAt(i)->widget()->findChild<QPushButton *>(QStringLiteral("presetdelete"));
}

void PresetsPopup::open_at(const QPoint &global)
{
    confirm_delete_.clear();
    rebuild();
    move(global);
    show();
    raise();
    activateWindow();
}

void PresetsPopup::hideEvent(QHideEvent *e)
{
    QFrame::hideEvent(e);
    Q_EMIT closed();
}

void PresetsPopup::keyPressEvent(QKeyEvent *e)
{
    // the digits recall without Ctrl too while the window is open (the field takes them first)
    if (e->modifiers() == Qt::NoModifier && e->key() >= Qt::Key_1 && e->key() <= Qt::Key_9 &&
        !name_->hasFocus()) {
        const int i = e->key() - Qt::Key_1;
        if (i < state_.names.size() && state_.can_recall)
            Q_EMIT recall(state_.names[i]);
        return;
    }
    QFrame::keyPressEvent(e);
}

} // namespace hy::editor_widgets

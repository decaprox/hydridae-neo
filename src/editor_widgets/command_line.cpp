#include "hy/editor_widgets/command_line.hpp"

#include <algorithm>

#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QVBoxLayout>

namespace hy::editor_widgets {

namespace {

constexpr int kRows = 10; // the most rows of the list shown at once

QString last_part(const QString &name)
{
    const qsizetype at = name.lastIndexOf(QStringLiteral("›"));
    return (at < 0 ? name : name.mid(at + 1)).trimmed();
}

} // namespace

CommandLine::CommandLine(QWidget *host)
    : QFrame(host)
    , prompt_(new QLabel(QStringLiteral("M-x"), this))
    , edit_(new QLineEdit(this))
    , list_(new QListWidget(this))
{
    setObjectName(QStringLiteral("commandline"));
    setFrameShape(QFrame::NoFrame);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 4, 6, 4);
    lay->setSpacing(4);
    list_->setObjectName(QStringLiteral("commands"));
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setUniformItemSizes(true);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    lay->addWidget(list_);
    auto *row = new QHBoxLayout();
    row->setSpacing(6);
    prompt_->setObjectName(QStringLiteral("prompt"));
    edit_->setObjectName(QStringLiteral("commandedit"));
    edit_->setPlaceholderText(QStringLiteral("command (Tab completes, Enter runs, Esc closes)"));
    edit_->installEventFilter(this);
    row->addWidget(prompt_);
    row->addWidget(edit_, 1);
    lay->addLayout(row);
    connect(edit_, &QLineEdit::textEdited, this, [this] { filter(); });
    connect(edit_, &QLineEdit::returnPressed, this, [this] { accept_line(); });
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        list_->setCurrentItem(it);
        accept_line();
    });
    host->installEventFilter(this);
    hide();
}

void CommandLine::set_look(const editor::Look &look)
{
    const auto col = [](editor::Rgba x) { return QColor(x.r, x.g, x.b); };
    const QColor window = col(look.panel), deep = col(look.bg), ink = col(look.text);
    const bool dark = window.lightness() < 128;
    const QColor field = dark ? deep.lighter(110) : deep;
    const QColor chosen = dark ? window.lighter(190) : window.darker(125);
    const auto c = [](const QColor &x) { return x.name(); };
    setStyleSheet(
        QStringLiteral("#commandline { background: %1; border-top: 1px solid %5; }"
                       "QLabel#prompt { color: %6; font-weight: bold; }"
                       "QLineEdit#commandedit { background: %2; color: %3; "
                       "border: 1px solid %5; border-radius: 3px; padding: 2px 6px; }"
                       "QListWidget#commands { background: %2; color: %3; "
                       "border: 1px solid %5; border-radius: 3px; outline: none; }"
                       "QListWidget#commands::item { padding: 2px 6px; }"
                       "QListWidget#commands::item:selected { background: %4; "
                       "color: %3; }")
            .arg(c(window), c(field), c(ink), c(chosen), c(col(look.rule)), c(col(look.dim))));
}

void CommandLine::open(std::vector<Command> commands)
{
    commands_ = std::move(commands);
    edit_->clear();
    filter();
    show();
    raise();
    edit_->setFocus(Qt::ShortcutFocusReason);
}

void CommandLine::close_line()
{
    hide();
    if (parentWidget())
        parentWidget()->setFocus(Qt::OtherFocusReason);
}

std::vector<CommandLine::Command> CommandLine::matches(const QString &text) const
{
    const QStringList words = text.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    std::vector<std::pair<int, Command>> found;
    for (const Command &c : commands_) {
        const bool all = std::ranges::all_of(words, [&](const QString &w) {
            return c.name.contains(w, Qt::CaseInsensitive) || c.id.contains(w, Qt::CaseInsensitive);
        });
        if (!all)
            continue;
        // the command's own name beginning with what is typed first, then a part of the path
        int rank = 2;
        if (!words.isEmpty() && last_part(c.name).startsWith(words[0], Qt::CaseInsensitive))
            rank = 0;
        else if (!words.isEmpty() && last_part(c.name).contains(words[0], Qt::CaseInsensitive))
            rank = 1;
        found.emplace_back(rank, c);
    }
    std::ranges::stable_sort(found, {}, &std::pair<int, Command>::first);
    std::vector<Command> out;
    for (auto &[rank, c] : found)
        out.push_back(std::move(c));
    return out;
}

void CommandLine::filter()
{
    list_->clear();
    for (const Command &c : matches(edit_->text())) {
        auto *it = new QListWidgetItem(
            c.shortcut.isEmpty() ? c.name : QStringLiteral("%1    %2").arg(c.name, c.shortcut),
            list_);
        it->setData(Qt::UserRole, c.id);
        it->setData(Qt::UserRole + 1, c.name);
    }
    if (list_->count() > 0)
        list_->setCurrentRow(0);
    const int rows = std::min(list_->count(), kRows);
    list_->setVisible(rows > 0);
    list_->setFixedHeight(rows > 0 ? rows * list_->sizeHintForRow(0) + 4 : 0);
    place();
}

void CommandLine::place()
{
    QWidget *host = parentWidget();
    if (!host)
        return;
    layout()->activate();
    const int h = sizeHint().height();
    setGeometry(0, host->height() - h, host->width(), h);
}

void CommandLine::accept_line()
{
    QListWidgetItem *it = list_->currentItem();
    if (!it) // nothing matches: the line stays, for another try
        return;
    const QString id = it->data(Qt::UserRole).toString();
    close_line();
    Q_EMIT run(id);
}

bool CommandLine::eventFilter(QObject *o, QEvent *e)
{
    if (o == parentWidget() && e->type() == QEvent::Resize && isVisible())
        place();
    if (o == edit_ && e->type() == QEvent::KeyPress) {
        auto *k = static_cast<QKeyEvent *>(e);
        const int row = list_->currentRow();
        switch (k->key()) {
        case Qt::Key_Escape:
            close_line();
            return true;
        case Qt::Key_Down:
            if (row + 1 < list_->count())
                list_->setCurrentRow(row + 1);
            return true;
        case Qt::Key_Up:
            if (row > 0)
                list_->setCurrentRow(row - 1);
            return true;
        case Qt::Key_Tab: // the chosen command's name into the line
            if (QListWidgetItem *it = list_->currentItem()) {
                edit_->setText(it->data(Qt::UserRole + 1).toString());
                filter();
            }
            return true;
        case Qt::Key_G: // C-g, as in Emacs
            if (k->modifiers() & Qt::ControlModifier) {
                close_line();
                return true;
            }
            break;
        default:
            break;
        }
    }
    if (o == edit_ && e->type() == QEvent::FocusOut && isVisible() &&
        !list_->underMouse()) // a click elsewhere: as Esc
        close_line();
    return QFrame::eventFilter(o, e);
}

} // namespace hy::editor_widgets

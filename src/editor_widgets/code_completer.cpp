#include "hy/editor_widgets/code_completer.hpp"

#include <QKeyEvent>
#include <QPainter>
#include <QPointer>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QTextBlock>

namespace hy::editor_widgets {

namespace {

bool name_char(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('_');
}

QColor qc(editor::Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

constexpr int detail_role = Qt::UserRole + 1;

/// A row: the name, and dim on the right what it is (`function`, a signature).
class RowDelegate final : public QStyledItemDelegate
{
public:
    RowDelegate(QObject *parent, const editor::Look *look)
        : QStyledItemDelegate(parent)
        , look_(look)
    {}
    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &i) const override
    {
        const bool chosen = opt.state.testFlag(QStyle::State_Selected);
        p->save();
        p->fillRect(opt.rect, qc(chosen ? look_->hover : look_->panel));
        if (chosen) // a bar on the left, as in the other lists
            p->fillRect(QRect(opt.rect.left(), opt.rect.top(), 2, opt.rect.height()),
                        qc(look_->selection));
        const QRect r = opt.rect.adjusted(8, 0, -8, 0);
        p->setFont(opt.font);
        const QString detail = i.data(detail_role).toString();
        const QFontMetrics fm(opt.font);
        const int name_w = fm.horizontalAdvance(i.data().toString());
        p->setPen(qc(look_->text));
        p->drawText(r, Qt::AlignVCenter | Qt::AlignLeft, i.data().toString());
        if (!detail.isEmpty() && r.width() - name_w > 40) {
            p->setPen(qc(look_->dim));
            const QRect dr(r.left() + name_w + 16, r.top(), r.width() - name_w - 16, r.height());
            p->drawText(dr, Qt::AlignVCenter | Qt::AlignRight,
                        fm.elidedText(detail, Qt::ElideRight, dr.width()));
        }
        p->restore();
    }
    QSize sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &i) const override
    {
        const QFontMetrics fm(opt.font);
        return {fm.horizontalAdvance(i.data().toString()) + 24, fm.height() + 6};
    }

private:
    const editor::Look *look_;
};

} // namespace

// ------------------------------------------------------------------ indentation

PythonIndent::PythonIndent(QPlainTextEdit *edit)
    : QObject(edit)
    , edit_(edit)
{
    edit_->installEventFilter(this);
}

void PythonIndent::shift_lines(int by)
{
    QTextCursor c = edit_->textCursor();
    QTextDocument *doc = edit_->document();
    const QTextBlock first = doc->findBlock(std::min(c.selectionStart(), c.selectionEnd()));
    QTextBlock last = doc->findBlock(std::max(c.selectionStart(), c.selectionEnd()));
    // a selection that ends at the start of a line leaves that line alone
    if (c.hasSelection() && last != first &&
        std::max(c.selectionStart(), c.selectionEnd()) == last.position())
        last = last.previous();
    QTextCursor e(doc);
    e.beginEditBlock(); // one step of undo
    for (QTextBlock b = first; b.isValid(); b = b.next()) {
        QTextCursor at(b);
        if (by > 0) {
            if (!b.text().trimmed().isEmpty() || first == last)
                at.insertText(QString(width * by, QLatin1Char(' ')));
        } else {
            const QString t = b.text();
            int lead = 0;
            while (lead < t.size() && lead < width * -by &&
                   (t[lead] == QLatin1Char(' ') || t[lead] == QLatin1Char('	')))
                lead += t[lead] == QLatin1Char('	') ? width : 1;
            int chars = 0;
            for (int k = 0, seen = 0; k < t.size() && seen < lead; ++k, ++chars)
                seen += t[k] == QLatin1Char('	') ? width : 1;
            at.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, chars);
            at.removeSelectedText();
        }
        if (b == last)
            break;
    }
    e.endEditBlock();
    // the whole lines stay selected when there was a selection
    if (c.hasSelection()) {
        QTextCursor sel(doc);
        sel.setPosition(first.position());
        sel.setPosition(last.position() + last.length() - 1, QTextCursor::KeepAnchor);
        edit_->setTextCursor(sel);
    }
}

bool PythonIndent::eventFilter(QObject *o, QEvent *e)
{
    if (o != edit_ || e->type() != QEvent::KeyPress)
        return false;
    auto *k = static_cast<QKeyEvent *>(e);
    const auto mods = k->modifiers() & ~Qt::KeypadModifier;
    QTextCursor c = edit_->textCursor();
    if (k->key() == Qt::Key_Backtab || (k->key() == Qt::Key_Tab && mods == Qt::ShiftModifier)) {
        shift_lines(-1);
        return true;
    }
    if (k->key() == Qt::Key_Tab && mods == Qt::NoModifier) {
        if (c.hasSelection() && edit_->document()->findBlock(c.selectionStart()) !=
                                    edit_->document()->findBlock(c.selectionEnd())) {
            shift_lines(1); // several lines: they move
            return true;
        }
        // spaces up to the next indent stop
        const int col = c.positionInBlock();
        c.insertText(QString(width - col % width, QLatin1Char(' ')));
        return true;
    }
    if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) &&
        (mods == Qt::NoModifier || mods == Qt::ShiftModifier)) {
        // the indent of this line; one more after a `:` (a comment after it is allowed)
        const QString line = c.block().text();
        const QString before = line.left(c.positionInBlock());
        int lead = 0;
        while (lead < line.size() &&
               (line[lead] == QLatin1Char(' ') || line[lead] == QLatin1Char('	')))
            ++lead;
        QString indent = line.left(std::min<qsizetype>(lead, before.size()));
        QString code = before;
        if (const qsizetype hash = code.indexOf(QLatin1Char('#')); hash >= 0)
            code = code.left(hash);
        if (code.trimmed().endsWith(QLatin1Char(':')))
            indent += QString(width, QLatin1Char(' '));
        c.beginEditBlock();
        c.insertText(QStringLiteral("\n") + indent);
        c.endEditBlock();
        edit_->ensureCursorVisible();
        return true;
    }
    if (k->key() == Qt::Key_Backspace && mods == Qt::NoModifier && !c.hasSelection()) {
        // in the leading spaces: back to the indent stop before
        const QString before = c.block().text().left(c.positionInBlock());
        if (!before.isEmpty() && before.trimmed().isEmpty() &&
            !before.contains(QLatin1Char('\t'))) {
            const int col = static_cast<int>(before.size());
            const int back = col % width == 0 ? width : col % width;
            c.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, back);
            c.removeSelectedText();
            return true;
        }
    }
    return false;
}

// ------------------------------------------------------------------ completion

CodeCompleter::CodeCompleter(QPlainTextEdit *edit, PythonLsp *lsp)
    : QObject(edit)
    , edit_(edit)
    , lsp_(lsp)
    , list_(new QListWidget(edit->window()))
    , viewport_(edit->viewport())
{
    list_->setObjectName(QStringLiteral("completions"));
    list_->setFocusPolicy(Qt::NoFocus); // the keys stay with the field
    list_->setAttribute(Qt::WA_ShowWithoutActivating);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setUniformItemSizes(true);
    list_->setFont(edit_->font());
    list_->setItemDelegate(new RowDelegate(list_, &look_));
    list_->hide();
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        list_->setCurrentItem(it);
        take();
        edit_->setFocus();
    });
    timer_.setSingleShot(true);
    timer_.setInterval(90);
    connect(&timer_, &QTimer::timeout, this, &CodeCompleter::ask);
    edit_->installEventFilter(this);
    viewport_->installEventFilter(this);
    set_look(look_);
}

CodeCompleter::~CodeCompleter()
{
    delete list_.data(); // a child of the window, not of the field
}

bool CodeCompleter::open() const
{
    return list_ && list_->isVisible() && list_->count() > 0;
}

QStringList CodeCompleter::shown() const
{
    QStringList out;
    for (int i = 0; i < list_->count(); ++i)
        out << list_->item(i)->text();
    return out;
}

void CodeCompleter::set_look(const editor::Look &l)
{
    look_ = l;
    list_->setStyleSheet(QStringLiteral("QListWidget#completions { background: %1; color: %2; "
                                        "border: none; border-top: 2px solid %3; border-bottom: "
                                        "2px solid %3; outline: none; }")
                             .arg(qc(l.panel).name(), qc(l.text).name(), qc(l.rule).name()));
    list_->viewport()->update();
}

QString CodeCompleter::word_before_cursor() const
{
    const QTextCursor c = edit_->textCursor();
    const QString line = c.block().text().left(c.positionInBlock());
    qsizetype i = line.size();
    while (i > 0 && name_char(line[i - 1]))
        --i;
    return line.mid(i);
}

int CodeCompleter::word_start() const
{
    return edit_->textCursor().position() - static_cast<int>(word_before_cursor().size());
}

bool CodeCompleter::wanted_here() const
{
    const QTextCursor c = edit_->textCursor();
    const QString line = c.block().text().left(c.positionInBlock());
    bool in_single = false, in_double = false;
    for (const QChar ch : line) {
        if (ch == QLatin1Char('#') && !in_single && !in_double)
            return false;
        if (ch == QLatin1Char('\'') && !in_double)
            in_single = !in_single;
        else if (ch == QLatin1Char('"') && !in_single)
            in_double = !in_double;
    }
    if (in_single || in_double)
        return false;
    const QString before = line.left(line.size() - word_before_cursor().size()).trimmed();
    const auto ends_with_word = [&](const char *w) {
        const QString k = QString::fromLatin1(w);
        return before == k || before.endsWith(QLatin1Char(' ') + k) ||
               before.endsWith(QLatin1Char('\t') + k);
    };
    return !(ends_with_word("def") || ends_with_word("class"));
}

void CodeCompleter::ask()
{
    if (!lsp_)
        return;
    const QTextCursor c = edit_->textCursor();
    asked_at_ = word_start();
    QPointer<CodeCompleter> self(this);
    lsp_->complete(edit_->toPlainText(), c.blockNumber(), c.positionInBlock(),
                   [self](QList<CompletionItem> items) {
                       if (self)
                           self->answer(std::move(items));
                   });
}

void CodeCompleter::answer(QList<CompletionItem> items)
{
    const bool one = std::exchange(take_one_, false);
    // the cursor left the word while the server thought: the list is for another place
    if (!edit_->hasFocus() || word_start() != asked_at_) {
        hide();
        return;
    }
    if (items_at_ != asked_at_)
        list_->clear(); // another word: the row chosen for the last one means nothing here
    items_ = std::move(items);
    items_at_ = asked_at_;
    if (!refilter())
        return;
    if (one && rows_.size() == 1) { // Tab asked and there is one: it goes in
        take();
        return;
    }
    place();
}

bool CodeCompleter::refilter()
{
    const QString word = word_before_cursor();
    std::vector<int> same_case, any_case;
    for (int i = 0; i < items_.size(); ++i) {
        const CompletionItem &it = items_[i];
        const QString &text = it.insert.isEmpty() ? it.label : it.insert;
        if (text.startsWith(word))
            same_case.push_back(i);
        else if (text.startsWith(word, Qt::CaseInsensitive))
            any_case.push_back(i);
    }
    rows_ = same_case;
    rows_.insert(rows_.end(), any_case.begin(), any_case.end());
    // nothing, or only the word as it is typed: there is nothing to offer
    const auto text_of = [&](int i) {
        return items_[i].insert.isEmpty() ? items_[i].label : items_[i].insert;
    };
    if (rows_.empty() || (rows_.size() == 1 && text_of(rows_[0]) == word && !word.isEmpty())) {
        hide();
        return false;
    }
    const QString chosen = list_->currentItem() ? list_->currentItem()->text() : QString();
    list_->clear();
    for (const int i : rows_) {
        auto *row = new QListWidgetItem(items_[i].label, list_);
        row->setData(detail_role, items_[i].detail);
    }
    // the row chosen before stays chosen while it is still there; else the first
    int at = 0;
    for (int r = 0; r < list_->count(); ++r)
        if (list_->item(r)->text() == chosen)
            at = r;
    list_->setCurrentRow(at);
    if (list_->isVisible())
        place();
    return true;
}

void CodeCompleter::place()
{
    // the field may have been put into its window after the list was made
    if (list_->parentWidget() != edit_->window()) {
        list_->setParent(edit_->window());
        list_->hide();
    }
    QWidget *win = list_->parentWidget();
    const QRect cr = edit_->cursorRect();
    // under the start of the word, in the coordinates of the window
    QTextCursor at = edit_->textCursor();
    at.setPosition(word_start());
    const QRect wr = edit_->cursorRect(at);
    const QPoint below = edit_->viewport()->mapTo(win, QPoint(wr.left() - 8, cr.bottom() + 2));
    const QPoint above = edit_->viewport()->mapTo(win, QPoint(wr.left() - 8, cr.top() - 2));
    const int rows = std::min(list_->count(), 10);
    const int row_h = list_->sizeHintForRow(0) > 0 ? list_->sizeHintForRow(0) : 20;
    const int h = rows * row_h + 6;
    int w = 0;
    for (int r = 0; r < list_->count(); ++r) {
        const QFontMetrics fm(list_->font());
        const QString detail = list_->item(r)->data(detail_role).toString();
        w = std::max(w,
                     fm.horizontalAdvance(list_->item(r)->text()) +
                         (detail.isEmpty() ? 0 : std::min(fm.horizontalAdvance(detail), 260) + 16));
    }
    w = std::clamp(w + 28 + list_->verticalScrollBar()->sizeHint().width(), 160, 560);
    int x = std::clamp(below.x(), 0, std::max(0, win->width() - w));
    int y = below.y();
    if (y + h > win->height() && above.y() - h >= 0) // no room below: above the line
        y = above.y() - h;
    list_->setGeometry(x, y, w, h);
    list_->show();
    list_->raise();
    list_->scrollToItem(list_->currentItem());
    edit_->setProperty("hy_completing", true);
}

void CodeCompleter::hide()
{
    if (list_)
        list_->hide();
    edit_->setProperty("hy_completing", false);
}

void CodeCompleter::move_by(int rows)
{
    const int n = list_->count();
    if (n == 0)
        return;
    int r = list_->currentRow() + rows;
    if (rows == 1 || rows == -1)
        r = (r + n) % n; // the arrows go round
    list_->setCurrentRow(std::clamp(r, 0, n - 1));
}

bool CodeCompleter::take()
{
    if (!list_->isVisible() && !take_one_ && rows_.size() != 1)
        return false;
    const int r = list_->currentRow() < 0 ? 0 : list_->currentRow();
    if (r >= static_cast<int>(rows_.size()))
        return false;
    const CompletionItem it = items_[rows_[static_cast<std::size_t>(r)]];
    hide();
    insert(it);
    return true;
}

void CodeCompleter::insert(const CompletionItem &item)
{
    const QString text = item.insert.isEmpty() ? item.label : item.insert;
    QTextCursor c = edit_->textCursor();
    c.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor,
                   static_cast<int>(word_before_cursor().size()));
    c.insertText(text);
    edit_->setTextCursor(c);
    // the word is done: the next list is for another one
    items_.clear();
    items_at_ = -1;
    list_->clear();
}

bool CodeCompleter::eventFilter(QObject *o, QEvent *e)
{
    if (o == viewport_ && e->type() == QEvent::MouseButtonPress) {
        hide(); // the cursor goes elsewhere
        return false;
    }
    if (o != edit_)
        return false;
    if (e->type() == QEvent::FocusOut) {
        hide();
        return false;
    }
    if (e->type() != QEvent::KeyPress)
        return false;
    auto *k = static_cast<QKeyEvent *>(e);
    const bool plain = (k->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier;
    if (open()) {
        switch (k->key()) {
        case Qt::Key_Down:
            move_by(1);
            return true;
        case Qt::Key_Up:
            move_by(-1);
            return true;
        case Qt::Key_PageDown:
            move_by(9);
            return true;
        case Qt::Key_PageUp:
            move_by(-9);
            return true;
        case Qt::Key_Tab:
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (plain)
                return take(); // not also a tab or a new line
            break;
        case Qt::Key_Escape:
            hide(); // only the list
            return true;
        default:
            break;
        }
    } else if (k->key() == Qt::Key_Tab && plain && !edit_->textCursor().hasSelection()) {
        // after a name or a dot: complete (one candidate goes in, several open the list); at the
        // start of a line or after a space: an indent
        const QTextCursor c = edit_->textCursor();
        const QString line = c.block().text().left(c.positionInBlock());
        if (!word_before_cursor().isEmpty() || line.endsWith(QLatin1Char('.'))) {
            take_one_ = true;
            ask();
            return true;
        }
    }
    if (k->key() == Qt::Key_Space && k->modifiers().testFlag(Qt::ControlModifier)) {
        ask();
        return true;
    }
    // the field takes the key first; then what it typed decides
    QTimer::singleShot(0, this, [this, text = k->text(), key = k->key()] { after_key(text, key); });
    return false;
}

void CodeCompleter::after_key(const QString &text, int key)
{
    const QString word = word_before_cursor();
    if (key == Qt::Key_Backspace || key == Qt::Key_Delete) {
        if (word.isEmpty()) {
            hide();
            return;
        }
        if (word_start() == items_at_ && refilter())
            place();
        else
            hide();
        return;
    }
    if (text.isEmpty())
        return; // a modifier, an arrow without a list…
    const QChar last = text.back();
    if (last == QLatin1Char('.')) { // the next level, at once
        hide();
        items_.clear();
        items_at_ = -1;
        if (wanted_here())
            ask();
        return;
    }
    if (!name_char(last) || word.isEmpty()) { // a space, a bracket, an operator: done
        hide();
        timer_.stop();
        return;
    }
    if (!wanted_here()) {
        hide();
        return;
    }
    if (word_start() == items_at_ && !items_.isEmpty()) {
        // the same word grows: the answer we have narrows, the server is not asked again
        if (refilter())
            place();
        return;
    }
    timer_.start(); // a new word: ask after a short pause
}

} // namespace hy::editor_widgets

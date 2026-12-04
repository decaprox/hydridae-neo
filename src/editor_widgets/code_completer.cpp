#include "hy/editor_widgets/code_completer.hpp"

#include <QAbstractItemView>
#include <QKeyEvent>
#include <QPointer>
#include <QScrollBar>
#include <QTextBlock>

namespace hy::editor_widgets {

namespace {
bool name_char(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('_');
}
} // namespace

CodeCompleter::CodeCompleter(QPlainTextEdit *edit, PythonLsp *lsp)
    : QObject(edit)
    , edit_(edit)
    , lsp_(lsp)
    , completer_(new QCompleter(this))
    , model_(new QStringListModel(this))
{
    completer_->setModel(model_);
    completer_->setWidget(edit_);
    // the list is filtered here, by what is typed (QCompleter only shows it)
    completer_->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
    completer_->setCaseSensitivity(Qt::CaseInsensitive);
    completer_->setModelSorting(QCompleter::UnsortedModel);
    completer_->setMaxVisibleItems(12);
    completer_->popup()->setFont(edit_->font());
    connect(completer_, qOverload<const QString &>(&QCompleter::activated), this,
            &CodeCompleter::insert);
    timer_.setSingleShot(true);
    timer_.setInterval(150);
    connect(&timer_, &QTimer::timeout, this, &CodeCompleter::ask);
    edit_->installEventFilter(this);
    // after QCompleter's own filter on its list, so that Tab is ours (filters installed later run
    // first)
    completer_->popup()->installEventFilter(this);
}

bool CodeCompleter::wanted_here() const
{
    const QTextCursor c = edit_->textCursor();
    const QString line = c.block().text().left(c.positionInBlock());
    // a comment, or inside a string (an odd number of quotes of one kind before the cursor)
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
    // the name after `def` or `class` is being made up, not looked up
    const QString before = line.left(line.size() - word_before_cursor().size()).trimmed();
    return !(before.endsWith(QStringLiteral("def")) || before.endsWith(QStringLiteral("class")));
}

void CodeCompleter::set_look(const editor::Look &l)
{
    const auto c = [](editor::Rgba x) { return QColor(x.r, x.g, x.b).name(); };
    completer_->popup()->setStyleSheet(
        QStringLiteral("QListView { background: %1; color: %2; border: none; "
                       "border-top: 2px solid %3; border-bottom: 2px solid %3; outline: none; }"
                       "QListView::item { padding: 2px 6px; }"
                       "QListView::item:selected { background: %4; color: %2; "
                       "border-left: 2px solid %5; }")
            .arg(c(l.panel), c(l.text), c(l.rule), c(l.hover), c(l.selection)));
}

bool CodeCompleter::take_current()
{
    const QModelIndex i = completer_->popup()->currentIndex();
    if (!i.isValid())
        return take_first();
    const QString label = i.data().toString();
    completer_->popup()->hide();
    insert(label);
    return true;
}

bool CodeCompleter::take_first()
{
    QAbstractItemModel *m = completer_->completionModel();
    if (!m || m->rowCount() == 0)
        return false;
    const QString label = m->index(0, 0).data().toString();
    completer_->popup()->hide();
    insert(label);
    return true;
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

void CodeCompleter::ask()
{
    if (!lsp_)
        return;
    const QTextCursor c = edit_->textCursor();
    asked_at_ = c.position();
    // where the word being completed begins: an answer is good while the cursor is in that word
    word_start_ = asked_at_ - static_cast<int>(word_before_cursor().size());
    QPointer<CodeCompleter> self(this);
    lsp_->complete(edit_->toPlainText(), c.blockNumber(), c.positionInBlock(),
                   [self](QList<CompletionItem> items) {
                       if (self)
                           self->show(std::move(items));
                   });
}

void CodeCompleter::show(QList<CompletionItem> items)
{
    const bool first = std::exchange(take_first_, false);
    // the cursor left the word while the server thought (typed on past a space, went back):
    // the list is for another place and is dropped
    const QTextCursor c = edit_->textCursor();
    if (c.position() < asked_at_ || !edit_->hasFocus() ||
        c.position() - static_cast<int>(word_before_cursor().size()) != word_start_) {
        completer_->popup()->hide();
        return;
    }
    items_ = std::move(items);
    if (!refilter()) {
        completer_->popup()->hide();
        return;
    }
    if (first) { // Tab asked: the first candidate goes in at once
        take_first();
        return;
    }
    completer_->popup()->setCurrentIndex(completer_->completionModel()->index(0, 0));
    QRect r = edit_->cursorRect();
    r.setWidth(completer_->popup()->sizeHintForColumn(0) +
               completer_->popup()->verticalScrollBar()->sizeHint().width() + 16);
    completer_->complete(r);
}

bool CodeCompleter::refilter()
{
    // only what starts with the word typed (a server may send near matches: `max` for `mat`);
    // the same case first, any case when nothing else is there
    const QString word = word_before_cursor();
    QStringList exact, loose;
    for (const CompletionItem &it : items_) {
        const QString &text = it.insert.isEmpty() ? it.label : it.insert;
        if (text.startsWith(word))
            exact << it.label;
        else if (text.startsWith(word, Qt::CaseInsensitive))
            loose << it.label;
    }
    model_->setStringList(exact.isEmpty() ? loose : exact);
    completer_->setCompletionPrefix(QString());
    return model_->rowCount() > 0;
}

void CodeCompleter::insert(const QString &label)
{
    QString text = label;
    for (const CompletionItem &it : items_)
        if (it.label == label) {
            text = it.insert;
            break;
        }
    QTextCursor c = edit_->textCursor();
    const qsizetype typed = word_before_cursor().size();
    c.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, static_cast<int>(typed));
    c.insertText(text);
    edit_->setTextCursor(c);
}

bool CodeCompleter::eventFilter(QObject *o, QEvent *e)
{
    if (e->type() != QEvent::KeyPress)
        return false;
    auto *k = static_cast<QKeyEvent *>(e);
    // the list is open: Tab takes the first candidate, Enter the one chosen with the arrows (the
    // list does that itself), Esc closes it
    if (o == completer_->popup()) {
        if (k->key() == Qt::Key_Tab && k->modifiers() == Qt::NoModifier)
            return take_current(); // the one chosen in the list (the first unless moved)
        if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter)
            return take_current(); // not also a new line in the field
        return false;
    }
    if (o != edit_)
        return false;
    if (completer_->popup()->isVisible()) {
        switch (k->key()) {
        case Qt::Key_Tab:
            if (k->modifiers() == Qt::NoModifier)
                return take_current();
            k->ignore();
            return true;
        case Qt::Key_Enter:
        case Qt::Key_Return:
            return take_current();
        case Qt::Key_Escape:
        case Qt::Key_Backtab:
            k->ignore(); // the list takes them
            return true;
        default:
            break;
        }
    } else if (k->key() == Qt::Key_Tab && k->modifiers() == Qt::NoModifier) {
        // Tab after a name or a dot: complete with the first candidate; elsewhere it indents
        const QTextCursor c = edit_->textCursor();
        const QString line = c.block().text().left(c.positionInBlock());
        if (!word_before_cursor().isEmpty() || line.endsWith(QLatin1Char('.'))) {
            take_first_ = true;
            ask();
            return true;
        }
    }
    if (k->key() == Qt::Key_Space && k->modifiers().testFlag(Qt::ControlModifier)) {
        ask();
        return true;
    }
    // after the editor has the key: what is typed decides
    QTimer::singleShot(0, this, [this, text = k->text()] {
        if (text.isEmpty())
            return;
        const QString word = word_before_cursor();
        const bool open = completer_->popup()->isVisible();
        if (open) {               // the open list follows what is typed at once
            if (word.isEmpty()) { // a dot starts another list, anything else ends it
                completer_->popup()->hide();
            } else if (!refilter()) {
                completer_->popup()->hide();
            } else {
                completer_->popup()->setCurrentIndex(completer_->completionModel()->index(0, 0));
            }
        }
        if (!wanted_here())
            return; // a name being defined, a comment, a string: nothing to offer
        if (text == QStringLiteral("."))
            ask();
        else if (word.size() >= 2 && name_char(text.back()))
            timer_.start();
    });
    return false;
}

} // namespace hy::editor_widgets

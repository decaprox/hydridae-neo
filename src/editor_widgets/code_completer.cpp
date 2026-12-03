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
    completer_->setCompletionMode(QCompleter::PopupCompletion);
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
    QPointer<CodeCompleter> self(this);
    lsp_->complete(edit_->toPlainText(), c.blockNumber(), c.positionInBlock(),
                   [self](QList<CompletionItem> items) {
                       if (self)
                           self->show(std::move(items));
                   });
}

void CodeCompleter::show(QList<CompletionItem> items)
{
    // the cursor moved on while the server thought: the list is for another place
    if (edit_->textCursor().position() < asked_at_ || !edit_->hasFocus()) {
        completer_->popup()->hide();
        return;
    }
    items_ = std::move(items);
    QStringList labels;
    for (const CompletionItem &it : items_)
        labels << it.label;
    model_->setStringList(labels);
    if (labels.isEmpty()) {
        completer_->popup()->hide();
        return;
    }
    completer_->setCompletionPrefix(word_before_cursor());
    if (completer_->completionCount() == 0) {
        completer_->popup()->hide();
        return;
    }
    completer_->popup()->setCurrentIndex(completer_->completionModel()->index(0, 0));
    QRect r = edit_->cursorRect();
    r.setWidth(completer_->popup()->sizeHintForColumn(0) +
               completer_->popup()->verticalScrollBar()->sizeHint().width() + 16);
    completer_->complete(r);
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
    if (o != edit_ || e->type() != QEvent::KeyPress)
        return false;
    auto *k = static_cast<QKeyEvent *>(e);
    if (completer_->popup()->isVisible()) {
        switch (k->key()) {
        case Qt::Key_Enter:
        case Qt::Key_Return:
        case Qt::Key_Tab:
        case Qt::Key_Escape:
        case Qt::Key_Backtab:
            k->ignore(); // the list takes them
            return true;
        default:
            break;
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
        if (text == QStringLiteral("."))
            ask();
        else if (word.size() >= 2 && name_char(text.back()))
            timer_.start();
        else if (completer_->popup()->isVisible()) {
            if (word.isEmpty())
                completer_->popup()->hide();
            else {
                completer_->setCompletionPrefix(word);
                if (completer_->completionCount() == 0)
                    completer_->popup()->hide();
            }
        }
    });
    return false;
}

} // namespace hy::editor_widgets

// The completion list of a code field (`py` nodes): asks the language server (`PythonLsp`) after
// a `.`, after two letters of a name and on Ctrl+Space. Tab puts in the first candidate (asking
// first when the list is not open; at the start of a line or after a space it indents); the
// arrows choose in the list and Enter puts in the chosen one; Esc closes the list.
#pragma once

#include <QCompleter>
#include <QObject>
#include <QPlainTextEdit>
#include <QStringListModel>
#include <QTimer>

#include "hy/editor_core/look.hpp"
#include "hy/editor_widgets/python_lsp.hpp"

namespace hy::editor_widgets {

class CodeCompleter : public QObject
{
    Q_OBJECT
public:
    /// Attached to `edit` (owned by it).
    CodeCompleter(QPlainTextEdit *edit, PythonLsp *lsp);
    QCompleter *completer() noexcept { return completer_; }
    /// Asks now (what Ctrl+Space does).
    void ask();
    /// The list in the colours of the theme.
    void set_look(const editor::Look &look);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    QString word_before_cursor() const;
    /// The list of what starts with the word before the cursor; false when nothing does.
    bool refilter();
    void show(QList<CompletionItem> items);
    void insert(const QString &label);
    /// Puts in the first candidate of the open list (false: there is none).
    bool take_first();
    /// Puts in the entry chosen in the open list (the first when none is).
    bool take_current();
    /// Whether to offer names here unasked: not in a comment or a string, not for the name after
    /// `def` or `class`.
    bool wanted_here() const;

    QPlainTextEdit *edit_;
    PythonLsp *lsp_;
    QCompleter *completer_;
    QStringListModel *model_;
    QTimer timer_; // a pause in typing before asking
    QList<CompletionItem> items_;
    int asked_at_ = -1;       // the cursor position of the request in flight
    int word_start_ = -1;     // where the word it completes begins
    bool take_first_ = false; // Tab asked: the answer goes in, not into a list
};

} // namespace hy::editor_widgets

// The completion list of a code field (`py` nodes), as in an ordinary code editor (owner,
// 2026-12-04): the list comes as a name is typed (from its first letter; after a `.` at once; on
// Ctrl+Space), holds only what starts with the word typed and narrows as it goes on, without
// asking the server again while the word grows; a space, a bracket, an operator or a new line
// closes it, so does a name that is complete. Up and Down choose, Tab and Enter put in the one
// chosen, Esc closes the list (only the list), a click on a row puts it in. Tab with no list asks:
// one candidate goes in at once, several open the list; at the start of a line Tab indents.
// The list is a child of the window that never takes the focus: every key stays with the field.
// The language server is `PythonLsp`; nothing is offered in a comment, in a string, or for the
// name after `def` / `class`.
#pragma once

#include <QListWidget>
#include <QObject>
#include <QPlainTextEdit>
#include <QPointer>
#include <QTimer>

#include "hy/editor_core/look.hpp"
#include "hy/editor_widgets/python_lsp.hpp"

namespace hy::editor_widgets {

/// Indentation of Python as in a code editor (owner, 2026-12-04): Enter keeps the indent of the
/// line, one more after a `:`; Tab puts in four spaces, or with a selection moves its lines four
/// to the right; Shift+Tab moves the line (the selected lines) back; Backspace in the leading
/// spaces goes back to the indent before. Attached to `edit` before a `CodeCompleter` is, so that
/// the list takes its keys first.
class PythonIndent : public QObject
{
    Q_OBJECT
public:
    explicit PythonIndent(QPlainTextEdit *edit);
    static constexpr int width = 4;

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    /// Moves the lines of the selection (or the line of the cursor) by `by` indents.
    void shift_lines(int by);
    QPlainTextEdit *edit_;
};

class CodeCompleter : public QObject
{
    Q_OBJECT
public:
    /// Attached to `edit` (owned by it).
    CodeCompleter(QPlainTextEdit *edit, PythonLsp *lsp);
    ~CodeCompleter() override;
    /// The list (visible while something is offered).
    QListWidget *popup() const noexcept { return list_; }
    bool open() const;
    /// What the list shows, in order.
    QStringList shown() const;
    /// Asks now (what Ctrl+Space does).
    void ask();
    /// The list in the colours of the theme.
    void set_look(const editor::Look &look);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    QString word_before_cursor() const;
    int word_start() const;
    /// Not in a comment or a string, not for the name after `def` or `class`.
    bool wanted_here() const;
    /// After a key the field has taken: narrow, ask, or close.
    void after_key(const QString &text, int key);
    void answer(QList<CompletionItem> items);
    /// The list of what starts with the word before the cursor; false (and closed) when nothing
    /// does, or only the word itself.
    bool refilter();
    void place();
    void hide();
    void move_by(int rows);
    /// Puts in the chosen row (false: the list is closed or empty).
    bool take();
    void insert(const CompletionItem &item);

    QPlainTextEdit *edit_;
    PythonLsp *lsp_;
    QPointer<QListWidget> list_;  // a child of the window (which may go first)
    QWidget *viewport_;           // the field's, known before the field goes
    QTimer timer_;                // a short pause in typing before asking
    QList<CompletionItem> items_; // the server's answer for the word that begins at `items_at_`
    std::vector<int> rows_;       // the items in the list, by index into `items_`
    int items_at_ = -1;
    int asked_at_ = -1;     // where the word of the request in flight begins
    bool take_one_ = false; // Tab asked: a single candidate goes in at once
    editor::Look look_ = editor::Look::dark();
};

} // namespace hy::editor_widgets

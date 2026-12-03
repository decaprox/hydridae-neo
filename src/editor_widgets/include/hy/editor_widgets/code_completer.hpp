// The completion list of a code field (`py` nodes): asks the language server (`PythonLsp`) after
// a `.`, after two letters of a name and on Ctrl+Space; Enter or Tab takes the entry, Esc closes
// the list.
#pragma once

#include <QCompleter>
#include <QObject>
#include <QPlainTextEdit>
#include <QStringListModel>
#include <QTimer>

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

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    QString word_before_cursor() const;
    void show(QList<CompletionItem> items);
    void insert(const QString &label);

    QPlainTextEdit *edit_;
    PythonLsp *lsp_;
    QCompleter *completer_;
    QStringListModel *model_;
    QTimer timer_; // a pause in typing before asking
    QList<CompletionItem> items_;
    int asked_at_ = -1; // the cursor position of the request in flight
};

} // namespace hy::editor_widgets

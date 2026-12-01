// Syntax highlighting of Python code in the inspector (06-editor §9): keywords, strings, numbers,
// comments and decorators. The colours follow the application palette (light or dark).
#pragma once

#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>

namespace hy::editor_widgets {

class PythonHighlighter : public QSyntaxHighlighter
{
public:
    explicit PythonHighlighter(QTextDocument *doc, bool dark = true);
    void set_dark(bool dark);

protected:
    void highlightBlock(const QString &text) override;

private:
    void build_formats();
    bool dark_;
    QTextCharFormat keyword_, string_, number_, comment_, decorator_, builtin_;
    QRegularExpression keywords_, builtins_, number_re_, decorator_re_;
};

} // namespace hy::editor_widgets

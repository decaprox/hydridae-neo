#include "hy/editor_widgets/python_highlighter.hpp"

namespace hy::editor_widgets {

PythonHighlighter::PythonHighlighter(QTextDocument *doc, bool dark)
    : QSyntaxHighlighter(doc)
    , dark_(dark)
{
    keywords_ = QRegularExpression(QStringLiteral(
        "\\b(False|None|True|and|as|assert|async|await|break|class|continue|def|del|elif|else|"
        "except|finally|for|from|global|if|import|in|is|lambda|nonlocal|not|or|pass|raise|"
        "return|try|while|with|yield)\\b"));
    builtins_ = QRegularExpression(QStringLiteral(
        "\\b(abs|all|any|bool|dict|enumerate|float|int|len|list|map|max|min|print|range|round|"
        "set|sorted|str|sum|tuple|zip|self|bang)\\b"));
    number_re_ = QRegularExpression(
        QStringLiteral("\\b(0[xX][0-9a-fA-F]+|\\d+(\\.\\d*)?([eE][+-]?\\d+)?)\\b"));
    decorator_re_ = QRegularExpression(QStringLiteral("^\\s*@[A-Za-z_][\\w.]*"));
    build_formats();
}

void PythonHighlighter::set_dark(bool dark)
{
    dark_ = dark;
    build_formats();
    rehighlight();
}

void PythonHighlighter::build_formats()
{
    const auto fmt = [](const char *dark, const char *light, bool d, bool italic = false) {
        QTextCharFormat f;
        f.setForeground(QColor(QString::fromLatin1(d ? dark : light)));
        f.setFontItalic(italic);
        return f;
    };
    keyword_ = fmt("#c586c0", "#8a2be2", dark_);
    builtin_ = fmt("#d0d0d0", "#3a3a3a", dark_); // no teal anywhere (M12-01)
    string_ = fmt("#ce9178", "#a31515", dark_);
    number_ = fmt("#b5cea8", "#098658", dark_);
    comment_ = fmt("#6a9955", "#5a7a3a", dark_, true);
    decorator_ = fmt("#dcdcaa", "#795e26", dark_);
}

void PythonHighlighter::highlightBlock(const QString &text)
{
    // numbers, keywords and decorators first; strings and comments override what they cover
    for (auto it = number_re_.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()),
                  number_);
    }
    for (auto it = builtins_.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()),
                  builtin_);
    }
    for (auto it = keywords_.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()),
                  keyword_);
    }
    if (const auto m = decorator_re_.match(text); m.hasMatch())
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()),
                  decorator_);
    // strings (' or ", with escapes) and comments, scanned by hand so that a # inside a string is
    // text
    int i = 0;
    while (i < text.size()) {
        const QChar c = text[i];
        if (c == QLatin1Char('#')) {
            setFormat(i, static_cast<int>(text.size() - i), comment_);
            break;
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            int j = i + 1;
            while (j < text.size() && text[j] != c) {
                if (text[j] == QLatin1Char('\\'))
                    ++j;
                ++j;
            }
            const int end = std::min(static_cast<int>(text.size()), j + 1);
            setFormat(i, end - i, string_);
            i = end;
            continue;
        }
        ++i;
    }
}

} // namespace hy::editor_widgets

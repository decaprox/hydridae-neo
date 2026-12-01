#include "hy/editor_widgets/note_editor.hpp"

#include <QKeyEvent>

#include "hy/editor_widgets/widgets_draw.hpp"
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextList>

namespace hy::editor_widgets {

NoteEditor::NoteEditor(const QString &markdown, const editor::Look &look, double zoom,
                       QWidget *parent)
    : QTextEdit(parent)
    , base_px_(14 * zoom)
{
    const auto css = [](editor::Rgba c) {
        return QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.r).arg(c.g).arg(c.b).arg(c.a / 255.0);
    };
    setObjectName(QStringLiteral("noteeditor"));
    setAcceptRichText(true);
    setFrameShape(QFrame::NoFrame);
    QFont f;
    f.setPixelSize(std::max(6, static_cast<int>(base_px_)));
    document()->setDefaultFont(f);
    setFont(f);
    document()->setDocumentMargin(0);
    setStyleSheet(QStringLiteral("QTextEdit#noteeditor { background: %1; color: %2; border: 1px "
                                 "solid %3; padding: %5px %6px; selection-background-color: %3; "
                                 "selection-color: %4; }")
                      .arg(css(look.node), css(look.text), css(look.accent), css(look.bg))
                      .arg(static_cast<int>(12 * zoom))
                      .arg(static_cast<int>(14 * zoom)));
    setMarkdown(note_display_markdown(markdown));
    moveCursor(QTextCursor::End);
}

QString NoteEditor::markdown() const
{
    QString md = toMarkdown(QTextDocument::MarkdownDialectGitHub);
    while (md.endsWith(QLatin1Char('\n')))
        md.chop(1);
    return md;
}

void NoteEditor::toggle(bool bold)
{
    QTextCharFormat fmt;
    if (bold)
        fmt.setFontWeight(currentCharFormat().fontWeight() > QFont::Normal ? QFont::Normal
                                                                                 : QFont::Bold);
    else
        fmt.setFontItalic(!currentCharFormat().fontItalic());
    mergeCurrentCharFormat(fmt);
}

// "#", "##", "###" + space: a heading; "-", "*", "+" + space: a bullet list; "1." + space: a
// numbered list. The marker is removed and the block gets the structure Markdown would give it.
bool NoteEditor::markdown_shortcut()
{
    QTextCursor c = textCursor();
    if (c.hasSelection())
        return false;
    const QString before = c.block().text().left(c.positionInBlock());
    if (c.block().text() != before || c.currentList()) // only a marker alone in its block
        return false;
    static const QRegularExpression head(QStringLiteral("^#{1,3}$"));
    static const QRegularExpression bullet(QStringLiteral("^[-*+]$"));
    static const QRegularExpression number(QStringLiteral("^\\d+\\.$"));
    if (head.match(before).hasMatch()) {
        const int level = static_cast<int>(before.size());
        c.beginEditBlock();
        c.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        QTextBlockFormat bf = c.blockFormat();
        bf.setHeadingLevel(level);
        c.setBlockFormat(bf);
        QTextCharFormat cf;
        static const double scale[] = {1.0, 1.6, 1.35, 1.15};
        cf.setProperty(QTextFormat::FontPixelSize, static_cast<int>(base_px_ * scale[level]));
        cf.setFontWeight(QFont::Bold);
        c.setBlockCharFormat(cf);
        c.endEditBlock();
        setTextCursor(c);
        setCurrentCharFormat(cf);
        return true;
    }
    if (bullet.match(before).hasMatch() || number.match(before).hasMatch()) {
        c.beginEditBlock();
        c.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        c.createList(number.match(before).hasMatch() ? QTextListFormat::ListDecimal
                                                     : QTextListFormat::ListDisc);
        c.endEditBlock();
        setTextCursor(c);
        return true;
    }
    return false;
}

void NoteEditor::keyPressEvent(QKeyEvent *e)
{
    const bool ctrl = e->modifiers().testFlag(Qt::ControlModifier);
    if (e->key() == Qt::Key_Escape ||
        (ctrl && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter))) {
        Q_EMIT finished();
        return;
    }
    if (ctrl && e->key() == Qt::Key_B) {
        toggle(true);
        return;
    }
    if (ctrl && e->key() == Qt::Key_I) {
        toggle(false);
        return;
    }
    if (e->key() == Qt::Key_Space && !ctrl && markdown_shortcut())
        return;
    // Enter leaves the editor; Shift+Enter makes a new paragraph
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) &&
        !e->modifiers().testFlag(Qt::ShiftModifier)) {
        // inside a list Enter makes the next item; on an empty item (or anywhere else) it ends
        QTextCursor c = textCursor();
        if (c.currentList() && !c.block().text().isEmpty()) {
            QTextEdit::keyPressEvent(e);
            return;
        }
        Q_EMIT finished();
        return;
    }
    // Shift+Enter: a new paragraph (a heading is left behind)
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        const bool heading = textCursor().blockFormat().headingLevel() > 0;
        QKeyEvent plain(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
        QTextEdit::keyPressEvent(&plain);
        if (heading) {
            QTextCursor c = textCursor();
            QTextBlockFormat bf = c.blockFormat();
            bf.setHeadingLevel(0);
            c.setBlockFormat(bf);
            QTextCharFormat cf;
            cf.setProperty(QTextFormat::FontPixelSize, static_cast<int>(base_px_));
            cf.setFontWeight(QFont::Normal);
            c.setBlockCharFormat(cf);
            setTextCursor(c);
            setCurrentCharFormat(cf);
        }
        return;
    }
    QTextEdit::keyPressEvent(e);
}

} // namespace hy::editor_widgets

#include "hy/editor_widgets/note_editor.hpp"

#include <QAbstractTextDocumentLayout>
#include <QKeyEvent>

#include <cmath>
#include <memory>

#include <QGuiApplication>

#include "hy/editor_core/widgets_model.hpp"
#include "hy/editor_widgets/widgets_draw.hpp"
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextList>

namespace hy::editor_widgets {

NoteEditor::NoteEditor(const QString &markdown, const editor::Look &look, double zoom,
                       QWidget *parent, bool panel, const QString &tone)
    : QTextEdit(parent)
    , base_px_(note_px * zoom)
    , look_(look)
    , panel_(panel)
    , zoom_(zoom)
{
    setObjectName(QStringLiteral("noteeditor"));
    setAcceptRichText(true);
    setFrameShape(QFrame::NoFrame);
    const QFont f = note_font(base_px_);
    document()->setDefaultFont(f);
    setFont(f);
    document()->setDocumentMargin(0);
    if (panel_) {
        setPlaceholderText(QStringLiteral("Type a note…"));
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }
    style(tone);
    setMarkdown(note_display_markdown(markdown));
    setUndoRedoEnabled(false); // the sizes of the headings are not something to undo
    style_note_headings(*document(), base_px_);
    setUndoRedoEnabled(true);
    moveCursor(QTextCursor::End);
    if (panel_)
        connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged,
                this, [this] { Q_EMIT content_height_changed(); });
}

void NoteEditor::style(const QString &tone)
{
    const auto css = [](editor::Rgba c) {
        return QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.r).arg(c.g).arg(c.b).arg(c.a / 255.0);
    };
    const editor::Rgba ink = tone == QStringLiteral("weak")  ? look_.weak
                             : tone == QStringLiteral("dim") ? look_.dim
                                                             : look_.text;
    // on the panel the text is written straight on the sheet, with the insets it is drawn with: no
    // frame, no fill (the dimensions and the markers around it are the view's, M13-05)
    const int py = static_cast<int>((panel_ ? note_pad_y : 12) * zoom_);
    const int px = static_cast<int>((panel_ ? note_pad_x : 14) * zoom_);
    const QString frame = panel_ ? QStringLiteral("none")
                                 : QStringLiteral("%1px solid %2")
                                       .arg(static_cast<double>(editor::line_heavy))
                                       .arg(css(look_.frame));
    setStyleSheet(QStringLiteral("QTextEdit#noteeditor { background: %1; color: %2; border: %7; "
                                 "padding: %5px %6px; selection-background-color: %3; "
                                 "selection-color: %4; }")
                      .arg(panel_ ? QStringLiteral("transparent") : css(look_.node), css(ink),
                           css(panel_ ? look_.hover : look_.selection),
                           css(panel_ ? ink : look_.bg))
                      .arg(py)
                      .arg(px)
                      .arg(frame));
    if (panel_)
        viewport()->setAutoFillBackground(false);
}

void NoteEditor::set_tone(const QString &tone)
{
    style(tone);
}

int NoteEditor::content_height() const
{
    const int pad = static_cast<int>((panel_ ? note_pad_y : 12) * zoom_);
    return static_cast<int>(std::ceil(document()->size().height())) + 2 * pad + (panel_ ? 0 : 5);
}

QString NoteEditor::markdown() const
{
    // the writer takes text in a monospace font for code: the note is written out as if its font
    // were an ordinary one (code spans keep their own mark)
    const std::unique_ptr<QTextDocument> plain(document()->clone());
    QFont f = QGuiApplication::font();
    f.setFixedPitch(false);
    plain->setDefaultFont(f);
    QString md = plain->toMarkdown(QTextDocument::MarkdownDialectGitHub);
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
        apply_heading(c, level);
        c.endEditBlock();
        setTextCursor(c);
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

// A block is a heading of `level` (0: a paragraph): its level, the size and the weight of its text.
void NoteEditor::apply_heading(QTextCursor &c, int level)
{
    QTextBlockFormat bf = c.blockFormat();
    bf.setHeadingLevel(level);
    c.setBlockFormat(bf);
    QTextCharFormat cf;
    cf.setProperty(QTextFormat::FontPixelSize,
                   std::max(6, static_cast<int>(note_heading_px(level, base_px_))));
    cf.setFontWeight(QFont::Normal);
    // the text already in the block takes the new size too
    QTextCursor all = c;
    all.select(QTextCursor::BlockUnderCursor);
    c.setBlockCharFormat(cf);
    QTextCursor block(c.block());
    block.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    block.mergeCharFormat(cf);
    setCurrentCharFormat(cf);
}

int NoteEditor::size() const
{
    return editor::note_size_of_level(textCursor().blockFormat().headingLevel());
}

void NoteEditor::set_size(int size)
{
    QTextCursor c = textCursor();
    c.beginEditBlock();
    apply_heading(c, editor::note_level_of_size(size));
    c.endEditBlock();
    setTextCursor(c);
    setFocus();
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
    // Enter is a line break (a new paragraph; a heading is left behind, a list gets its next
    // item); Shift+Enter keeps the line inside the same paragraph. Ctrl+Enter / Esc end editing.
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !ctrl &&
        !e->modifiers().testFlag(Qt::ShiftModifier)) {
        const bool heading = textCursor().blockFormat().headingLevel() > 0;
        QTextEdit::keyPressEvent(e);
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

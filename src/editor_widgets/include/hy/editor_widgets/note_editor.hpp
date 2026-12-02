// The in-place editor of a note (06-editor §7): what is typed is what is drawn, like Typora or
// Obsidian's live preview. The document is rich text, loaded from and saved as Markdown; the
// usual shortcuts work: `# ` + space makes a heading, `- ` a list, Ctrl+B / Ctrl+I bold and italic.
// Enter is a line break; Ctrl+Enter or Escape leave the editor.
#pragma once

#include <QTextEdit>

#include "hy/editor_core/look.hpp"

namespace hy::editor_widgets {

class NoteEditor : public QTextEdit
{
    Q_OBJECT
public:
    /// `panel`: the editor of a note on the panel (M12-05): small insets that match the text drawn
    /// there, a placeholder for an empty note, and the colour of the `tone` (`text`, `weak`,
    /// `dim`).
    NoteEditor(const QString &markdown, const editor::Look &look, double zoom,
               QWidget *parent = nullptr, bool panel = false, const QString &tone = {});

    /// The document as Markdown, without the trailing blank lines.
    QString markdown() const;
    /// The size step of the paragraph the cursor is in (0..3 for S M L XL) and a new one for it:
    /// S is a paragraph, M `###`, L `##`, XL `#`.
    int size() const;
    void set_size(int size);
    /// The colour of the text follows the tone while the user writes.
    void set_tone(const QString &tone);
    /// The height the text needs, in pixels of the editor (with its insets).
    int content_height() const;

Q_SIGNALS:
    /// Ctrl+Enter or Escape: the user is done (Enter is a line break).
    void finished();
    /// The text got shorter or longer: the editor of a note on the panel grows with it.
    void content_height_changed();

protected:
    void keyPressEvent(QKeyEvent *) override;

private:
    bool markdown_shortcut(); // "# ", "- ", "1. " at the start of a block
    void apply_heading(QTextCursor &c, int level);
    void style(const QString &tone);
    double base_px_;
    editor::Look look_;
    bool panel_;
    double zoom_;
    void toggle(bool bold);
};

} // namespace hy::editor_widgets

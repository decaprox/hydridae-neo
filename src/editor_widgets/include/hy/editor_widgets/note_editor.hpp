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
    NoteEditor(const QString &markdown, const editor::Look &look, double zoom,
               QWidget *parent = nullptr);

    /// The document as Markdown, without the trailing blank lines.
    QString markdown() const;

Q_SIGNALS:
    /// Ctrl+Enter or Escape: the user is done (Enter is a line break).
    void finished();

protected:
    void keyPressEvent(QKeyEvent *) override;

private:
    bool markdown_shortcut(); // "# ", "- ", "1. " at the start of a block
    void toggle(bool bold);
    double base_px_;
};

} // namespace hy::editor_widgets

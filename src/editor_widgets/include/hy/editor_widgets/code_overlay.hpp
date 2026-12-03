// The code of a node, edited large (06 §9): a double click on the code field of the inspector
// opens it over the main window, in a frame without a title, not full screen, over a dimmed
// backdrop. A click on the backdrop or Esc folds it back into the inspector with what was typed
// (not applied); Ctrl+Enter applies.
#pragma once

#include <functional>

#include <QPlainTextEdit>
#include <QWidget>

#include "hy/editor_core/look.hpp"

namespace hy::editor_widgets {

class PythonLsp;

class CodeOverlay : public QWidget
{
    Q_OBJECT
public:
    /// Over all of `host` (a child of it, raised above its other children).
    explicit CodeOverlay(QWidget *host);
    void set_look(const editor::Look &look);
    /// Opens with `text`, the cursor at `cursor` (a position in it); Python is highlighted and
    /// completed by `lsp` when it is not null.
    void open(const QString &text, int cursor, bool python, PythonLsp *lsp);
    QPlainTextEdit *editor() const noexcept { return edit_; }
    /// The frame the editor is in (what a click outside of means "done").
    QWidget *frame() const noexcept { return frame_; }
    /// Called when it folds back: with the text and the cursor position.
    std::function<void(const QString &, int)> on_close;
    /// Called by Ctrl+Enter with the text (it stays open).
    std::function<void(const QString &)> on_apply;
    void close_back();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void place();
    QWidget *frame_;
    QPlainTextEdit *edit_ = nullptr;
    editor::Look look_ = editor::Look::dark();
};

} // namespace hy::editor_widgets

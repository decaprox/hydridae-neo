// The code of a node, edited large (06 §9): a double click on the code field of the inspector
// opens it over the main window, in a frame without a title, not full screen, over a dimmed
// backdrop. Esc applies what was typed and folds it back; a click on the backdrop folds it back
// with what was typed, not applied; Ctrl+Enter applies and stays. For Python, a column on the right
// shows the docstring of the function or class under the cursor (asked of the language server;
// owner, 2026-12-04); on a keyword, or before anything was found, a short guide to Python in
// Hydridae instead.
#pragma once

#include <functional>

#include <QPlainTextEdit>
#include <QTimer>
#include <QWidget>

class QTextBrowser;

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
    /// The docstring column (null for code that is not Python, or without a language server).
    QTextBrowser *doc_view() const noexcept { return doc_; }
    /// Asks for the docstring at the cursor now (the overlay does it 250 ms after the cursor
    /// stops).
    void ask_doc();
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
    QTextBrowser *doc_ = nullptr;
    PythonLsp *lsp_ = nullptr;
    QTimer doc_timer_;
    void show_doc(const QString &text);
    void show_guide();
    bool on_keyword() const; // the cursor is on a keyword of Python
    editor::Look look_ = editor::Look::dark();
};

} // namespace hy::editor_widgets

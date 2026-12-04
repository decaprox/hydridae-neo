// The front panel (06-editor §11; M12-04): `PanelView` shows the widgets at their panel positions
// on a sheet fitted into the view, operates them with the mouse, and in Arrange (editor only) drags
// and resizes them. It is a mode of the main window ("Patch | Panel"), a page of the central stack.
// `PanelWindow` is the same view in a window of its own (View → Detach panel, F2), for a second
// monitor. Present (F11) shows only the sheet, full screen.
#pragma once

#include <memory>

#include <QKeySequence>
#include <QShortcut>
#include <QWidget>

#include "hy/editor_core/look.hpp"
#include "hy/editor_core/panel_canvas.hpp"
#include "hy/editor_widgets/align_bar.hpp"
#include "hy/editor_widgets/note_bar.hpp"
#include "hy/editor_widgets/note_editor.hpp"
#include "hy/editor_widgets/widgets_draw.hpp"

class QLineEdit;

#include "hy/editor_widgets/plot_view.hpp"

namespace hy::editor_widgets {

class PanelView : public QWidget
{
    Q_OBJECT
public:
    PanelView(editor::Editor &editor, editor::PanelCanvas &canvas, QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    QLineEdit *number_editor() const noexcept { return number_.get(); }
    /// The editor of a note being written in place (M12-05), and the format bar over the note.
    NoteEditor *note_editor() const noexcept { return note_.get(); }
    NoteBar *note_bar() const noexcept { return bar_; }
    /// The alignment bar over a selection of two or more objects of the panel (M12-06).
    AlignBar *align_bar() const noexcept { return align_; }
    void refresh();
    /// Whether the corner of the view says which mode it is in (only in the window of its own,
    /// which has no switch; never while presenting).
    void set_mode_hint(bool on)
    {
        hint_ = on;
        update();
    }
    /// The lock key, for the words in the corner (Settings::lock_key).
    void set_lock_key(const QKeySequence &key)
    {
        lock_key_ = key;
        update();
    }
    /// Present: the sheet fills the view, no rulers, no grid, no frames.
    void set_present(bool on);
    bool presenting() const noexcept { return present_; }
    editor::PanelCanvas &canvas() noexcept { return *pc_; }
    /// What the right button offers at a point: "Remove from panel" over a widget in Arrange, and
    /// nothing else (a widget gets on the panel from the patch; nothing is created here).
    QStringList context_actions(const QPoint &pos) const;
    /// The pixels around the sheet that the rulers need (left and above).
    static constexpr float ruler_margin = 44;

protected:
    void contextMenuEvent(QContextMenuEvent *) override;
    bool event(QEvent *e) override; // a pinch over a plot
    PlotGestures plots_{this};      // zoom and pan of the plots outside Arrange (X-37)
    /// The line plot under `pos` while the panel is operated (not arranged), or null.
    const protocol::NodeView *plot_at(QPointF pos) const;
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    void open_number_editor();
    void open_note_editor();
    void close_note_editor(bool commit);
    void place_note_editor();
    void fit_notes();
    void update_bar();
    editor::Rect note_screen_rect(const protocol::NodeView &n) const;
    void draw_aids(QPainter &p);
    void update_align_bar();
    std::optional<NodeId> current_note() const;
    void fit();

    editor::Editor *ed_;
    FlashTracker flash_;
    editor::PanelCanvas *pc_;
    editor::Look look_ = editor::Look::dark();
    std::unique_ptr<QLineEdit> number_;
    std::unique_ptr<NoteEditor> note_;
    NoteBar *bar_;
    AlignBar *align_;
    bool hint_ = false;
    bool present_ = false;
    QKeySequence lock_key_{QStringLiteral("Ctrl+E")};
};

/// The panel in a window of its own. The window holds the view for as long as it lives; the main
/// window takes the view back when the panel is attached again (or the window is closed).
class PanelWindow : public QWidget
{
    Q_OBJECT
public:
    explicit PanelWindow(PanelView *view, QWidget *parent = nullptr);
    /// Gives the view back (it is no longer a child of the window).
    PanelView *release_view();
    PanelView *view() noexcept { return view_; }
    /// F11: only the sheet, full screen; Esc leaves.
    void set_present(bool on);
    bool presenting() const noexcept { return present_; }
    /// The key that locks and arranges the panel in this window (Settings::lock_key).
    void set_lock_key(const QKeySequence &key);

Q_SIGNALS:
    /// The lock key in this window: lock the panel / arrange it (the main window owns the state).
    void toggle_arrange_requested();
    /// The window was closed: the panel goes back into the main window.
    void attach_requested();

protected:
    void keyPressEvent(QKeyEvent *) override;
    void closeEvent(QCloseEvent *) override;

private:
    PanelView *view_;
    QShortcut *lock_ = nullptr;
    bool present_ = false;
};

} // namespace hy::editor_widgets

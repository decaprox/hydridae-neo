// The patch canvas widget (06-editor §5, §6): paints the snapshot of the session in the blueprint
// style and turns Qt events into `Canvas` calls. All the logic is in editor_core; this is the
// translation layer.
#pragma once

#include <set>

#include <QPixmap>

#include <memory>
#include <optional>

#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QWidget>

#include "hy/editor_core/canvas.hpp"
#include "hy/editor_core/look.hpp"
#include "hy/editor_widgets/note_editor.hpp"
#include "hy/editor_widgets/plot_view.hpp"
#include "hy/editor_widgets/widgets_draw.hpp"

namespace hy::editor_widgets {

class AlignBar;

class PatchView : public QWidget
{
    Q_OBJECT
public:
    explicit PatchView(editor::Editor &editor, QWidget *parent = nullptr);

    editor::Canvas &canvas() noexcept { return canvas_; }
    const editor::Look &look() const noexcept { return look_; }
    void set_theme(editor::Theme t);
    /// The key that locks and unlocks the canvas (Settings::lock_key); also in the corner label.
    void set_lock_key(const QKeySequence &key);
    const QKeySequence &lock_key() const noexcept { return lock_key_; }
    /// To call after the session was polled: updates the selection and repaints.
    void refresh();
    /// The box editor over the canvas, if it is open.
    QLineEdit *box_editor() const noexcept { return box_.get(); }
    /// The list of suggestions under the box editor (06 §6), and the signature line over it.
    /// The mouse position on the canvas, if the mouse is over it now.
    std::optional<editor::Vec2> mouse_over() const;
    /// Where the mouse was over the canvas last (it may be over a floating window now).
    std::optional<editor::Vec2> last_cursor() const;
    /// The alignment bar over a selection of two or more nodes (M12-06).
    AlignBar *align_bar() const noexcept { return align_bar_; }
    /// The in-place editor of a note, if one is open.
    NoteEditor *note_editor() const noexcept { return note_.get(); }
    QListWidget *box_suggestions() const noexcept { return sugg_; }
    QLabel *box_signature() const noexcept { return sig_; }
    /// What the tooltip over the canvas point `pos` would say ("" for none).
    QString tooltip_at(QPointF pos) const;
    /// The palette entry being dragged over the canvas ("ghost"): its type and position, if any.
    const QString &ghost_type() const noexcept { return ghost_type_; }
    QPointF ghost_pos() const noexcept { return ghost_pos_; }

Q_SIGNALS:
    /// A double click is about to open a subpatch: the view still shows its parent.
    void entering_subpatch();
    /// A click with the middle button on a `py` box: its code in the large editor.
    void code_requested(NodeId node);
    /// A middle click on an `esp32`: its firmware designer.
    void firmware_requested(NodeId node);

protected:
    bool event(QEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void keyReleaseEvent(QKeyEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dragMoveEvent(QDragMoveEvent *) override;
    void dragLeaveEvent(QDragLeaveEvent *) override;
    void dropEvent(QDropEvent *) override;

public:
    /// Only the states of these widgets changed (nothing else in the session): repaints their
    /// rectangles, not the whole canvas.
    void refresh_widgets(const std::set<NodeId> &ids);
    /// How many times the grid was drawn (it is cached between frames; for the tests).
    int grid_draws() const noexcept { return grid_draws_; }
    /// The field over a `number` or `textedit` while its value is typed (nullptr otherwise).
    QLineEdit *number_editor() const noexcept { return number_.get(); }

private:
    /// The line plot (chart, plot, xy) under `pos`, or null.
    const protocol::NodeView *plot_at(QPointF pos) const;
    PlotGestures plots_{this}; // zoom and pan of the plots in run mode (X-37)
    /// A press of the middle button on a `py` or a `p` box: a click (not a pan) opens it.
    std::optional<std::pair<NodeId, QPointF>> middle_;
    /// Opens a box: a `py` box's code in the large editor, a subpatch.
    void open_node(NodeId id);
    bool video_flush_armed_ = false; // a flush of held-back `video` messages is scheduled
    void open_box_editor();
    void open_note_editor();
    void open_number_editor();
    void close_number_editor();
    void close_note_editor(bool accept);
    void update_suggestions();
    void accept_suggestion();
    void update_cursor(QPointF pos);
    void close_box_editor(bool accept);
    void draw_grid(QPainter &p);
    void draw_grid_lines(QPainter &p);
    void draw_connections(QPainter &p);
    void draw_nodes(QPainter &p);
    void draw_aids(QPainter &p);
    void update_align_bar();
    void draw_gestures(QPainter &p);
    void draw_flash_timer();

    editor::Editor *ed_;
    editor::Canvas canvas_;
    editor::Look look_ = editor::Look::dark();
    QKeySequence lock_key_{QStringLiteral("Ctrl+E")};
    AlignBar *align_bar_ = nullptr;
    std::unique_ptr<QLineEdit> box_;
    std::unique_ptr<NoteEditor> note_;
    std::unique_ptr<QLineEdit> number_; // the field over a `number`/`textedit` (run mode)
    QListWidget *sugg_ = nullptr;
    QLabel *sig_ = nullptr;
    editor::BoxHint hint_;
    QPointF cursor_;
    bool cursor_seen_ = false;
    FlashTracker flash_;
    QString ghost_type_;
    QPointF ghost_pos_;
    // the background (colour and grid) of the last frame: redrawn only when what it shows changes
    QPixmap grid_cache_;
    struct GridKey
    {
        QSize size;
        qreal dpr = 0;
        float zoom = 0, ox = 0, oy = 0;
        editor::Rgba bg, grid, major;
        bool operator==(const GridKey &) const = default;
    } grid_key_;
    int grid_draws_ = 0;
    QRectF paint_clip_; // the area the frame being painted repaints
};

} // namespace hy::editor_widgets

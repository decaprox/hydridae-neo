// A floating window over the canvas (06-editor §2; M12-03): a child widget of the shell with a
// title bar (a grip to drag it, the title, a caption, and the buttons pin / close; a double click
// on it folds the window), drawn as
// a table (a heavy rule on top and at the bottom, no sides, M13-03) with a corner to resize it. It
// is a child widget, not a `QDockWidget` and not a `Qt::Tool` window: on Wayland the application
// does not control the position of such windows. It stays inside the main window, rises on a click,
// and remembers where it was (`WindowLayout` in editor.json).
#pragma once

#include <functional>

#include <QString>
#include <QWidget>

#include "hy/editor_core/look.hpp"
#include "hy/editor_core/settings.hpp"

namespace hy::editor_widgets {

class FloatingWindow : public QWidget
{
    Q_OBJECT
public:
    enum class Part { None, Title, Pin, Collapse, Close, Resize };
    /// Where the window goes when the user has not moved it: from the size of the parent and the
    /// scale of the interface.
    using DefaultRect = std::function<QRect(const QSize &parent, double scale)>;

    FloatingWindow(QString id, QString title, QWidget *parent);

    const QString &id() const noexcept { return id_; }
    void set_look(const editor::Look &look);
    void set_scale(double scale);
    /// The text right of the title: the id and name of the node, dim, monospace.
    void set_caption(const QString &caption);
    const QString &caption() const noexcept { return caption_; }
    /// The widget below the title bar; the window owns it.
    void set_content(QWidget *content);
    QWidget *content() const noexcept { return content_; }
    void set_min_size(const QSize &size);
    void set_default_rect(DefaultRect fn) { default_rect_ = std::move(fn); }
    /// Whether the window is open after `reset()` (the log window is not).
    void set_default_shown(bool shown) { default_shown_ = shown; }

    // --- state
    /// Opened by the user (the close button and View → … change it). The window is on the screen
    /// when it is shown and its host (the patch view) is up.
    bool shown() const noexcept { return shown_; }
    void set_shown(bool shown);
    void set_host_visible(bool on);
    /// Whether the window belongs to the mode the main window is in (the palette to the patch, the
    /// Widgets window to the panel); a window of the other mode is hidden, not closed.
    void set_available(bool on);
    bool available() const noexcept { return available_; }
    /// Folded to its title bar by the user (double click on the title); saved.
    bool collapsed() const noexcept { return collapsed_; }
    void set_collapsed(bool collapsed);
    /// Folded by the program for now (the inspector while nothing is selected); not saved, and
    /// the user's own fold stays as it was.
    void set_auto_folded(bool on);
    bool auto_folded() const noexcept { return auto_folded_; }
    /// On the screen as its title bar only: folded by the user or by the program.
    bool folded() const noexcept { return collapsed_ || auto_folded_; }
    /// Kept over the other floating windows.
    bool pinned() const noexcept { return pinned_; }
    void set_pinned(bool pinned);
    /// The user moved or resized it (so the default place no longer applies).
    bool placed() const noexcept { return placed_; }
    /// The rectangle when unfolded, in the coordinates of the parent (kept inside it).
    QRect normal_rect() const noexcept { return rect_; }
    /// A change of the unfolded size by the program (the palette widens for a search): keeps the
    /// window inside its parent; does not count as the user's placing.
    void resize_normal(const QSize &size);
    /// A move or resize by the user's hand (or a test): keeps the window inside its parent.
    void place(const QRect &rect);
    editor::WindowLayout layout() const;
    void apply_layout(const editor::WindowLayout &layout);
    /// The default place, open, unfolded, not pinned.
    void reset();
    /// To call when the parent changed its size.
    void fit_to_parent();
    /// The parent has a real size now (its first resize): from here on the window is kept inside.
    /// Before that a saved place is taken as it is, not squeezed into a parent not yet laid out.
    void host_resized();

    // --- geometry of the parts, for the painting and the tests
    int title_height() const;
    QRect part_rect(Part part) const;
    Part part_at(const QPoint &p) const;

Q_SIGNALS:
    /// The user changed something worth saving: a move, a resize, a fold, a pin, open or close.
    void changed();
    /// A press inside: the shell brings the window to the top.
    void raise_requested();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    int px(int v) const { return static_cast<int>(v * scale_ + 0.5); }
    QRect clamped(QRect r, bool folded) const;
    void apply_geometry();
    void apply_fold(); // after `folded()` changed
    void update_visibility();
    void layout_content();
    void set_hover(Part part);

    QString id_, title_, caption_;
    editor::Look look_ = editor::Look::dark();
    double scale_ = 1;
    QWidget *content_ = nullptr;
    QSize min_size_{140, 60};
    DefaultRect default_rect_;
    QRect rect_; // unfolded, kept inside the parent
    QRect want_; // where the user put it; a parent too small for it does not change it
    bool default_shown_ = true;
    bool sized_ = false; // the parent has had its first real resize
    bool available_ = true;
    bool shown_ = true, host_ = false, collapsed_ = false, pinned_ = false, placed_ = false;
    bool auto_folded_ = false;
    // a drag or a resize in progress
    enum class Drag { None, Move, Resize } drag_ = Drag::None;
    QPoint drag_from_;
    QRect drag_rect_;
    Part hover_ = Part::None;
};

} // namespace hy::editor_widgets

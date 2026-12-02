// The front panel window (06-editor §11): widgets at their panel positions, operated with the
// mouse; Arrange (editor only) drags, resizes, adds and removes them; Present (F11) shows only the
// panel, full screen. A top-level window of its own, it can sit on a second monitor.
#pragma once

#include <memory>

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QWidget>

#include "hy/editor_core/look.hpp"
#include "hy/editor_core/panel_canvas.hpp"
#include "hy/editor_widgets/widgets_draw.hpp"

namespace hy::editor_widgets {

class PanelView : public QWidget
{
    Q_OBJECT
public:
    PanelView(editor::Editor &editor, editor::PanelCanvas &canvas, QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    QLineEdit *number_editor() const noexcept { return number_.get(); }
    void refresh();
    /// Whether the corner of the view says which mode it is in (not while presenting).
    void set_mode_hint(bool on)
    {
        hint_ = on;
        update();
    }

protected:
    void contextMenuEvent(QContextMenuEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;

private:
    void open_number_editor();

    editor::Editor *ed_;
    FlashTracker flash_;
    editor::PanelCanvas *pc_;
    editor::Look look_ = editor::Look::dark();
    std::unique_ptr<QLineEdit> number_;
    bool hint_ = true;
};

class PanelWindow : public QWidget
{
    Q_OBJECT
public:
    PanelWindow(editor::Editor &editor, QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    /// To call after the session was polled.
    void refresh();
    /// F11: only the panel, full screen; Esc leaves.
    void set_present(bool on);
    bool presenting() const noexcept { return present_; }

    editor::PanelCanvas &canvas() noexcept { return canvas_; }
    PanelView *view() noexcept { return view_; }
    QCheckBox *arrange_box() noexcept { return arrange_; }
    QListWidget *widget_list() noexcept { return list_; }
    QComboBox *kind_box() noexcept { return kinds_; }
    QPushButton *new_button() noexcept { return new_; }
    QPushButton *toggle_button() noexcept { return toggle_; }
    QWidget *controls() noexcept { return controls_; }
    /// Ctrl+E: lock the panel / arrange it (the editor's own lock, for the panel).
    void toggle_arrange();

protected:
    void keyPressEvent(QKeyEvent *) override;

private:
    editor::Editor *ed_;
    editor::PanelCanvas canvas_;
    PanelView *view_;
    QWidget *controls_;
    QCheckBox *arrange_;
    QListWidget *list_;
    QComboBox *kinds_;
    QPushButton *new_, *toggle_;
    bool present_ = false;
    std::size_t listed_ = 0;
};

} // namespace hy::editor_widgets

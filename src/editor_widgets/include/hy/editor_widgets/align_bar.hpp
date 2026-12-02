// The alignment bar (06-editor §6; M12-06; D6 of the mock-up): 200 x 28 px over a selection of two
// or more objects (under it when there is no room above): align left / centre / right, top / middle
// / bottom, and distribute horizontally / vertically (from three objects).
#pragma once

#include <QWidget>

#include "hy/editor_core/layout_tools.hpp"
#include "hy/editor_core/look.hpp"

namespace hy::editor_widgets {

class AlignBar : public QWidget
{
    Q_OBJECT
public:
    explicit AlignBar(QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    /// Distribution needs three objects: with two the two buttons are off.
    void set_distribute_enabled(bool enabled);
    bool distribute_enabled() const noexcept { return distribute_enabled_; }
    static QSize bar_size() { return {200, 28}; }
    /// The eight buttons in order: left, centre, right, top, middle, bottom, distribute H, V.
    static constexpr int button_count = 8;
    QRect button_rect(int index) const;

Q_SIGNALS:
    void align_requested(hy::editor::Align how);
    void distribute_requested(hy::editor::Distribute how);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override;

private:
    int button_at(const QPoint &p) const;
    bool enabled_at(int index) const { return index < 6 || distribute_enabled_; }
    editor::Look look_ = editor::Look::dark();
    bool distribute_enabled_ = true;
    int hover_ = -1;
};

} // namespace hy::editor_widgets

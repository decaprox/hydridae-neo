// The format bar of a note on the panel (06-editor §11; M12-05; D8 of the mock-up): 236 x 28 px
// over the note (under it, when there is no room above). The size of the current paragraph S M L XL
// (a paragraph, `###`, `##`, `#`), the tone of the note by three dots (`@tone` text, weak, dim),
// and the bin that deletes the node.
#pragma once

#include <QString>
#include <QWidget>

#include "hy/editor_core/look.hpp"

namespace hy::editor_widgets {

class NoteBar : public QWidget
{
    Q_OBJECT
public:
    explicit NoteBar(QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    /// The size step shown as the current one (0..3; -1: none) and the tone of the note.
    void set_state(int size, const QString &tone);
    /// The size step shown as the current one (not `size()`, which is the widget's own).
    int current_size() const noexcept { return size_; }
    QString tone() const { return tone_; }
    static QSize bar_size() { return {236, 28}; }
    /// Where the parts are, in the coordinates of the bar.
    QRect size_rect(int step) const;
    QRect tone_rect(int index) const; // 0 text, 1 weak, 2 dim
    QRect bin_rect() const;

Q_SIGNALS:
    void size_chosen(int step);
    void tone_chosen(const QString &tone);
    void delete_requested();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;

private:
    editor::Look look_ = editor::Look::dark();
    int size_ = 0;
    QString tone_ = QStringLiteral("text");
};

} // namespace hy::editor_widgets

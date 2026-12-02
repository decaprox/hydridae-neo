// The "Widgets" window of the panel mode (06-editor §11; M12-04): the widgets of the patch, each
// with its icon, its text, its `@label` and the flag On panel, and below them "Go to patch" and
// "Note". A widget gets on the panel only from the patch: with this flag, with the flag in the
// inspector, never from the panel itself (the notes of the panel come with M12-05).
#pragma once

#include <optional>
#include <vector>

#include <QCheckBox>
#include <QPushButton>
#include <QStringList>
#include <QWidget>

#include "hy/editor_core/look.hpp"
#include "hy/editor_core/panel_canvas.hpp"

class QVBoxLayout;

namespace hy::editor_widgets {

class WidgetsList : public QWidget
{
    Q_OBJECT
public:
    explicit WidgetsList(QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    /// The rows of the patch's widgets; the list is rebuilt only when they changed.
    void set_rows(std::vector<editor::WidgetRow> rows);
    /// The widget selected on the panel (its row has the hover fill and a stripe at the left).
    void set_selected(std::optional<NodeId> id);
    /// The flags work for a client with the edit lock.
    void set_editable(bool editable);
    void set_note_enabled(bool enabled);

    std::size_t row_count() const noexcept { return rows_.size(); }
    QStringList row_texts() const;
    QCheckBox *checkbox(NodeId id) const;
    QPushButton *go_button() noexcept { return go_; }
    QPushButton *note_button() noexcept { return note_; }
    QWidget *row_widget(NodeId id) const;

Q_SIGNALS:
    void on_panel_toggled(NodeId id, bool on);
    void row_clicked(NodeId id);
    void go_to_patch();
    void note_requested();

private:
    void rebuild();

    editor::Look look_ = editor::Look::dark();
    std::vector<editor::WidgetRow> rows_;
    std::optional<NodeId> selected_;
    bool editable_ = false;
    QWidget *list_ = nullptr;
    QVBoxLayout *list_layout_ = nullptr;
    QPushButton *go_, *note_;
    struct RowRef
    {
        NodeId id;
        QWidget *widget;
        QCheckBox *box;
    };
    std::vector<RowRef> refs_;
};

} // namespace hy::editor_widgets

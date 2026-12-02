// The inspector (06-editor §9; M12-03): the selected node (text, @label, panel, the inlets with
// "send" fields and the outlets with live values in the colour of their type, status, code), a list
// of several nodes, the selected connection (fan-out order), or — when nothing is selected — the
// document. Compact: 12 px text, fields and rows 24 px, sections told by dim capitals.
#pragma once

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QWidget>

#include "hy/editor_core/editor.hpp"
#include "hy/editor_core/look.hpp"

class QVBoxLayout;

namespace hy::editor_widgets {

class InspectorView : public QWidget
{
    Q_OBJECT
public:
    explicit InspectorView(editor::Editor &editor, QWidget *parent = nullptr);

    void set_look(const editor::Look &look);
    /// What the title bar of the window shows after its name: "#5 knob" for one node, "3 nodes",
    /// "connection", or "no node selected".
    QString caption() const noexcept { return caption_; }
    /// A node, several nodes or a connection is selected; else the window may fold itself.
    bool has_target() const noexcept { return has_target_; }
    /// Rebuilds the parts that depend on the selection and refreshes the live values. Cheap when
    /// nothing changed.
    void refresh();
    /// The outlets whose values are shown (the session subscribes to them).
    std::vector<PortRef> watched() const;

    QLineEdit *text_edit() const noexcept { return text_; }
    QPlainTextEdit *code_edit() const noexcept { return code_; }
    QCheckBox *on_panel_box() const noexcept { return on_panel_; }
    QPushButton *apply_button() const noexcept { return apply_; }
    QPushButton *revert_button() const noexcept { return revert_; }
    QLabel *summary() const noexcept { return summary_; }
    /// The "send" field of inlet `i` (nullptr when there is none).
    QLineEdit *send_field(std::size_t i) const;
    /// The live value text of outlet `i`.
    QString outlet_value(std::size_t i) const;
    QPushButton *earlier_button() const noexcept { return earlier_; }
    QPushButton *later_button() const noexcept { return later_; }

private:
    void rebuild();
    void build();
    void apply_text();
    void apply_code();

    editor::Editor *ed_;
    editor::Look look_ = editor::Look::dark();
    QString caption_ = QStringLiteral("no node selected");
    bool has_target_ = false;
    QVBoxLayout *root_;
    QWidget *body_ = nullptr;
    QLabel *summary_ = nullptr;
    QLineEdit *text_ = nullptr;
    QCheckBox *on_panel_ = nullptr;
    QPlainTextEdit *code_ = nullptr;
    QPushButton *apply_ = nullptr, *revert_ = nullptr, *earlier_ = nullptr, *later_ = nullptr;
    std::vector<QLineEdit *> sends_;
    std::vector<QLabel *> values_;
    std::vector<PortRef> watched_;
    // what the rebuilt body was made for
    std::set<NodeId> shown_selection_;
    std::optional<std::pair<PortRef, PortRef>> shown_connection_;
    std::string shown_text_;
    std::size_t shown_ports_ = 0;
    std::string shown_code_;
    bool shown_on_panel_ = false;
};

} // namespace hy::editor_widgets

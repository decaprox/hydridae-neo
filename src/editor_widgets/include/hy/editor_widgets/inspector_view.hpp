// The inspector (06-editor §9; M12-03): the selected node (text, @label, panel, the inlets with
// "send" fields and the outlets with live values in the colour of their type, status, code), a list
// of several nodes, the selected connection (fan-out order), or — when nothing is selected — the
// document. Compact: 12 px text, fields and rows 24 px, sections told by dim capitals.
#pragma once

#include <array>
#include <map>
#include <optional>

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QWidget>

#include "hy/editor_core/editor.hpp"
#include "hy/editor_core/look.hpp"

class QVBoxLayout;

namespace hy::editor_widgets {
class PythonLsp;
}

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
    // a note has no ports: its text, its tone and its place on the panel (M12-05)
    QPlainTextEdit *note_text_edit() const noexcept { return note_text_; }
    QComboBox *tone_box() const noexcept { return tone_; }
    /// The fields x, y, w, h of the place on the panel (0..3), in the panel mode for a node that is
    /// on the panel; nullptr elsewhere. "Show node in patch" leaves the panel for the node.
    QLineEdit *panel_field(int i) const
    {
        return i >= 0 && i < 4 ? panel_fields_[static_cast<std::size_t>(i)] : nullptr;
    }
    QPushButton *show_in_patch_button() const noexcept { return show_in_patch_; }
    void set_panel_mode(bool on);
    QPushButton *earlier_button() const noexcept { return earlier_; }
    /// The field of argument `i` in the arguments section (nullptr when there is none). Where the
    /// type offers choices it is the line edit of a combo box (`parentWidget()`).
    QLineEdit *arg_field(std::size_t i) const;
    /// The field of attribute `name` in the attributes section (nullptr when it has none).
    QLineEdit *attr_field(const std::string &name) const;
    /// The row that adds an attribute: its name and its value (Enter in either adds it).
    QLineEdit *new_attr_name() const noexcept { return new_attr_name_; }
    QLineEdit *new_attr_value() const noexcept { return new_attr_value_; }
    QPushButton *later_button() const noexcept { return later_; }
    /// The buttons beside the path of a `csv.read` node: choose its file on either machine, read it
    /// again (X-48).
    QPushButton *choose_file_button() const noexcept { return choose_file_; }
    QPushButton *read_again_button() const noexcept { return read_again_; }

    /// The language server that completes the code of `py` nodes (null: none).
    void set_lsp(PythonLsp *lsp) { lsp_ = lsp; }

Q_SIGNALS:
    /// "Show node in patch": the panel mode ends and the patch centres on the node.
    void show_in_patch(NodeId id);
    /// A double click on the code field: edit it large (`CodeOverlay`).
    void expand_code();
    /// "Firmware…" of an `esp32` node.
    void open_firmware(NodeId id);
    /// Esc: the focus goes back to the canvas.
    void left();

protected:
    void keyPressEvent(QKeyEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void rebuild();
    void apply_note_text();
    void apply_panel_fields();
    void build();
    void apply_text();
    void apply_code();
    void apply_attr(const std::string &name, const std::string &text);
    /// The "send" field of an inlet: its value; for an inlet that stands for an argument, written
    /// into the box text too (X-36).
    void send_inlet(NodeId id, std::size_t inlet, const QString &text);
    void apply_arg(NodeId id, std::size_t index, const QString &text);
    std::vector<ParamChoices> choices_of(const std::string &type) const;
    void add_attr();
    /// A field with the file buttons of a `csv.read` node after it: choose, read again (X-48).
    QWidget *with_file_buttons(QWidget *parent, QWidget *field, NodeId id, bool edit,
                               bool writes = false);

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
    QPlainTextEdit *note_text_ = nullptr;
    QComboBox *tone_ = nullptr;
    QPushButton *choose_file_ = nullptr;
    QPushButton *read_again_ = nullptr;
    std::array<QLineEdit *, 4> panel_fields_{};
    QPushButton *show_in_patch_ = nullptr;
    bool panel_mode_ = false;
    std::optional<std::array<float, 4>> shown_place_; // x y w h of the panel place being shown
    QPushButton *apply_ = nullptr, *revert_ = nullptr, *earlier_ = nullptr, *later_ = nullptr;
    std::vector<std::pair<std::string, QLineEdit *>> attr_fields_;
    QLineEdit *new_attr_name_ = nullptr, *new_attr_value_ = nullptr;
    std::vector<QLineEdit *> arg_fields_;
    std::map<std::string, Value> shown_attrs_;
    std::vector<Value> shown_args_;
    std::vector<ParamChoices> shown_choices_;
    std::string asked_type_; // the type whose choices were last asked for
    PythonLsp *lsp_ = nullptr;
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
    bool shown_free_ = false; // the fields were made editable
};

} // namespace hy::editor_widgets

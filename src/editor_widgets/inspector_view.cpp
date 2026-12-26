#include "hy/editor_widgets/inspector_view.hpp"

#include <cmath>
#include <functional>

#include <QCheckBox>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPainter>
#include <QStandardItemModel>
#include <QVBoxLayout>

#include "hy/editor_core/geometry.hpp"
#include "hy/editor_core/inspector_model.hpp"
#include "hy/editor_core/panel_canvas.hpp"
#include "hy/editor_core/widgets_model.hpp"
#include "hy/editor_widgets/code_completer.hpp"
#include "hy/editor_widgets/file_tools.hpp"
#include "hy/editor_widgets/python_highlighter.hpp"
#include "hy/esp32/board.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;
using protocol::NodeView;

namespace {
/// A widget made after its parent was shown starts hidden and is shown with the rest; not the
/// windows among the children (the hidden popup of a combo box or a completer, which would take
/// the mouse and the keys of the whole application) nor what was hidden on purpose.
bool shows_with_parent(const QWidget *w, const QWidget *root)
{
    return !w->isWindow() && w->window() == root->window() &&
           !(w->isHidden() && w->testAttribute(Qt::WA_WState_ExplicitShowHide));
}

QString q(const std::string &s)
{
    return QString::fromStdString(s);
}

/// x y w h of the place of a node on the panel, if it is there.
std::optional<std::array<float, 4>> place_of(const NodeView &n)
{
    if (!n.panel)
        return std::nullopt;
    return std::array<float, 4>{n.panel->pos[0], n.panel->pos[1], n.panel->size[0],
                                n.panel->size[1]};
}

/// A plain-text field that says "done" when it loses the focus or gets Ctrl+Enter.
class CommitEdit : public QPlainTextEdit
{
public:
    using QPlainTextEdit::QPlainTextEdit;
    std::function<void()> on_commit;

protected:
    void focusOutEvent(QFocusEvent *e) override
    {
        QPlainTextEdit::focusOutEvent(e);
        if (on_commit)
            on_commit();
    }
    void keyPressEvent(QKeyEvent *e) override
    {
        if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) &&
            e->modifiers().testFlag(Qt::ControlModifier)) {
            if (on_commit)
                on_commit();
            return;
        }
        QPlainTextEdit::keyPressEvent(e);
    }
};

/// A field of one value (the box text, an argument, an attribute): Enter applies what it says,
/// Esc puts back what was there, and so does leaving it without Enter.
class ValueField : public QLineEdit
{
public:
    ValueField(const QString &shown, QWidget *parent)
        : QLineEdit(shown, parent)
        , shown_(shown)
    {}
    std::function<void(const QString &)> on_commit;
    void commit()
    {
        if (on_commit && text() != shown_)
            on_commit(text());
    }

protected:
    void keyPressEvent(QKeyEvent *e) override
    {
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
            commit();
            return;
        }
        if (e->key() == Qt::Key_Escape) { // back to what was there, and on to the canvas
            setText(shown_);
            e->ignore();
            return;
        }
        QLineEdit::keyPressEvent(e);
    }
    void focusOutEvent(QFocusEvent *e) override
    {
        // a popup of its own combo box takes the focus for a moment: that is not leaving it
        if (e->reason() != Qt::PopupFocusReason)
            setText(shown_);
        QLineEdit::focusOutEvent(e);
    }

private:
    QString shown_;
};

/// How a choice goes into a field: a value with spaces as a string in quotes.
QString choice_text(const std::string &v)
{
    if (v.find_first_of(" \t\"") != std::string::npos)
        return QStringLiteral("\"%1\"").arg(QString::fromStdString(v));
    return QString::fromStdString(v);
}

QColor qc(editor::Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

QString css_color(editor::Rgba c)
{
    return QStringLiteral("#%1%2%3")
        .arg(c.r, 2, 16, QLatin1Char('0'))
        .arg(c.g, 2, 16, QLatin1Char('0'))
        .arg(c.b, 2, 16, QLatin1Char('0'));
}

/// The sign of a port on its block: a small rectangle in the colour of its type; a hot inlet and
/// an outlet are filled, a cold inlet is an outline (as on the canvas).
class PortGlyph : public QWidget
{
public:
    PortGlyph(QColor ink, bool filled, QWidget *parent)
        : QWidget(parent)
        , ink_(ink)
        , filled_(filled)
    {
        setFixedSize(14, 24);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const QRect r(0, height() / 2 - 3, 12, 6);
        if (filled_) {
            p.fillRect(r, ink_);
        } else {
            p.setPen(QPen(ink_, 1));
            p.drawRect(r.adjusted(0, 0, -1, -1));
        }
    }

private:
    QColor ink_;
    bool filled_;
};

/// The font of a field that holds a value or the name of an object (editor-style §4.12.3).
QFont value_font()
{
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPixelSize(12);
    return f;
}

/// A dim capital caption of a section: TEXT, @LABEL, PANEL, INLETS, OUTLETS (10 px).
QLabel *section(QWidget *parent, const QString &text)
{
    auto *l = new QLabel(text.toUpper(), parent);
    l->setObjectName(QStringLiteral("section"));
    return l;
}

QLabel *mono(QWidget *parent, const QString &text, int px = 12, bool bold = false)
{
    auto *l = new QLabel(text, parent);
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPixelSize(px);
    f.setBold(bold);
    l->setFont(f);
    return l;
}
} // namespace

InspectorView::InspectorView(Editor &editor, QWidget *parent)
    : QWidget(parent)
    , ed_(&editor)
    , root_(new QVBoxLayout(this))
{
    root_->setContentsMargins(10, 8, 10, 10);
    setMinimumWidth(200);
    rebuild();
}

void InspectorView::set_look(const Look &look)
{
    look_ = look;
    rebuild();
}

void InspectorView::set_panel_mode(bool on)
{
    if (panel_mode_ == on)
        return;
    panel_mode_ = on;
    rebuild();
}

std::vector<PortRef> InspectorView::watched() const
{
    return watched_;
}

QLineEdit *InspectorView::send_field(std::size_t i) const
{
    return i < sends_.size() ? sends_[i] : nullptr;
}

QString InspectorView::outlet_value(std::size_t i) const
{
    return i < values_.size() ? values_[i]->text() : QString();
}

void InspectorView::refresh()
{
    const auto &snap = ed_->session().snapshot;
    const NodeView *n = ed_->selection.size() == 1 ? snap.node(*ed_->selection.begin()) : nullptr;
    const bool same = shown_selection_ == ed_->selection &&
                      shown_connection_ == ed_->selected_connection && shown_free_ == ed_->free() &&
                      (!n || (shown_text_ == n->text &&
                              shown_ports_ == n->ports.inlets.size() + n->ports.outlets.size() &&
                              shown_on_panel_ == n->panel.has_value() &&
                              shown_place_ == place_of(*n) && shown_attrs_ == n->attrs &&
                              shown_args_ == n->args && shown_choices_ == choices_of(n->ty) &&
                              shown_code_ == (has_code(n->ty) ? code_text(*n) : std::string())));
    // the text field keeps what the user typed while the node did not change
    if (!same)
        rebuild();
    else if (n) {
        for (std::size_t i = 0; i < values_.size(); ++i) {
            const auto it =
                ed_->session().values.find(PortRef{n->id, static_cast<std::uint16_t>(i)});
            values_[i]->setText(it == ed_->session().values.end() ? QStringLiteral("—")
                                                                  : q(to_string(it->second)));
        }
    }
    if (summary_ && !n && !ed_->selected_connection) {
        const auto &doc = snap.doc;
        summary_->setText(QStringLiteral("%1\n%2 nodes, %3 connections")
                              .arg(doc.path ? q(*doc.path) : QStringLiteral("untitled"))
                              .arg(snap.nodes.size())
                              .arg(snap.connections.size()));
    }
}

void InspectorView::rebuild()
{
    build();
    // widgets made after their parent was shown start hidden: show the finished body
    body_->show();
    for (QWidget *w : body_->findChildren<QWidget *>())
        if (shows_with_parent(w, body_))
            w->show();
}

void InspectorView::build()
{
    if (body_) {
        root_->removeWidget(body_);
        body_->setParent(nullptr); // a handler of one of its widgets may be running: delete later
        body_->deleteLater();
    }
    body_ = new QWidget(this);
    auto *lay = new QVBoxLayout(body_);
    lay->setContentsMargins(0, 0, 0, 0);
    root_->addWidget(body_);
    text_ = nullptr;
    code_ = nullptr;
    note_text_ = nullptr;
    tone_ = nullptr;
    choose_file_ = read_again_ = nullptr;
    panel_fields_ = {};
    show_in_patch_ = nullptr;
    shown_place_.reset();
    apply_ = revert_ = earlier_ = later_ = nullptr;
    summary_ = nullptr;
    attr_fields_.clear();
    arg_fields_.clear();
    new_attr_name_ = new_attr_value_ = nullptr;
    shown_attrs_.clear();
    sends_.clear();
    values_.clear();
    watched_.clear();

    const auto &snap = ed_->session().snapshot;
    const bool new_selection = shown_selection_ != ed_->selection;
    shown_selection_ = ed_->selection;
    shown_connection_ = ed_->selected_connection;
    shown_text_.clear();
    shown_ports_ = 0;
    shown_code_.clear();
    const bool edit = ed_->free();
    shown_free_ = edit;

    caption_ = QStringLiteral("no node selected");
    has_target_ = false;

    if (ed_->selected_connection) {
        has_target_ = true;
        caption_ = QStringLiteral("connection");
        const auto [from, to] = *ed_->selected_connection;
        lay->addWidget(section(body_, QStringLiteral("connection")));
        // the ends by their names: the inspector shows no node numbers (editor-style §4.6)
        const auto end = [&snap](const PortRef &ref) {
            const NodeView *m = snap.node(ref.node);
            return QStringLiteral("%1:%2").arg(m ? q(m->ty) : QStringLiteral("?")).arg(ref.port);
        };
        lay->addWidget(mono(body_, end(from) + QStringLiteral(" → ") + end(to)));
        earlier_ = new QPushButton(QStringLiteral("earlier"), body_);
        later_ = new QPushButton(QStringLiteral("later"), body_);
        auto *del = new QPushButton(QStringLiteral("Delete connection"), body_);
        for (auto *b : {earlier_, later_, del}) {
            b->setEnabled(edit);
            b->setFixedHeight(24);
        }
        lay->addWidget(earlier_);
        lay->addWidget(later_);
        lay->addWidget(del);
        // the fan-out position of this connection among its outlet's connections
        std::size_t total = 0, current = 0;
        for (const Connection &c : snap.connections) {
            if (c.from != from)
                continue;
            if (c.to == to)
                current = total;
            ++total;
        }
        connect(earlier_, &QPushButton::clicked, this, [this, from, to, current, total] {
            ed_->session().req(protocol::req::Reorder{
                from, to, static_cast<std::uint32_t>(reorder_index(current, total, false))});
        });
        connect(later_, &QPushButton::clicked, this, [this, from, to, current, total] {
            ed_->session().req(protocol::req::Reorder{
                from, to, static_cast<std::uint32_t>(reorder_index(current, total, true))});
        });
        connect(del, &QPushButton::clicked, this, [this] { ed_->delete_selection(); });
        lay->addStretch();
        return;
    }

    const NodeView *n = ed_->selection.size() == 1 ? snap.node(*ed_->selection.begin()) : nullptr;
    if (ed_->selection.size() >= 2) {
        // several nodes: how many, and which
        has_target_ = true;
        caption_ = QStringLiteral("%1 nodes").arg(ed_->selection.size());
        lay->addWidget(
            mono(body_, QStringLiteral("%1 nodes").arg(ed_->selection.size()), 14, true));
        int shown = 0;
        for (const NodeId id : ed_->selection) {
            if (++shown > 24) {
                lay->addWidget(mono(body_, QStringLiteral("…")));
                break;
            }
            const NodeView *m = snap.node(id);
            auto *row = mono(body_, m ? q(m->text.empty() ? m->ty : m->text) : QString());
            row->setObjectName(QStringLiteral("weak"));
            lay->addWidget(row);
        }
        lay->addStretch();
        return;
    }
    if (!n) {
        summary_ = new QLabel(body_);
        summary_->setWordWrap(true);
        lay->addWidget(summary_);
        lay->addStretch();
        refresh();
        return;
    }

    has_target_ = true;
    caption_ = q(n->ty);
    // what its ports and devices can be now (X-30), asked again for every new selection and once
    // for a node that came after its selection (a new one); the answer rebuilds this
    if (new_selection || (!ed_->session().choices.contains(n->ty) && asked_type_ != n->ty)) {
        asked_type_ = n->ty;
        ed_->session().ask_choices(n->ty);
    }
    shown_text_ = n->text;
    shown_ports_ = n->ports.inlets.size() + n->ports.outlets.size();
    const NodeDoc *d = ed_->session().doc_for(n->ty);
    // the type, its category as a chip, and what it does
    auto *head = new QWidget(body_);
    auto *hl = new QHBoxLayout(head);
    hl->setContentsMargins(0, 0, 0, 0);
    hl->setSpacing(8);
    hl->addWidget(mono(head, q(n->ty), 15, true));
    if (d && !d->category.empty()) {
        auto *chip = new QLabel(q(d->category), head);
        chip->setObjectName(QStringLiteral("chip"));
        hl->addWidget(chip);
    }
    hl->addStretch();
    lay->addWidget(head);
    if (d && !d->description.empty()) {
        auto *doc = new QLabel(q(d->description), body_);
        doc->setWordWrap(true);
        doc->setObjectName(QStringLiteral("weak"));
        lay->addWidget(doc);
    }
    lay->addWidget(section(body_, QStringLiteral("text")));
    const bool is_note = n->widget && *n->widget == "note";
    if (is_note) {
        // a note: the Markdown in a small box (done on Ctrl+Enter or when it loses the focus), the
        // tone, and the place on the panel; it has no ports
        auto *box = new CommitEdit(q(note_markdown(*n)), body_);
        box->setFont(value_font());
        box->setFixedHeight(56);
        box->setEnabled(edit);
        box->on_commit = [this] { apply_note_text(); };
        note_text_ = box;
        lay->addWidget(note_text_);
        lay->addWidget(section(body_, QStringLiteral("@tone")));
        tone_ = new QComboBox(body_);
        tone_->addItems({QStringLiteral("text"), QStringLiteral("weak"), QStringLiteral("dim")});
        tone_->setCurrentText(q(note_tone(*n)));
        tone_->setEnabled(edit);
        tone_->setFixedHeight(24);
        tone_->setFont(value_font());
        lay->addWidget(tone_);
        const NodeId id = n->id;
        connect(tone_, &QComboBox::activated, this, [this, id](int) {
            ed_->session().req(protocol::req::SetAttr{
                id, "tone", Value::symbol(tone_->currentText().toStdString())});
        });
    } else {
        auto *tf = new ValueField(q(n->text), body_);
        tf->on_commit = [this](const QString &) { apply_text(); };
        text_ = tf;
        text_->setFont(value_font());
        text_->setEnabled(edit);
        text_->setFixedHeight(24);
        lay->addWidget(text_);
    }
    shown_on_panel_ = n->panel.has_value();
    shown_place_ = place_of(*n);
    on_panel_ = nullptr;
    if (n->widget && snap.scope.empty()) {
        // a widget property: is it on the front panel?
        lay->addWidget(section(body_, QStringLiteral("panel")));
        on_panel_ = new QCheckBox(QStringLiteral("On panel"), body_);
        on_panel_->setChecked(n->panel.has_value());
        on_panel_->setEnabled(edit || ed_->session().can_edit());
        lay->addWidget(on_panel_);
        const NodeId id = n->id;
        const Vec2 size = is_note ? Vec2{note_width, note_line_height} : widget_size(*n);
        connect(on_panel_, &QCheckBox::clicked, this, [this, id, size](bool on) {
            if (!ed_->session().can_edit())
                return;
            if (on)
                ed_->session().place_on_panel(id, {size.x, size.y});
            else
                ed_->session().req(protocol::req::SetPanel{id, std::nullopt});
        });
        if (panel_mode_ && n->panel) {
            // in the panel mode: the place of the node on the sheet, x y / w h, and the way back
            auto *grid = new QWidget(body_);
            auto *gl = new QGridLayout(grid);
            gl->setContentsMargins(0, 0, 0, 0);
            gl->setHorizontalSpacing(6);
            gl->setVerticalSpacing(6);
            const char *names[] = {"x", "y", "w", "h"};
            const auto place = *place_of(*n);
            for (int i = 0; i < 4; ++i) {
                auto *cap = new QLabel(QString::fromLatin1(names[i]), grid);
                cap->setObjectName(QStringLiteral("dim"));
                auto *field = new QLineEdit(QString::number(static_cast<int>(
                                                std::lround(place[static_cast<std::size_t>(i)]))),
                                            grid);
                field->setFixedHeight(24);
                field->setFont(value_font());
                field->setEnabled(ed_->session().can_edit());
                panel_fields_[static_cast<std::size_t>(i)] = field;
                gl->addWidget(cap, i / 2, (i % 2) * 2);
                gl->addWidget(field, i / 2, (i % 2) * 2 + 1);
                connect(field, &QLineEdit::returnPressed, this, [this] { apply_panel_fields(); });
            }
            lay->addWidget(grid);
            show_in_patch_ = new QPushButton(QStringLiteral("Show node in patch"), body_);
            show_in_patch_->setFixedHeight(24);
            lay->addWidget(show_in_patch_);
            connect(show_in_patch_, &QPushButton::clicked, this,
                    [this, id] { Q_EMIT show_in_patch(id); });
        }
    }

    // the arguments and every attribute, one field each: those the type documents (empty: its
    // default, shown dim) and those the node has. Enter applies, Esc puts back what was there; an
    // emptied attribute is removed. Where the type offers choices (alternatives in its syntax, or
    // the ports and devices the engine finds now, X-30) the field drops a list down. The last row
    // adds an attribute.
    shown_attrs_ = n->attrs;
    shown_args_ = n->args;
    const std::vector<ParamChoices> *found = nullptr;
    if (const auto it = ed_->session().choices.find(n->ty); it != ed_->session().choices.end())
        found = &it->second;
    shown_choices_ = found ? *found : std::vector<ParamChoices>{};
    const auto offered = [&](const std::string &param) -> const std::vector<Choice> * {
        if (found)
            for (const ParamChoices &pc : *found)
                if (pc.param == param)
                    return &pc.items;
        return nullptr;
    };
    const NodeId id = n->id;
    // a field, or an editable list when there are choices; `apply` gets the text to apply
    const auto field_for = [&](QWidget *parent, const std::string &text, const std::string &hint,
                               const std::vector<std::string> &options,
                               const std::vector<Choice> *choices,
                               std::function<void(const QString &)> apply) -> QWidget * {
        auto *f = new ValueField(q(text), parent);
        f->setFont(value_font());
        f->setPlaceholderText(q(hint));
        f->on_commit = std::move(apply);
        if (options.empty() && !choices) {
            f->setFixedHeight(24);
            f->setEnabled(edit);
            return f;
        }
        auto *box = new QComboBox(parent);
        box->setEditable(true);
        box->setInsertPolicy(QComboBox::NoInsert);
        box->setLineEdit(f);
        box->setFixedHeight(24);
        box->setEnabled(edit);
        if (choices)
            for (const Choice &c : *choices)
                box->addItem(q(c.label.empty() ? c.value : c.label), choice_text(c.value));
        for (const std::string &o : options)
            box->addItem(q(o), q(o));
        if (box->count() == 0) { // the engine looked and found nothing (no port plugged in)
            box->addItem(QStringLiteral("nothing found"), QString());
            if (auto *m = qobject_cast<QStandardItemModel *>(box->model()))
                m->item(0)->setEnabled(false);
        }
        box->setCurrentIndex(-1);
        f->setText(q(text)); // the list did not choose: what the node has
        connect(box, &QComboBox::activated, f, [box, f](int i) {
            f->setText(box->itemData(i).toString());
            f->commit();
        });
        return box;
    };
    const auto field_edit = [](QWidget *w) {
        auto *box = qobject_cast<QComboBox *>(w);
        return box ? box->lineEdit() : static_cast<QLineEdit *>(w);
    };
    const auto rows_grid = [&]() {
        auto *grid = new QWidget(body_);
        auto *gl = new QGridLayout(grid);
        gl->setContentsMargins(0, 0, 0, 0);
        gl->setHorizontalSpacing(6);
        gl->setVerticalSpacing(4);
        gl->setColumnStretch(1, 1);
        return std::pair{grid, gl};
    };
    if (const auto args = arg_rows(*n, d); !args.empty()) {
        lay->addWidget(section(body_, QStringLiteral("arguments")));
        auto [grid, gl] = rows_grid();
        int row = 0;
        for (std::size_t i = 0; i < args.size(); ++i) {
            const ArgRow &a = args[i];
            auto *cap = mono(grid, q(a.name));
            cap->setObjectName(a.set ? QStringLiteral("") : QStringLiteral("weak"));
            QWidget *w = field_for(grid, a.text, a.hint, a.options, offered(std::to_string(i)),
                                   [this, id, i](const QString &t) { apply_arg(id, i, t); });
            gl->addWidget(cap, row, 0);
            if ((n->ty == "csv.read" || n->ty == "csv.write") && i == 0) // its file (X-48)
                gl->addWidget(with_file_buttons(grid, w, id, edit, n->ty == "csv.write"), row, 1);
            else
                gl->addWidget(w, row, 1);
            ++row;
            arg_fields_.push_back(field_edit(w));
        }
        lay->addWidget(grid);
    }
    lay->addWidget(section(body_, QStringLiteral("attributes")));
    {
        auto [grid, gl] = rows_grid();
        int row = 0;
        for (const AttrRow &a : attr_rows(*n, d)) {
            auto *cap = mono(grid, QStringLiteral("@") + q(a.name));
            cap->setObjectName(a.set ? QStringLiteral("") : QStringLiteral("weak"));

            QWidget *w = field_for(
                grid, a.text, a.hint.empty() ? "unset" : a.hint, a.options, offered("@" + a.name),
                [this, name = a.name](const QString &t) { apply_attr(name, t.toStdString()); });
            if (d) // what the doc says of it, on the name and the field
                if (const std::string help = attr_help(*d, a.name); !help.empty()) {
                    cap->setToolTip(QStringLiteral("@%1  %2").arg(q(a.name), q(help)));
                    field_edit(w)->setToolTip(cap->toolTip());
                }
            gl->addWidget(cap, row, 0);
            gl->addWidget(w, row, 1);
            ++row;
            attr_fields_.emplace_back(a.name, field_edit(w));
        }
        new_attr_name_ = new QLineEdit(grid);
        new_attr_name_->setPlaceholderText(QStringLiteral("@name"));
        new_attr_value_ = new QLineEdit(grid);
        new_attr_value_->setPlaceholderText(QStringLiteral("value"));
        for (auto *f : {new_attr_name_, new_attr_value_}) {
            f->setFont(value_font());
            f->setFixedHeight(24);
            f->setEnabled(edit);
            connect(f, &QLineEdit::returnPressed, this, [this] { add_attr(); });
        }
        new_attr_name_->setMaximumWidth(110);
        gl->addWidget(new_attr_name_, row, 0);
        gl->addWidget(new_attr_value_, row, 1);
        lay->addWidget(grid);
    }
    if (n->error) {
        auto *e = new QLabel(q(*n->error), body_);
        e->setObjectName(QStringLiteral("error")); // the colour comes from the application style
        e->setWordWrap(true);
        lay->addWidget(e);
    }
    if (n->status) {
        auto *st = new QLabel(q(*n->status), body_);
        st->setObjectName(QStringLiteral("weak"));
        st->setWordWrap(true);
        lay->addWidget(st);
    }

    if (esp32::is_firmware_node(
            n->ty)) { // its config is edited in the firmware designer, not as text
        lay->addWidget(section(body_, QStringLiteral("firmware")));
        auto *open = new QPushButton(QStringLiteral("Firmware designer…"), body_);
        open->setFixedHeight(24);
        open->setToolTip(
            QStringLiteral("Pins, sensors, flashing (also a middle click on the node)"));
        connect(open, &QPushButton::clicked, this, [this, id] { Q_EMIT open_firmware(id); });
        lay->addWidget(open);
    }
    if (has_code(n->ty)) {
        lay->addWidget(section(body_, QStringLiteral("code")));
        shown_code_ = code_text(*n);
        code_ = new QPlainTextEdit(q(shown_code_), body_);
        QFont mono_font(QStringLiteral("monospace"));
        mono_font.setStyleHint(QFont::Monospace);
        code_->setFont(mono_font);
        code_->setEnabled(edit);
        code_->setMinimumHeight(90);
        if (n->ty == "py") {
            new PythonHighlighter(code_->document(),
                                  code_->palette().color(QPalette::Base).lightness() < 128);
            new PythonIndent(code_); // before the completion: its list takes the keys first
            if (lsp_)
                (new CodeCompleter(code_, lsp_))->set_look(look_);
        }
        code_->viewport()->installEventFilter(this); // a double click edits it large
        lay->addWidget(code_);
        auto *row = new QWidget(body_);
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        apply_ = new QPushButton(QStringLiteral("Apply"), row);
        revert_ = new QPushButton(QStringLiteral("Revert"), row);
        for (auto *b : {apply_, revert_})
            b->setFixedHeight(24);
        apply_->setEnabled(edit);
        rl->addWidget(apply_);
        rl->addWidget(revert_);
        lay->addWidget(row);
        connect(apply_, &QPushButton::clicked, this, [this] { apply_code(); });
        connect(revert_, &QPushButton::clicked, this,
                [this, n_text = shown_code_] { code_->setPlainText(q(n_text)); });
    }

    // the inlets: the sign of the port, its name and type, a field and "send"; rows of 24 px
    if (!n->ports.inlets.empty())
        lay->addWidget(section(body_, QStringLiteral("inlets")));
    for (std::size_t i = 0; i < n->ports.inlets.size(); ++i) {
        const PortSpec &p = n->ports.inlets[i];
        auto *row = new QWidget(body_);
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        rl->setSpacing(6);
        rl->addWidget(new PortGlyph(qc(look_.port(p.ty)), p.hot, row));
        auto *name = mono(row, q(p.name));
        name->setMinimumWidth(26);
        rl->addWidget(name);
        auto *type = new QLabel(q(std::string(port_type_name(p.ty))), row);
        type->setObjectName(QStringLiteral("weak"));
        type->setMinimumWidth(34);
        rl->addWidget(type);
        auto *field = new QLineEdit(row);
        field->setPlaceholderText(QStringLiteral("send"));
        field->setFont(value_font());
        field->setToolTip(QStringLiteral("%1 (%2): %3")
                              .arg(QString::fromLatin1(p.hot ? "hot inlet" : "cold inlet"),
                                   q(std::string(port_type_name(p.ty))), q(p.description)));
        field->setFixedHeight(24);
        auto *send = new QPushButton(QStringLiteral("send"), row);
        send->setFixedHeight(24);
        field->setEnabled(edit || ed_->session().can_operate());
        send->setEnabled(edit);
        rl->addWidget(field, 1);
        rl->addWidget(send);
        lay->addWidget(row);
        sends_.push_back(field);
        auto go = [this, id, i, field] { send_inlet(id, i, field->text()); };
        connect(send, &QPushButton::clicked, this, go);
        connect(field, &QLineEdit::returnPressed, this, go);
    }

    // the outlets: the sign, name and type, and the live value in the colour of the type
    if (!n->ports.outlets.empty())
        lay->addWidget(section(body_, QStringLiteral("outlets")));
    for (std::size_t i = 0; i < n->ports.outlets.size(); ++i) {
        const PortSpec &p = n->ports.outlets[i];
        auto *row = new QWidget(body_);
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        rl->setSpacing(6);
        rl->addWidget(new PortGlyph(qc(look_.port(p.ty)), true, row));
        auto *name = mono(row, q(p.name));
        name->setMinimumWidth(26);
        rl->addWidget(name);
        auto *type = new QLabel(q(std::string(port_type_name(p.ty))), row);
        type->setObjectName(QStringLiteral("weak"));
        type->setMinimumWidth(34);
        rl->addWidget(type);
        auto *v = mono(row, QStringLiteral("—"));
        v->setObjectName(QStringLiteral("value"));
        v->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        v->setFixedHeight(24);
        v->setStyleSheet(QStringLiteral("color: %1").arg(css_color(look_.port(p.ty))));
        v->setToolTip(q(p.description));
        rl->addWidget(v, 1);
        lay->addWidget(row);
        values_.push_back(v);
        watched_.push_back(PortRef{n->id, static_cast<std::uint16_t>(i)});
    }
    lay->addStretch();
}

QWidget *InspectorView::with_file_buttons(QWidget *parent, QWidget *field, NodeId id, bool edit,
                                          bool writes)
{
    auto *row = new QWidget(parent);
    auto *rl = new QHBoxLayout(row);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->setSpacing(4);
    field->setParent(row);
    rl->addWidget(field, 1);
    choose_file_ = new QPushButton(QStringLiteral("…"), row);
    choose_file_->setToolTip(QStringLiteral(
        "Choose the file: on the engine's machine or on this computer (copied to the engine's, "
        "beside the patch)"));
    read_again_ = new QPushButton(QStringLiteral("↻"), row);
    read_again_->setToolTip(QStringLiteral("Read the file again"));
    if (writes) { // csv.write: a name on the engine's machine; nothing to read again
        choose_file_->setToolTip(QStringLiteral(
            "Choose the file to append to, on the engine's machine (a new name makes it)"));
        read_again_->hide();
    }
    for (auto *b : {choose_file_, read_again_}) {
        b->setFixedHeight(24);
        b->setEnabled(edit);
        rl->addWidget(b);
    }
    connect(choose_file_, &QPushButton::clicked, this, [this, id, writes] {
        const NodeView *now = ed_->session().snapshot.node(id);
        if (!now)
            return;
        const NodeView shown = *now; // the snapshot may change while the dialog is open
        if (writes)
            choose_csv_write_file(this, ed_->session(), look_, shown);
        else
            choose_csv_file(this, ed_->session(), look_, shown);
        refresh();
    });
    connect(read_again_, &QPushButton::clicked, this, [this, id] {
        ed_->session().req(protocol::req::SendValue{PortRef{id, 0}, Value::bang()});
    });
    return row;
}

void InspectorView::apply_note_text()
{
    if (!note_text_ || ed_->selection.size() != 1 || !ed_->session().can_edit())
        return;
    const NodeId id = *ed_->selection.begin();
    const std::string md = note_text_->toPlainText().toStdString();
    const NodeView *n = ed_->session().snapshot.node(id);
    if (n && md != note_markdown(*n))
        ed_->session().req(protocol::req::SetAttr{id, "text", Value::string(md)});
}

void InspectorView::apply_panel_fields()
{
    if (ed_->selection.size() != 1 || !ed_->session().can_edit())
        return;
    std::array<float, 4> v{};
    for (std::size_t i = 0; i < 4; ++i) {
        bool ok = false;
        const double d = panel_fields_[i] ? panel_fields_[i]->text().toDouble(&ok) : 0;
        if (!ok)
            return;
        v[i] = static_cast<float>(std::round(d));
    }
    v[2] = std::max(v[2], min_widget_side);
    v[3] = std::max(v[3], min_widget_side);
    ed_->session().req(protocol::req::SetPanel{*ed_->selection.begin(),
                                               PanelPlacement{{v[0], v[1]}, {v[2], v[3]}}});
}

QLineEdit *InspectorView::attr_field(const std::string &name) const
{
    for (const auto &[n, f] : attr_fields_)
        if (n == name)
            return f;
    return nullptr;
}

void InspectorView::apply_attr(const std::string &name, const std::string &text)
{
    if (ed_->selection.size() != 1 || !ed_->free())
        return;
    const NodeId id = *ed_->selection.begin();
    const auto v = attr_value(text);
    const NodeView *n = ed_->session().snapshot.node(id);
    if (!v && (!n || !n->attrs.contains(name)))
        return; // emptied a field that was not set
    ed_->session().req(protocol::req::SetAttr{id, name, v});
}

void InspectorView::send_inlet(NodeId id, std::size_t inlet, const QString &text)
{
    const PortRef to{id, static_cast<std::uint16_t>(inlet)};
    Value v = parse_value(text.toStdString());
    // an inlet that stands for an argument (`metro`'s interval): the box text keeps the value
    // (X-36; owner, 2026-12-04), only for one number or word and only when the patch may change
    const NodeView *n = ed_->session().snapshot.node(id);
    const NodeDoc *doc = n ? ed_->session().doc_for(n->ty) : nullptr;
    if (n && doc && ed_->free() && inlet < n->ports.inlets.size() &&
        (v.is_number() || v.get_if<Symbol>() != nullptr))
        if (const auto arg = arg_of_inlet(*doc, n->ports.inlets[inlet].name))
            if (const auto t = text_with_arg(*n, doc, *arg, text.trimmed().toStdString())) {
                ed_->session().send_and_set(to, std::move(v), *t);
                return;
            }
    ed_->session().req(protocol::req::SendValue{to, std::move(v)});
}

void InspectorView::apply_arg(NodeId id, std::size_t index, const QString &text)
{
    if (!ed_->free())
        return;
    const NodeView *n = ed_->session().snapshot.node(id);
    if (!n)
        return;
    if (const auto t = text_with_arg(*n, ed_->session().doc_for(n->ty), index, text.toStdString()))
        ed_->set_text(id, *t);
}

void InspectorView::keyPressEvent(QKeyEvent *e)
{
    // Esc in any field (that does not keep it for itself): the keys go back to the canvas
    if (e->key() == Qt::Key_Escape) {
        Q_EMIT left();
        return;
    }
    QWidget::keyPressEvent(e);
}

bool InspectorView::eventFilter(QObject *o, QEvent *e)
{
    if (code_ && o == code_->viewport() && e->type() == QEvent::MouseButtonDblClick) {
        Q_EMIT expand_code();
        return true;
    }
    return QWidget::eventFilter(o, e);
}

std::vector<ParamChoices> InspectorView::choices_of(const std::string &type) const
{
    const auto it = ed_->session().choices.find(type);
    return it == ed_->session().choices.end() ? std::vector<ParamChoices>{} : it->second;
}

QLineEdit *InspectorView::arg_field(std::size_t i) const
{
    return i < arg_fields_.size() ? arg_fields_[i] : nullptr;
}

void InspectorView::add_attr()
{
    if (!new_attr_name_ || ed_->selection.size() != 1 || !ed_->free())
        return;
    std::string name = new_attr_name_->text().trimmed().toStdString();
    if (name.starts_with('@'))
        name.erase(0, 1);
    if (!valid_attr_name(name)) {
        new_attr_name_->setFocus();
        return;
    }
    // a name alone is a flag: true, as a bare `@autostart` in a box
    const auto v = attr_value(new_attr_value_->text().toStdString());
    ed_->session().req(
        protocol::req::SetAttr{*ed_->selection.begin(), name, v ? *v : Value::from(true)});
    new_attr_name_->clear();
    new_attr_value_->clear();
}

void InspectorView::apply_text()
{
    if (text_ && !ed_->selection.empty())
        ed_->set_text(*ed_->selection.begin(), text_->text().toStdString());
}

void InspectorView::apply_code()
{
    if (!code_ || ed_->selection.size() != 1)
        return;
    ed_->session().req(protocol::req::SetAttr{*ed_->selection.begin(), "code",
                                              code_value(code_->toPlainText().toStdString())});
}

} // namespace hy::editor_widgets

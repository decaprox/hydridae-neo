#include "hy/editor_widgets/inspector_view.hpp"

#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QVBoxLayout>

#include "hy/editor_core/geometry.hpp"
#include "hy/editor_core/inspector_model.hpp"
#include "hy/editor_widgets/python_highlighter.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;
using protocol::NodeView;

namespace {
QString q(const std::string &s)
{
    return QString::fromStdString(s);
}
const char *kind_name(bool hot)
{
    return hot ? "hot inlet" : "cold inlet";
}
} // namespace

InspectorView::InspectorView(Editor &editor, QWidget *parent)
    : QWidget(parent)
    , ed_(&editor)
    , root_(new QVBoxLayout(this))
{
    root_->setContentsMargins(6, 6, 6, 6);
    setMinimumWidth(260);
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
                      shown_connection_ == ed_->selected_connection &&
                      (!n || (shown_text_ == n->text &&
                              shown_ports_ == n->ports.inlets.size() + n->ports.outlets.size() &&
                              shown_on_panel_ == n->panel.has_value() &&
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
    apply_ = revert_ = earlier_ = later_ = nullptr;
    summary_ = nullptr;
    sends_.clear();
    values_.clear();
    watched_.clear();

    const auto &snap = ed_->session().snapshot;
    shown_selection_ = ed_->selection;
    shown_connection_ = ed_->selected_connection;
    shown_text_.clear();
    shown_ports_ = 0;
    shown_code_.clear();
    const bool edit = ed_->free();

    if (ed_->selected_connection) {
        const auto [from, to] = *ed_->selected_connection;
        auto *l = new QLabel(QStringLiteral("connection #%1:%2 → #%3:%4")
                                 .arg(from.node.v)
                                 .arg(from.port)
                                 .arg(to.node.v)
                                 .arg(to.port),
                             body_);
        lay->addWidget(l);
        earlier_ = new QPushButton(QStringLiteral("earlier"), body_);
        later_ = new QPushButton(QStringLiteral("later"), body_);
        auto *del = new QPushButton(QStringLiteral("Delete connection"), body_);
        for (auto *b : {earlier_, later_, del})
            b->setEnabled(edit);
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
    if (!n) {
        summary_ = new QLabel(body_);
        summary_->setWordWrap(true);
        lay->addWidget(summary_);
        auto *tips = new QLabel(
            QStringLiteral("double click: new object / edit text\ndrag outlet → inlet: connect\n"
                           "Delete: remove · Ctrl+C/V/D: copy, paste, duplicate\nCtrl+Z: undo · "
                           "wheel: pan · Ctrl+wheel: zoom"),
            body_);
        tips->setEnabled(false);
        lay->addWidget(tips);
        lay->addStretch();
        refresh();
        return;
    }

    shown_text_ = n->text;
    shown_ports_ = n->ports.inlets.size() + n->ports.outlets.size();
    auto *head = new QLabel(QStringLiteral("<b>%1</b>  #%2").arg(q(n->ty)).arg(n->id.v), body_);
    lay->addWidget(head);
    text_ = new QLineEdit(q(n->text), body_);
    text_->setEnabled(edit);
    lay->addWidget(text_);
    shown_on_panel_ = n->panel.has_value();
    on_panel_ = nullptr;
    if (n->widget && *n->widget != "note" && snap.scope.empty()) {
        // a widget property: is it on the front panel?
        on_panel_ = new QCheckBox(QStringLiteral("on panel"), body_);
        on_panel_->setChecked(n->panel.has_value());
        on_panel_->setEnabled(edit || ed_->session().can_edit());
        lay->addWidget(on_panel_);
        const NodeId id = n->id;
        const Vec2 size = widget_size(*n);
        connect(on_panel_, &QCheckBox::clicked, this, [this, id, size](bool on) {
            if (!ed_->session().can_edit())
                return;
            if (on)
                ed_->session().place_on_panel(id, {size.x, size.y});
            else
                ed_->session().req(protocol::req::SetPanel{id, std::nullopt});
        });
    }
    connect(text_, &QLineEdit::returnPressed, this, [this] { apply_text(); });
    if (n->error) {
        auto *e = new QLabel(q(*n->error), body_);
        e->setObjectName(QStringLiteral("error")); // the colour comes from the application style
        e->setWordWrap(true);
        lay->addWidget(e);
    }
    if (n->status)
        lay->addWidget(new QLabel(q(*n->status), body_));

    if (has_code(n->ty)) {
        shown_code_ = code_text(*n);
        code_ = new QPlainTextEdit(q(shown_code_), body_);
        QFont mono(QStringLiteral("monospace"));
        mono.setStyleHint(QFont::Monospace);
        code_->setFont(mono);
        code_->setEnabled(edit);
        code_->setMinimumHeight(90);
        if (n->ty == "py")
            new PythonHighlighter(code_->document(),
                                  code_->palette().color(QPalette::Base).lightness() < 128);
        lay->addWidget(code_);
        auto *row = new QWidget(body_);
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        apply_ = new QPushButton(QStringLiteral("Apply  Ctrl+Enter"), row);
        revert_ = new QPushButton(QStringLiteral("Revert"), row);
        apply_->setEnabled(edit);
        rl->addWidget(apply_);
        rl->addWidget(revert_);
        lay->addWidget(row);
        connect(apply_, &QPushButton::clicked, this, [this] { apply_code(); });
        connect(revert_, &QPushButton::clicked, this,
                [this, n_text = shown_code_] { code_->setPlainText(q(n_text)); });
    }

    auto *ins = new QGroupBox(QStringLiteral("Inlets"), body_);
    auto *il = new QFormLayout(ins);
    for (std::size_t i = 0; i < n->ports.inlets.size(); ++i) {
        const PortSpec &p = n->ports.inlets[i];
        auto *row = new QWidget(ins);
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        auto *field = new QLineEdit(row);
        field->setPlaceholderText(q(std::string(port_type_name(p.ty))));
        field->setToolTip(q(p.description));
        auto *send = new QPushButton(QStringLiteral("send"), row);
        field->setEnabled(edit || ed_->session().can_operate());
        send->setEnabled(edit);
        rl->addWidget(field);
        rl->addWidget(send);
        il->addRow(QStringLiteral("%1 · %2 · %3")
                       .arg(q(p.name), q(std::string(port_type_name(p.ty))),
                            QString::fromLatin1(kind_name(p.hot))),
                   row);
        sends_.push_back(field);
        const NodeId id = n->id;
        auto go = [this, id, i, field] {
            ed_->session().req(protocol::req::SendValue{PortRef{id, static_cast<std::uint16_t>(i)},
                                                        parse_value(field->text().toStdString())});
        };
        connect(send, &QPushButton::clicked, this, go);
        connect(field, &QLineEdit::returnPressed, this, go);
    }
    lay->addWidget(ins);

    auto *outs = new QGroupBox(QStringLiteral("Outlets"), body_);
    auto *ol = new QFormLayout(outs);
    for (std::size_t i = 0; i < n->ports.outlets.size(); ++i) {
        const PortSpec &p = n->ports.outlets[i];
        auto *v = new QLabel(QStringLiteral("—"), outs);
        v->setToolTip(q(p.description));
        ol->addRow(QStringLiteral("%1 · %2").arg(q(p.name), q(std::string(port_type_name(p.ty)))),
                   v);
        values_.push_back(v);
        watched_.push_back(PortRef{n->id, static_cast<std::uint16_t>(i)});
    }
    lay->addWidget(outs);
    if (const NodeDoc *d = ed_->session().doc_for(n->ty)) {
        auto *doc = new QLabel(q(d->description), body_);
        doc->setWordWrap(true);
        doc->setEnabled(false);
        lay->addWidget(doc);
    }
    lay->addStretch();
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

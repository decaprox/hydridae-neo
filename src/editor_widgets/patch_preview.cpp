#include "hy/editor_widgets/patch_preview.hpp"

#include <algorithm>
#include <map>

#include <QFontDatabase>
#include <QPainter>

#include "hy/core/text.hpp"
#include "hy/editor_core/geometry.hpp"
#include "hy/editor_core/palette.hpp"
#include "hy/editor_widgets/widgets_draw.hpp"

namespace hy::editor_widgets {

using namespace hy::editor;

namespace {
QColor qc(Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

bool is_widget_kind(const std::string &ty)
{
    const auto &order = widget_order();
    return std::ranges::find(order, std::string_view(ty)) != order.end();
}
} // namespace

PatchPreview::PatchPreview(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(220, 160);
}

void PatchPreview::set_look(const Look &look)
{
    look_ = look;
    update();
}

void PatchPreview::clear()
{
    patch_.reset();
    name_.clear();
    caption_.clear();
    problem_.clear();
    update();
}

void PatchPreview::set_patch(const QString &name, const std::string &json)
{
    name_ = name;
    problem_.clear();
    patch_.reset();
    caption_.clear();
    if (json.empty()) {
        update();
        return;
    }
    auto p = Patch::from_json_str(json);
    if (!p) {
        problem_ = QString::fromStdString(p.error().message);
        update();
        return;
    }
    patch_ = std::move(*p);
    const std::size_t n = patch_->graph.nodes().size();
    caption_ = QString::fromStdString(patch_->meta.description);
    if (!caption_.isEmpty())
        caption_ += QStringLiteral("  ·  ");
    caption_ += QStringLiteral("%1 object%2, %3 connection%4")
                    .arg(n)
                    .arg(n == 1 ? "" : "s")
                    .arg(patch_->graph.connections().size())
                    .arg(patch_->graph.connections().size() == 1 ? "" : "s");
    update();
}

void PatchPreview::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), qc(look_.bg));
    p.setPen(QPen(qc(look_.rule), 1));
    p.drawRect(rect().adjusted(0, 0, -1, -1));
    QFont small = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    small.setPixelSize(11);
    p.setFont(small);
    if (!patch_) {
        p.setPen(qc(look_.dim));
        p.drawText(rect().adjusted(10, 10, -10, -10), Qt::AlignCenter | Qt::TextWordWrap,
                   problem_.isEmpty() ? (name_.isEmpty() ? QStringLiteral("no patch selected")
                                                         : QStringLiteral("loading…"))
                                      : problem_);
        return;
    }
    // the objects as the editor lays them out, at zoom 1 from the origin
    View v;
    v.offset = {0, 0};
    v.zoom = 1;
    std::map<NodeId, std::pair<protocol::NodeView, Rect>> boxes;
    float x0 = 0, y0 = 0, x1 = 1, y1 = 1;
    bool first = true;
    for (const auto &[id, d] : patch_->graph.nodes()) {
        protocol::NodeView n;
        n.id = id;
        n.ty = d.ty;
        n.text = format_box(d.ty, d.args, d.attrs);
        n.pos = d.pos;
        n.args = d.args;
        n.attrs = d.attrs;
        if (is_widget_kind(d.ty))
            n.widget = d.ty;
        const Rect r = node_rect(n, v);
        x0 = first ? r.x : std::min(x0, r.x);
        y0 = first ? r.y : std::min(y0, r.y);
        x1 = first ? r.x + r.w : std::max(x1, r.x + r.w);
        y1 = first ? r.y + r.h : std::max(y1, r.y + r.h);
        first = false;
        boxes.emplace(id, std::pair{std::move(n), r});
    }
    const QRectF area = QRectF(rect()).adjusted(10, 10, -10, -10);
    if (boxes.empty()) {
        p.setPen(qc(look_.dim));
        p.drawText(area, Qt::AlignCenter, QStringLiteral("an empty patch"));
        return;
    }
    const double w = std::max(1.0f, x1 - x0), h = std::max(1.0f, y1 - y0);
    const double s = std::min({area.width() / w, area.height() / h, 1.0});
    p.save();
    p.translate(area.x() + (area.width() - w * s) / 2, area.y() + (area.height() - h * s) / 2);
    p.scale(s, s);
    p.translate(-x0, -y0);
    p.setRenderHint(QPainter::Antialiasing, true);
    // the wires: from the bottom of an outlet to the top of an inlet
    p.setPen(QPen(qc(look_.weak), 1.0 / s));
    for (const Connection &c : patch_->graph.connections()) {
        const auto a = boxes.find(c.from.node), b = boxes.find(c.to.node);
        if (a == boxes.end() || b == boxes.end())
            continue;
        const Rect &ra = a->second.second, &rb = b->second.second;
        const double ax = ra.x + std::min<double>(4 + c.from.port * 14.0, ra.w - 2);
        const double bx = rb.x + std::min<double>(4 + c.to.port * 14.0, rb.w - 2);
        p.drawLine(QPointF(ax, ra.y + ra.h), QPointF(bx, rb.y));
    }
    // the objects: widgets as they look (without a state), boxes with their text
    for (const auto &[id, nr] : boxes) {
        const auto &[n, r] = nr;
        const QRectF qr(r.x, r.y, r.w, r.h);
        if (n.widget && *n.widget != "note") {
            draw_widget(p, n, qr, nullptr, look_, 1.0);
            continue;
        }
        p.setBrush(n.widget ? Qt::NoBrush : QBrush(qc(look_.node)));
        p.setPen(QPen(qc(n.widget ? look_.dim : look_.frame), 1.0 / s));
        p.drawRect(qr);
        if (!n.widget) {
            QFont f = small;
            f.setPixelSize(12);
            p.setFont(f);
            p.setPen(qc(look_.text));
            p.drawText(qr.adjusted(4, 0, -2, 0), Qt::AlignVCenter | Qt::AlignLeft,
                       QString::fromStdString(n.text));
        }
    }
    p.restore();
}

} // namespace hy::editor_widgets

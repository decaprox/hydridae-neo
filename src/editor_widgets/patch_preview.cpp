#include "hy/editor_widgets/patch_preview.hpp"

#include <algorithm>
#include <map>

#include <QFontDatabase>
#include <QPainter>

#include "hy/core/text.hpp"
#include "hy/editor_core/geometry.hpp"
#include "hy/editor_core/palette.hpp"
#include "hy/editor_widgets/drawing.hpp"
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
    // the nodes as the patch view has them; the ports a file does not say are those the
    // connections use
    std::map<NodeId, protocol::NodeView> views;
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
        views.emplace(id, std::move(n));
    }
    for (const Connection &c : patch_->graph.connections()) {
        if (auto it = views.find(c.from.node); it != views.end())
            while (it->second.ports.outlets.size() <= c.from.port)
                it->second.ports.outlets.push_back({"", PortType::Any, true, ""});
        if (auto it = views.find(c.to.node); it != views.end())
            while (it->second.ports.inlets.size() <= c.to.port)
                it->second.ports.inlets.push_back({"", PortType::Any, true, ""});
    }
    const QRectF area = QRectF(rect()).adjusted(12, 12, -12, -12);
    if (views.empty()) {
        p.setPen(qc(look_.dim));
        p.drawText(area, Qt::AlignCenter, QStringLiteral("an empty patch"));
        return;
    }
    // the bounds at 1:1, then a zoom that fits them (never larger than 1:1)
    View unit;
    unit.offset = {0, 0};
    unit.zoom = 1;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool first = true;
    for (const auto &[id, n] : views) {
        const Rect r = node_rect(n, unit);
        const float bottom = r.y + r.h + (n.widget ? 0 : 14); // room for a status line
        x0 = first ? r.x : std::min(x0, r.x);
        y0 = first ? r.y : std::min(y0, r.y);
        x1 = first ? r.x + r.w : std::max(x1, r.x + r.w);
        y1 = first ? bottom : std::max(y1, bottom);
        first = false;
    }
    const float w = std::max(1.0f, x1 - x0), h = std::max(1.0f, y1 - y0);
    View v;
    v.zoom = std::clamp(
        std::min(static_cast<float>(area.width()) / w, static_cast<float>(area.height()) / h),
        0.05f, 1.0f);
    v.offset = {static_cast<float>(area.x()) + (static_cast<float>(area.width()) - w * v.zoom) / 2 -
                    x0 * v.zoom,
                static_cast<float>(area.y()) +
                    (static_cast<float>(area.height()) - h * v.zoom) / 2 - y0 * v.zoom};
    const double z = static_cast<double>(v.zoom);
    p.setRenderHint(QPainter::Antialiasing, true);
    // the wires: orthogonal routes with hops, as on the canvas
    std::vector<std::vector<Vec2>> routes;
    for (const Connection &c : patch_->graph.connections()) {
        const auto a = views.find(c.from.node), b = views.find(c.to.node);
        if (a == views.end() || b == views.end())
            continue;
        const Rect ra = node_rect(a->second, v), rb = node_rect(b->second, v);
        const Vec2 pa = outlet_pos(ra, c.from.port, a->second.ports.outlets.size(), v.zoom);
        const Vec2 pb = inlet_pos(rb, c.to.port, b->second.ports.inlets.size(), v.zoom);
        routes.push_back(route(pa, pb, 0.5f, std::min(ra.x, rb.x), v.zoom));
    }
    const auto hops = wire_hops(routes);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(qc(look_.port(PortType::Any)), static_cast<qreal>(line_normal)));
    for (std::size_t i = 0; i < routes.size(); ++i)
        p.drawPath(wire_path(routes[i], hops[i]));
    // the objects: notes first (under the rest), widgets as they look without a state, boxes
    // with their text and ports
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPixelSize(std::max(4, static_cast<int>(font_size * v.zoom)));
    for (const bool under : {true, false})
        for (const auto &[id, n] : views) {
            if (is_underlay(n) != under)
                continue;
            const Rect r = node_rect(n, v);
            const QRectF qr(r.x, r.y, r.w, r.h);
            if (n.widget) {
                draw_widget(p, n, qr, nullptr, look_, z, 0, nullptr, false, true);
            } else {
                p.setBrush(qc(look_.node));
                p.setPen(QPen(qc(look_.frame), static_cast<qreal>(line_heavy)));
                p.drawRect(qr);
                p.setFont(mono);
                p.setPen(qc(look_.text));
                p.drawText(qr.adjusted(static_cast<double>(pad_x) * z, 0, -2, 0),
                           Qt::AlignVCenter | Qt::AlignLeft, QString::fromStdString(n.text));
            }
            p.setPen(Qt::NoPen);
            p.setBrush(qc(look_.port(PortType::Any)));
            const auto port = [&](Vec2 c) {
                p.drawRect(QRectF(c.x - port_w * v.zoom / 2, c.y - port_h * v.zoom / 2,
                                  port_w * v.zoom, port_h * v.zoom));
            };
            for (std::size_t i = 0; i < n.ports.inlets.size(); ++i)
                port(inlet_pos(r, i, n.ports.inlets.size(), v.zoom));
            for (std::size_t i = 0; i < n.ports.outlets.size(); ++i)
                port(outlet_pos(r, i, n.ports.outlets.size(), v.zoom));
        }
}

} // namespace hy::editor_widgets

#include "hy/editor_widgets/plot_view.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QMenu>
#include <QMessageBox>
#include <QThread>

#include "hy/editor_core/export_csv.hpp"

namespace hy::editor_widgets {

namespace {

std::map<NodeId, PlotRange> &ranges()
{
    static std::map<NodeId, PlotRange> r;
    return r;
}

std::map<NodeId, PlotFrame> &frames()
{
    static std::map<NodeId, PlotFrame> f;
    return f;
}

} // namespace

bool is_plot(const protocol::NodeView &n)
{
    return n.widget && (*n.widget == "chart" || *n.widget == "plot" || *n.widget == "xy");
}

std::optional<PlotRange> plot_range(NodeId node)
{
    const auto it = ranges().find(node);
    return it == ranges().end() ? std::nullopt : std::optional(it->second);
}

void set_plot_range(NodeId node, std::optional<PlotRange> range)
{
    if (range)
        ranges().insert_or_assign(node, *range);
    else
        ranges().erase(node);
}

void note_plot_frame(NodeId node, const PlotFrame &frame)
{
    frames().insert_or_assign(node, frame);
}

std::optional<PlotFrame> plot_frame(NodeId node)
{
    const auto it = frames().find(node);
    return it == frames().end() ? std::nullopt : std::optional(it->second);
}

PlotRange zoomed(const PlotFrame &f, QPointF at, double steps, bool x, bool y)
{
    PlotRange r = f.shown;
    const double k = std::pow(0.8, steps); // a step in shows 80 % of what was there
    const double fx =
        std::clamp((at.x() - f.plot.left()) / std::max(1.0, f.plot.width()), 0.0, 1.0);
    const double fy =
        std::clamp((f.plot.bottom() - at.y()) / std::max(1.0, f.plot.height()), 0.0, 1.0);
    if (x) {
        const double c = r.x0 + (r.x1 - r.x0) * fx;
        r.x0 = c - (c - r.x0) * k;
        r.x1 = c + (r.x1 - c) * k;
    }
    if (y) {
        const double c = r.y0 + (r.y1 - r.y0) * fy;
        r.y0 = c - (c - r.y0) * k;
        r.y1 = c + (r.y1 - c) * k;
    }
    if (r.x1 - r.x0 < 1e-12 || r.y1 - r.y0 < 1e-12)
        return f.shown; // no further than that
    return r;
}

PlotRange panned(const PlotFrame &f, const PlotRange &start, QPointF by)
{
    PlotRange r = start;
    const double dx = by.x() / std::max(1.0, f.plot.width()) * (start.x1 - start.x0);
    const double dy = by.y() / std::max(1.0, f.plot.height()) * (start.y1 - start.y0);
    r.x0 -= dx, r.x1 -= dx; // the data follows the pointer
    r.y0 += dy, r.y1 += dy;
    return r;
}

bool PlotGestures::wheel(NodeId node, QPointF pos, double steps, bool ctrl, bool shift)
{
    const auto f = plot_frame(node);
    if (!f || !f->plot.contains(pos))
        return false;
    set_plot_range(node, zoomed(*f, pos, steps, !shift, !ctrl));
    return true;
}

void PlotGestures::press(NodeId node, QPointF pos)
{
    const auto f = plot_frame(node);
    if (!f)
        return;
    node_ = node;
    from_ = pos;
    start_ = plot_range(node).value_or(f->shown);
}

bool PlotGestures::move(QPointF pos)
{
    if (!node_)
        return false;
    if (const auto f = plot_frame(*node_))
        set_plot_range(*node_, panned(*f, start_, pos - from_));
    return true;
}

bool PlotGestures::release()
{
    return std::exchange(node_, std::nullopt).has_value();
}

namespace {

void save_csv(QWidget *parent, const protocol::NodeView &n, client::Session &s, bool timestamps)
{
    const QString path = QFileDialog::getSaveFileName(
        parent,
        timestamps ? QStringLiteral("Save data with timestamps") : QStringLiteral("Save data"),
        QStringLiteral("chart.csv"), QStringLiteral("CSV (*.csv)"));
    if (path.isEmpty())
        return;
    if (!s.ask_export(n.id)) {
        QMessageBox::warning(parent, QStringLiteral("Save data"),
                             QStringLiteral("This engine does not give the data of a chart."));
        return;
    }
    // the answer comes through the session: poll until it is there (a second or so at most)
    QElapsedTimer t;
    t.start();
    while (!s.exports.contains(n.id) && t.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 20);
        s.poll();
        if (!s.exports.contains(n.id))
            QThread::msleep(5);
    }
    const auto it = s.exports.find(n.id);
    if (it == s.exports.end()) {
        QMessageBox::warning(parent, QStringLiteral("Save data"),
                             QStringLiteral("The engine did not send the data."));
        return;
    }
    const std::string csv = editor::chart_csv(
        it->second.data, timestamps ? std::optional(it->second.wall_base_ns) : std::nullopt);
    s.exports.erase(it);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        f.write(csv.data(), static_cast<qint64>(csv.size())) != static_cast<qint64>(csv.size()))
        QMessageBox::warning(parent, QStringLiteral("Save data"),
                             QStringLiteral("Cannot write %1: %2").arg(path, f.errorString()));
}

} // namespace

void plot_menu(QWidget *parent, const QPoint &global, const protocol::NodeView &n,
               client::Session &session)
{
    QMenu menu(parent);
    QAction *reset = menu.addAction(QStringLiteral("Reset view"));
    reset->setEnabled(plot_range(n.id).has_value());
    QAction *plain = nullptr, *stamped = nullptr;
    if (n.widget && *n.widget == "chart") {
        menu.addSeparator();
        plain = menu.addAction(QStringLiteral("Save data as CSV…"));
        stamped = menu.addAction(QStringLiteral("Save data as CSV with timestamps…"));
    }
    const protocol::NodeView copy = n; // the snapshot may change while the menu is open
    QAction *chosen = menu.exec(global);
    if (!chosen)
        return;
    if (chosen == reset)
        set_plot_range(copy.id, std::nullopt);
    else if (chosen == plain || chosen == stamped)
        save_csv(parent, copy, session, chosen == stamped);
}

} // namespace hy::editor_widgets

#include "hy/editor_widgets/plot_view.hpp"
#include "hy/editor_widgets/file_tools.hpp"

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

#include <QKeyEvent>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPointer>
#include <QTimer>
#include <QWheelEvent>

#include "hy/editor_core/export_csv.hpp"
#include "hy/editor_widgets/widgets_draw.hpp"

namespace hy::editor_widgets {

namespace {

std::map<NodeId, PlotRange> &ranges()
{
    static std::map<NodeId, PlotRange> r;
    return r;
}

using Key = std::pair<NodeId, const QPaintDevice *>;

std::map<Key, PlotFrame> &frames()
{
    static std::map<Key, PlotFrame> f;
    return f;
}

std::map<Key, QRectF> &bands()
{
    static std::map<Key, QRectF> b;
    return b;
}

} // namespace

namespace {
std::map<NodeId, int> &text_scrolls()
{
    static std::map<NodeId, int> s;
    return s;
}
} // namespace

int text_scroll(NodeId node)
{
    const auto it = text_scrolls().find(node);
    return it == text_scrolls().end() ? 0 : it->second;
}

void scroll_text(NodeId node, int lines)
{
    const int at = std::max(0, text_scroll(node) + lines); // the top is kept by the drawing
    if (at == 0)
        text_scrolls().erase(node);
    else
        text_scrolls()[node] = at;
}

void limit_text_scroll(NodeId node, int most)
{
    if (text_scroll(node) > most)
        scroll_text(node, most - text_scroll(node));
}

bool is_text_list(const protocol::NodeView &n)
{
    return n.widget && (*n.widget == "textlog" || *n.widget == "table");
}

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

void note_plot_frame(NodeId node, const QPaintDevice *surface, const PlotFrame &frame)
{
    frames().insert_or_assign(Key{node, surface}, frame);
}

std::optional<PlotFrame> plot_frame(NodeId node, const QPaintDevice *surface)
{
    const auto it = frames().find(Key{node, surface});
    return it == frames().end() ? std::nullopt : std::optional(it->second);
}

std::optional<QRectF> plot_band(NodeId node, const QPaintDevice *surface)
{
    const auto it = bands().find(Key{node, surface});
    return it == bands().end() ? std::nullopt : std::optional(it->second);
}

PlotRange framed(const PlotFrame &f, const QRectF &band)
{
    const QRectF b = band.normalized().intersected(f.plot);
    PlotRange r = f.shown;
    const auto xv = [&](double px) {
        return f.shown.x0 +
               (px - f.plot.left()) / std::max(1.0, f.plot.width()) * (f.shown.x1 - f.shown.x0);
    };
    const auto yv = [&](double py) {
        return f.shown.y0 +
               (f.plot.bottom() - py) / std::max(1.0, f.plot.height()) * (f.shown.y1 - f.shown.y0);
    };
    if (b.width() >= 6)
        r.x0 = xv(b.left()), r.x1 = xv(b.right());
    if (b.height() >= 6)
        r.y0 = yv(b.bottom()), r.y1 = yv(b.top());
    return r;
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
    const auto f = plot_frame(node, surface_);
    if (!f || !f->plot.contains(pos))
        return false;
    set_plot_range(node, zoomed(*f, pos, steps, !shift, !ctrl));
    return true;
}

bool PlotGestures::scroll(NodeId node, QPointF pos, QPointF by)
{
    const auto f = plot_frame(node, surface_);
    if (!f || !f->plot.contains(pos))
        return false;
    // the fingers move the data, as a drag would
    set_plot_range(node, panned(*f, f->shown, by));
    return true;
}

bool PlotGestures::pinch(NodeId node, QPointF pos, double factor)
{
    const auto f = plot_frame(node, surface_);
    if (!f || !f->plot.contains(pos) || factor <= -1)
        return false;
    // a step of the wheel is 80 %: a pinch of `factor` is that many steps
    set_plot_range(node, zoomed(*f, pos, std::log(1 + factor) / -std::log(0.8), true, true));
    return true;
}

void PlotGestures::press(NodeId node, QPointF pos)
{
    const auto f = plot_frame(node, surface_);
    if (!f || !f->plot.contains(pos))
        return;
    node_ = node;
    from_ = pos;
    bands().insert_or_assign(Key{node, surface_}, QRectF(pos, pos));
}

bool PlotGestures::move(QPointF pos)
{
    if (!node_)
        return false;
    bands().insert_or_assign(Key{*node_, surface_}, QRectF(from_, pos).normalized());
    return true;
}

bool PlotGestures::release()
{
    if (!node_)
        return false;
    const NodeId node = *std::exchange(node_, std::nullopt);
    const auto band = plot_band(node, surface_);
    bands().erase(Key{node, surface_});
    const auto f = plot_frame(node, surface_);
    if (band && f && (band->width() >= 6 || band->height() >= 6))
        set_plot_range(node, framed(*f, *band));
    return true;
}

namespace {

void save_csv(QWidget *parent, const protocol::NodeView &n, client::Session &s, bool timestamps,
              const editor::Look &look)
{
    // on this computer or on the engine's machine (X-48)
    FileQuestion question;
    question.saving = true;
    question.title =
        timestamps ? QStringLiteral("Save data with timestamps") : QStringLiteral("Save data");
    question.start_local = true;
    question.name = QStringLiteral("chart.csv");
    const auto place = choose_file(parent, s, look, question);
    if (!place)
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
    std::vector<std::uint8_t> bytes(csv.begin(), csv.end());
    if (!place->local) {
        write_engine_file_asking(parent, s, place->path, std::move(bytes));
        return;
    }
    if (auto w = write_local_file(place->path, bytes); !w)
        QMessageBox::warning(parent, QStringLiteral("Save data"), w.error());
}

} // namespace

void plot_menu(QWidget *parent, const QPoint &global, const protocol::NodeView &n,
               client::Session &session, const editor::Look &look)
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
        save_csv(parent, copy, session, chosen == stamped, look);
}

namespace {

QColor qcol(editor::Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

/// The large plot: a child of the top-level window, over all of it.
class PlotWindow final : public QWidget
{
public:
    PlotWindow(QWidget *window, client::Session &s, NodeId node, const editor::Look &look)
        : QWidget(window)
        , s_(&s)
        , node_(node)
        , look_(look)
        , gestures_(this)
    {
        setObjectName(QStringLiteral("plotwindow"));
        setAttribute(Qt::WA_DeleteOnClose);
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        window->installEventFilter(this); // it follows the size of the window
        setGeometry(window->rect());
        // the data keep coming: repainted as the patch is
        tick_.setInterval(33);
        connect(&tick_, &QTimer::timeout, this, [this] {
            if (!s_->snapshot.node(node_))
                close(); // the node is gone
            else
                update();
        });
        tick_.start();
        show();
        raise();
        setFocus();
    }
    QRectF frame() const
    {
        const double w = width() * 0.85, h = height() * 0.82;
        return {(width() - w) / 2, (height() - h) / 2, w, h};
    }
    QRectF plot_rect() const { return frame().adjusted(14, 30, -14, -14); }

protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (o == parentWidget() && e->type() == QEvent::Resize)
            setGeometry(parentWidget()->rect());
        return false;
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        QColor dim = qcol(look_.bg);
        dim.setAlpha(170);
        p.fillRect(rect(), dim);
        const QRectF f = frame();
        p.fillRect(f, qcol(look_.panel));
        p.setPen(QPen(qcol(look_.rule), 2));
        p.drawLine(f.topLeft(), f.topRight());
        p.drawLine(f.bottomLeft(), f.bottomRight());
        const protocol::NodeView *n = s_->snapshot.node(node_);
        if (!n)
            return;
        QFont title = font();
        title.setBold(true);
        p.setFont(title);
        p.setPen(qcol(look_.text));
        p.drawText(f.adjusted(14, 6, -14, 0), Qt::AlignLeft | Qt::AlignTop,
                   QString::fromStdString(n->text));
        draw_widget(p, *n, plot_rect(), s_->widget_state(n->id), look_, 1.4);
    }
    void keyPressEvent(QKeyEvent *e) override
    {
        if (e->key() == Qt::Key_Escape)
            close();
        else
            QWidget::keyPressEvent(e);
    }
    void wheelEvent(QWheelEvent *e) override
    {
        const QPoint px = e->pixelDelta();
        const bool ctrl = e->modifiers().testFlag(Qt::ControlModifier);
        const bool done = !px.isNull() && !ctrl
                              ? gestures_.scroll(node_, e->position(), QPointF(px))
                              : gestures_.wheel(node_, e->position(),
                                                px.isNull() ? e->angleDelta().y() / 120.0
                                                            : static_cast<double>(px.y()) / 40.0,
                                                ctrl, e->modifiers().testFlag(Qt::ShiftModifier));
        if (done)
            update();
        e->accept();
    }
    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::NativeGesture) {
            auto *g = static_cast<QNativeGestureEvent *>(e);
            if (g->gestureType() == Qt::ZoomNativeGesture &&
                gestures_.pinch(node_, g->position(), g->value())) {
                update();
                return true;
            }
        }
        return QWidget::event(e);
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (!frame().contains(e->position())) { // a click outside: done
            close();
            return;
        }
        if (e->button() == Qt::LeftButton) {
            gestures_.press(node_, e->position());
        } else if (e->button() == Qt::MiddleButton) {
            set_plot_range(node_, std::nullopt);
        } else if (e->button() == Qt::RightButton) {
            if (const protocol::NodeView *n = s_->snapshot.node(node_))
                plot_menu(this, e->globalPosition().toPoint(), *n, *s_, look_);
        }
        update();
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override
    {
        if (frame().contains(e->position()))
            set_plot_range(node_, std::nullopt);
        update();
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (gestures_.move(e->position()))
            update();
    }
    void mouseReleaseEvent(QMouseEvent *) override
    {
        if (gestures_.release())
            update();
    }

private:
    client::Session *s_;
    NodeId node_;
    editor::Look look_;
    PlotGestures gestures_;
    QTimer tick_;
};

} // namespace

void open_plot_window(QWidget *over, client::Session &session, NodeId node,
                      const editor::Look &look)
{
    QWidget *window = over->window();
    if (QWidget *old = plot_window_of(window))
        old->close();
    new PlotWindow(window, session, node, look);
}

QWidget *plot_window_of(QWidget *window)
{
    for (QWidget *w :
         window->findChildren<QWidget *>(QStringLiteral("plotwindow"), Qt::FindDirectChildrenOnly))
        if (w->isVisible())
            return w;
    return nullptr;
}

} // namespace hy::editor_widgets

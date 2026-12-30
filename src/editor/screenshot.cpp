#include "screenshot.hpp"

#include <algorithm>
#include <memory>

#include <QElapsedTimer>
#include <QTimer>

#include "hy/editor_core/editor.hpp"
#include "hy/editor_core/layout_tools.hpp"
#include "hy/editor_core/panel_canvas.hpp"
#include "hy/editor_widgets/panel_window.hpp"
#include "hy/editor_widgets/patch_view.hpp"

namespace hy::editor_app {

namespace {

QCommandLineOption hidden(const char *name, const char *value, const char *def = "")
{
    QCommandLineOption o(QString::fromLatin1(name), {}, QString::fromLatin1(value),
                         QString::fromLatin1(def));
    o.setFlags(QCommandLineOption::HiddenFromHelp);
    return o;
}

/// The object and its `@label` above it, which may be wider than the object.
void add_object(std::vector<editor::Rect> &to, const protocol::NodeView &n, const editor::Rect &r,
                float zoom)
{
    to.push_back(r);
    if (const auto it = n.attrs.find("label"); n.widget && it != n.attrs.end()) {
        const auto letters = QString::fromStdString(to_string(it->second)).size();
        // the font is monospaced, 10 units high: a letter is about 6 wide
        to.push_back({r.x, r.y - 13 * zoom,
                      (editor::port_w + 6.1f * static_cast<float>(letters)) * zoom, 10 * zoom});
    }
}

/// The objects with a margin, inside the widget.
QRect around(const std::vector<editor::Rect> &rects, const QWidget &w)
{
    const editor::Rect b = editor::bounds_of(rects);
    return QRect(static_cast<int>(b.x) - 24, static_cast<int>(b.y) - 24, static_cast<int>(b.w) + 48,
                 static_cast<int>(b.h) + 48)
        .intersected(w.rect());
}

QPixmap picture(editor_widgets::MainWindow &w, const QString &what)
{
    const auto &nodes = w.session()->snapshot.nodes;
    std::vector<editor::Rect> rects;
    if (what == QStringLiteral("patch")) {
        for (const auto &n : nodes)
            add_object(rects, n, editor::node_rect(n, w.editor()->view), w.editor()->view.zoom);
        return rects.empty() ? QPixmap() : w.view()->grab(around(rects, *w.view()));
    }
    if (what == QStringLiteral("panel")) {
        for (const auto &n : nodes)
            if (n.panel)
                rects.push_back(w.panel_canvas()->rect_of(n));
        return rects.empty() ? QPixmap() : w.panel_view()->grab(around(rects, *w.panel_view()));
    }
    return w.grab();
}

} // namespace

ScreenshotOptions::ScreenshotOptions()
    : file(hidden("screenshot", "FILE"))
    , what(hidden("shot", "patch|panel|window", "patch"))
    , delay(hidden("shot-delay", "MS", "1500"))
    , size(hidden("shot-size", "WxH", "1200x900"))
    , select(hidden("shot-select", "ID"))
    , press(hidden("shot-press", "NODE:INLET,…"))
    , plain(hidden("shot-plain", ""))
{}

void ScreenshotOptions::start(QApplication &app, editor_widgets::MainWindow &window,
                              const QCommandLineParser &parser) const
{
    const QStringList wh = parser.value(size).split(QLatin1Char('x'));
    if (wh.size() == 2)
        window.resize(wh[0].toInt(), wh[1].toInt());
    window.trigger(QStringLiteral("view.theme.Light"));
    const QString to = parser.value(file), kind = parser.value(what), id = parser.value(select);
    const QStringList pressed = parser.value(press).split(QLatin1Char(','), Qt::SkipEmptyParts);
    const bool bare = parser.isSet(plain);
    const int wait = parser.value(delay).toInt();
    auto *t = new QTimer(&app);
    auto since = std::make_shared<QElapsedTimer>(); // the welcome
    auto began = std::make_shared<QElapsedTimer>();
    began->start();
    QObject::connect(t, &QTimer::timeout, &app, [=, &app, &window] {
        const bool ready = window.session() && window.session()->welcomed;
        if (!ready) {
            if (began->elapsed() > 10000)
                app.exit(3);
            return;
        }
        if (!since->isValid()) {
            since->start();
            if (kind == QStringLiteral("panel"))
                window.set_mode(editor_widgets::ModePill::Mode::Panel);
            for (const QString &p : pressed)
                window.session()->req(protocol::req::SendValue{
                    PortRef{NodeId{p.section(QLatin1Char(':'), 0, 0).toUInt()},
                            p.section(QLatin1Char(':'), 1, 1).toUShort()},
                    Value::from(true)});
            if (!id.isEmpty())
                window.editor()->select_only(NodeId{id.toUInt()});
            else if (kind == QStringLiteral("patch"))
                window.editor()->run_mode = true; // no marks of editing
            return;
        }
        if (since->elapsed() < wait)
            return;
        t->stop();
        if (bare)
            for (auto &n : window.session()->snapshot.nodes) {
                n.status.reset();
                n.error.reset();
            }
        app.exit(picture(window, kind).save(to) ? 0 : 3);
    });
    t->start(20);
}

} // namespace hy::editor_app

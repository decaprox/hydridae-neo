#include "hy/editor_widgets/shell.hpp"

#include <algorithm>

#include <QApplication>
#include <QEvent>

#include <QFontDatabase>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include "hy/editor_widgets/drawing.hpp"
#include "hy/editor_widgets/floating_window.hpp"

namespace hy::editor_widgets {

using editor::Look;
using editor::Rgba;

namespace {

QColor qc(Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

} // namespace

void paint_led(QPainter &p, const QRectF &r, Link link, const QColor &ink)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    const QRectF box = r.adjusted(0.5, 0.5, -0.5, -0.5);
    switch (link) {
    case Link::Editor:
        p.fillRect(r, ink);
        break;
    case Link::ReadOnly:
        p.setPen(QPen(ink, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(box);
        break;
    case Link::Lost:
        p.setPen(QPen(ink, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(box);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.drawLine(box.topLeft() + QPointF(2, 2), box.bottomRight() - QPointF(2, 2));
        p.drawLine(box.topRight() + QPointF(-2, 2), box.bottomLeft() + QPointF(2, -2));
        break;
    }
    p.restore();
}

// ------------------------------------------------------------------ MenuButton

MenuButton::MenuButton(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("menubutton"));
    setCursor(Qt::ArrowCursor);
    setAttribute(Qt::WA_Hover, true);
    setFixedSize(sizeHint());
}

QSize MenuButton::sizeHint() const
{
    const int side = static_cast<int>(30 * scale_ + 0.5);
    return {side, side};
}

void MenuButton::set_look(const Look &look)
{
    look_ = look;
    update();
}

void MenuButton::set_scale(double scale)
{
    scale_ = scale;
    setFixedSize(sizeHint());
    update();
}

void MenuButton::set_link(Link link)
{
    if (link_ == link)
        return;
    link_ = link;
    update();
}

void MenuButton::set_open(bool open)
{
    if (open_ == open)
        return;
    open_ = open;
    update();
}

void MenuButton::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const double s = scale_;
    const bool lit = open_ || hover_;
    draw_tray(p, rect(), look_, lit);
    // three bars
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(qc(look_.text), static_cast<qreal>(editor::line_normal) * s, Qt::SolidLine,
                  Qt::FlatCap));
    for (int i = 0; i < 3; ++i) {
        const double y = (9 + 5 * i) * s + 0.5;
        p.drawLine(QPointF(7 * s, y), QPointF(23 * s, y));
    }
    // the LED in the lower right corner, 9 x 9 px, 3 px from the edges, over a patch of the fill
    const QRectF led(width() - (3 + 9) * s, height() - (3 + 9) * s, 9 * s, 9 * s);
    p.fillRect(led.adjusted(-1, -1, 1, 1), qc(lit ? look_.hover : look_.panel));
    paint_led(p, led.toRect(), link_, qc(look_.text));
}

void MenuButton::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton)
        Q_EMIT pressed();
}

void MenuButton::enterEvent(QEnterEvent *)
{
    hover_ = true;
    update();
}

void MenuButton::leaveEvent(QEvent *)
{
    hover_ = false;
    update();
}

// ------------------------------------------------------------------ MenuHeader

class MenuHeader::Led : public QWidget
{
public:
    explicit Led(QWidget *parent)
        : QWidget(parent)
    {
        setFixedSize(9, 9);
    }
    Link link = Link::Lost;
    QColor ink = Qt::white;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        paint_led(p, rect(), link, ink);
    }
};

MenuHeader::MenuHeader(QWidget *parent)
    : QWidget(parent)
    , led_(new Led(this))
    , address_(new QLabel(this))
    , role_(new QLabel(this))
    , action_(new QPushButton(this))
{
    setObjectName(QStringLiteral("menuheader"));
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(12, 10, 12, 8);
    col->setSpacing(6);
    auto *top = new QHBoxLayout;
    top->setSpacing(10);
    top->addWidget(led_);
    address_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    top->addWidget(address_, 1);
    col->addLayout(top);
    auto *bottom = new QHBoxLayout;
    bottom->setContentsMargins(19, 0, 0, 0); // under the address, not under the LED
    role_->setObjectName(QStringLiteral("weak"));
    bottom->addWidget(role_, 1);
    action_->setObjectName(QStringLiteral("headeraction"));
    action_->setFocusPolicy(Qt::NoFocus);
    bottom->addWidget(action_);
    col->addLayout(bottom);
    connect(action_, &QPushButton::clicked, this, [this] { Q_EMIT action_clicked(); });
    action_->hide();
    setMinimumWidth(200);
}

void MenuHeader::set_look(const Look &look)
{
    led_->ink = qc(look.text);
    led_->update();
}

void MenuHeader::set_state(Link link, const QString &address, const QString &role,
                           const QString &action)
{
    // the main window calls this on every tick of its poll: only a change repaints and relayouts
    if (link == link_ && address == address_->text() && role == role_->text() &&
        action == action_->text())
        return;
    link_ = link;
    led_->link = link;
    led_->update();
    address_->setText(address);
    role_->setText(role);
    action_->setText(action);
    action_->setVisible(!action.isEmpty());
    // the menu sizes itself to this widget when it pops up: the size hint must be up to date
    layout()->invalidate();
    layout()->activate();
}

QString MenuHeader::address() const
{
    return address_->text();
}

QString MenuHeader::role() const
{
    return role_->text();
}

QString MenuHeader::action_text() const
{
    return action_->isHidden() ? QString() : action_->text();
}

// ------------------------------------------------------------------ ModePill

ModePill::ModePill(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("modepill"));
    setFixedSize(sizeHint());
    setMouseTracking(true); // the tooltip follows the part under the mouse
}

QSize ModePill::sizeHint() const
{
    return {px(184), px(30)};
}

void ModePill::set_look(const Look &look)
{
    look_ = look;
    update();
}

void ModePill::set_scale(double scale)
{
    scale_ = scale;
    setFixedSize(sizeHint());
    update();
}

void ModePill::set_mode(Mode mode)
{
    if (mode_ == mode)
        return;
    mode_ = mode;
    update();
}

void ModePill::set_run(bool run)
{
    if (run_ == run)
        return;
    run_ = run;
    update();
}

void ModePill::set_presets_open(bool open)
{
    if (presets_open_ == open)
        return;
    presets_open_ = open;
    update();
}

void ModePill::set_run_enabled(bool enabled)
{
    if (run_enabled_ == enabled)
        return;
    run_enabled_ = enabled;
    update();
}

QRect ModePill::part_rect(Part part) const
{
    switch (part) {
    case Part::Patch:
        return {px(4), px(4), px(60), px(22)};
    case Part::Panel:
        return {px(64), px(4), px(60), px(22)};
    case Part::Run:
        return {px(124), px(4), px(28), px(22)};
    case Part::Presets:
        return {px(152), px(4), px(28), px(22)};
    }
    return {};
}

void ModePill::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    draw_tray(p, rect(), look_);
    // two tabs: the one of the mode we are in has a bold text and a line of 2 px under it
    QFont f = font();
    for (const Part part : {Part::Patch, Part::Panel}) {
        const bool active = (part == Part::Patch) == (mode_ == Mode::Patch);
        if (active) {
            const QRect t = part_rect(part);
            p.fillRect(QRect(t.left(), t.bottom() + 1 - px(2), t.width(), px(2)),
                       qc(look_.selection));
        }
        f.setBold(active);
        p.setFont(f);
        p.setPen(qc(active ? look_.text : look_.weak));
        p.drawText(part_rect(part), Qt::AlignCenter,
                   part == Part::Patch ? QStringLiteral("Patch") : QStringLiteral("Panel"));
    }
    // the lock button: a padlock, open while the canvas can be edited; locked: closed, the body
    // filled, on the active fill
    p.setRenderHint(QPainter::Antialiasing, true);
    const double s = scale_;
    const QPen pen(qc(!run_enabled_ ? look_.dim : look_.text),
                   static_cast<qreal>(editor::line_normal) * s, Qt::SolidLine, Qt::FlatCap,
                   Qt::MiterJoin);
    {
        const QRect lock = part_rect(Part::Run);
        if (run_)
            p.fillRect(lock, qc(look_.hover));
        const QPointF c = QRectF(lock).center();
        const QRectF body(c.x() - 5 * s, c.y() - 1 * s, 10 * s, 7 * s);
        p.setPen(pen);
        p.setBrush(run_ ? QBrush(qc(look_.selection)) : QBrush(Qt::NoBrush));
        p.drawRect(body);
        // the shackle: an arch over the body; open, it is lifted and its right leg is free
        const double lift = run_ ? 0 : 3 * s;
        const QRectF arch(c.x() - 3.5 * s, c.y() - 7 * s - lift, 7 * s, 7 * s);
        QPainterPath shackle;
        shackle.moveTo(arch.left(), body.top());
        shackle.lineTo(arch.left(), arch.center().y());
        shackle.arcTo(arch, 180, -180);
        shackle.lineTo(arch.right(), run_ ? body.top() : arch.center().y() + 1.5 * s);
        p.setBrush(Qt::NoBrush);
        p.drawPath(shackle);
    }
    // the presets button: three sliders
    {
        const QRect pr = part_rect(Part::Presets);
        if (presets_open_)
            p.fillRect(pr, qc(look_.hover));
        const QPointF c = QRectF(pr).center();
        p.setPen(QPen(qc(look_.text), static_cast<qreal>(editor::line_normal) * s));
        const double knob[3] = {-2.5, 2.5, -0.5};
        for (int i = 0; i < 3; ++i) {
            const double y = c.y() + (i - 1) * 4 * s;
            p.drawLine(QPointF(c.x() - 6 * s, y), QPointF(c.x() + 6 * s, y));
            p.fillRect(QRectF(c.x() + knob[i] * s - 1.5 * s, y - 1.5 * s, 3 * s, 3 * s),
                       qc(look_.text));
        }
    }
}

void ModePill::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const QPoint at = e->position().toPoint();
    if (part_rect(Part::Patch).contains(at))
        Q_EMIT patch_clicked();
    else if (part_rect(Part::Panel).contains(at))
        Q_EMIT panel_clicked();
    else if (part_rect(Part::Run).contains(at) && run_enabled_)
        Q_EMIT run_clicked();
    else if (part_rect(Part::Presets).contains(at))
        Q_EMIT presets_clicked();
}

bool ModePill::event(QEvent *e)
{
    if (e->type() == QEvent::ToolTip) {
        const QPoint at = static_cast<QHelpEvent *>(e)->pos();
        QString tip;
        if (part_rect(Part::Run).contains(at))
            tip = run_ ? QStringLiteral("Locked: widgets work, the patch cannot be edited "
                                        "(click or Ctrl+E to unlock)")
                       : QStringLiteral("Lock the canvas (Ctrl+E)");
        else if (part_rect(Part::Presets).contains(at))
            tip = QStringLiteral("Presets (Ctrl+1…9 recall, Ctrl+Shift+1…9 store)");
        if (tip.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(static_cast<QHelpEvent *>(e)->globalPos(), tip, this);
        return true;
    }
    return QWidget::event(e);
}

// ------------------------------------------------------------------ CrumbBar

CrumbBar::CrumbBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("crumbs"));
    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(8, 0, 8, 0);
    lay->setSpacing(4);
}

void CrumbBar::set_look(const Look &look)
{
    look_ = look;
    update();
}

void CrumbBar::set_crumbs(const QStringList &names)
{
    auto *lay = static_cast<QHBoxLayout *>(layout());
    while (QLayoutItem *it = lay->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    for (int i = 0; i < names.size(); ++i) {
        // a click on level i leaves the subpatches below it
        auto *b = new QToolButton(this);
        b->setObjectName(QStringLiteral("crumb"));
        b->setText(names[i]);
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);
        lay->addWidget(b);
        connect(b, &QToolButton::clicked, this, [this, i] { Q_EMIT level_clicked(i); });
        if (i + 1 < names.size()) {
            auto *sep = new QLabel(QStringLiteral("›"), this);
            sep->setObjectName(QStringLiteral("weak"));
            lay->addWidget(sep);
        }
    }
    adjustSize();
}

void CrumbBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    draw_tray(p, rect(), look_);
}

// ------------------------------------------------------------------ LogMark

LogMark::LogMark(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("logmark"));
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
}

QSize LogMark::sizeHint() const
{
    return {px(640), px(15) * max_lines + px(6)};
}

void LogMark::set_look(const Look &look)
{
    look_ = look;
    update();
}

void LogMark::set_scale(double scale)
{
    scale_ = scale;
    updateGeometry();
    update();
}

void LogMark::set_lines(std::vector<Line> lines)
{
    if (lines.size() > static_cast<std::size_t>(max_lines))
        lines.erase(lines.begin(), lines.end() - max_lines);
    lines_ = std::move(lines);
    update();
}

void LogMark::paintEvent(QPaintEvent *)
{
    if (lines_.empty())
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setOpacity(0.66);
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPixelSize(std::max(6, px(11)));
    const QFontMetrics fm(f);
    const int line_h = px(15), gap = px(8), right = width() - px(4);
    struct Run
    {
        QPainterPath path;
        QColor ink;
    };
    std::vector<Run> runs;
    const int n = static_cast<int>(lines_.size());
    for (int i = 0; i < n; ++i) {
        const Line &l = lines_[static_cast<std::size_t>(i)];
        // the last line lies at the bottom; the baseline is centred in a row of `line_h`
        const int row_bottom = height() - px(3) - (n - 1 - i) * line_h;
        const int base = row_bottom - (line_h - fm.ascent() - fm.descent()) / 2 - fm.descent();
        int x = right;
        const auto put = [&](const QString &s, const QColor &ink) {
            if (s.isEmpty())
                return;
            x -= fm.horizontalAdvance(s);
            Run r;
            r.ink = ink;
            r.path.addText(QPointF(x, base), f, s);
            runs.push_back(std::move(r));
            x -= gap;
        };
        // from the right: the text, the node, the time
        const int reserved = fm.horizontalAdvance(l.time) + fm.horizontalAdvance(l.node) + 3 * gap;
        const QString text =
            fm.elidedText(l.text, Qt::ElideRight, std::max(px(40), right - reserved));
        put(text, qc(l.error ? look_.error : look_.weak));
        put(l.node, qc(look_.dim));
        put(l.time, qc(look_.dim));
    }
    // a halo of the canvas colour first, so that the text reads over the grid, then the text
    const QPen halo(qc(look_.bg), 3.0 * scale_, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    for (const Run &r : runs)
        p.strokePath(r.path, halo);
    for (const Run &r : runs)
        p.fillPath(r.path, r.ink);
}

// ------------------------------------------------------------------ HostMark

HostMark::HostMark(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("hostmark"));
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
}

QString HostMark::host_of(const QString &address)
{
    QString a = address.trimmed();
    if (const qsizetype scheme = a.indexOf(QStringLiteral("://")); scheme >= 0)
        a = a.mid(scheme + 3);
    if (const qsizetype slash = a.indexOf(QLatin1Char('/')); slash >= 0)
        a = a.left(slash);
    if (a.startsWith(QLatin1Char('['))) { // [v6]:port
        const qsizetype close = a.indexOf(QLatin1Char(']'));
        return close > 0 ? a.mid(1, close - 1) : a.mid(1);
    }
    if (a.count(QLatin1Char(':')) == 1) // host:port; a bare v6 address keeps its colons
        a = a.left(a.indexOf(QLatin1Char(':')));
    return a;
}

QFont HostMark::font() const
{
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPixelSize(std::max(6, px(12)));
    return f;
}

QSize HostMark::sizeHint() const
{
    return {QFontMetrics(font()).horizontalAdvance(host_) + px(8), px(30)};
}

void HostMark::set_look(const Look &look)
{
    look_ = look;
    update();
}

void HostMark::set_scale(double scale)
{
    scale_ = scale;
    updateGeometry();
    update();
}

void HostMark::set_host(const QString &host)
{
    if (host_ == host)
        return;
    host_ = host;
    setToolTip(host);
    updateGeometry();
    update();
}

void HostMark::paintEvent(QPaintEvent *)
{
    if (host_.isEmpty())
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QFont f = font();
    const QFontMetrics fm(f);
    const QString text = fm.elidedText(host_, Qt::ElideMiddle, width() - px(4));
    const int x = width() - px(4) - fm.horizontalAdvance(text);
    const int base = (height() + fm.ascent() - fm.descent()) / 2;
    QPainterPath path;
    path.addText(QPointF(x, base), f, text);
    // a halo of the canvas colour first, so that the name reads over the grid
    p.strokePath(path,
                 QPen(qc(look_.bg), 3.0 * scale_, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.fillPath(path, qc(look_.weak));
}

// ------------------------------------------------------------------ Shell

Shell::Shell(QWidget *parent)
    : QWidget(parent)
    , stack_(new QStackedWidget(this))
    , button_(new MenuButton(this))
    , pill_(new ModePill(this))
    , crumbs_(new CrumbBar(this))
    , log_(new LogMark(this))
    , host_(new HostMark(this))
    , corner_(new QWidget(this))
{
    corner_->setObjectName(QStringLiteral("hotcorner"));
    corner_->setAttribute(Qt::WA_NoSystemBackground, true);
    setObjectName(QStringLiteral("shell"));
    // a press anywhere in a floating window raises it
    qApp->installEventFilter(this);
    apply_visibility();
}

Shell::~Shell()
{
    qApp->removeEventFilter(this);
}

void Shell::set_look(const Look &look)
{
    look_ = look;
    for (FloatingWindow *w : windows_)
        w->set_look(look);
    button_->set_look(look);
    pill_->set_look(look);
    crumbs_->set_look(look);
    log_->set_look(look);
    host_->set_look(look);
}

void Shell::set_scale(double scale)
{
    scale_ = scale;
    button_->set_scale(scale);
    pill_->set_scale(scale);
    log_->set_scale(scale);
    host_->set_scale(scale);
    for (FloatingWindow *w : windows_)
        w->set_scale(scale);
    layout_children();
}

void Shell::set_patch_chrome(bool on)
{
    // called on every tick of the poll: restacking raises every window and repaints the canvas
    if (patch_chrome_ == on)
        return;
    patch_chrome_ = on;
    apply_visibility();
}

void Shell::set_present(bool on)
{
    present_ = on;
    apply_visibility();
}

void Shell::set_log_shown(bool shown)
{
    log_shown_ = shown;
    apply_visibility();
}

void Shell::set_crumbs(const QStringList &names)
{
    crumbs_wanted_ = names.size() > 1;
    crumbs_->set_crumbs(crumbs_wanted_ ? names : QStringList());
    apply_visibility();
    layout_children();
}

void Shell::set_host(const QString &address)
{
    const QString host = HostMark::host_of(address);
    if (host == host_->host())
        return;
    host_->set_host(host);
    layout_children();
}

void Shell::apply_visibility()
{
    // presenting: the panel and nothing else, not even the menu button
    const bool chrome = patch_chrome_ && !present_;
    button_->setVisible(!present_);
    pill_->setVisible(chrome);
    crumbs_->setVisible(chrome && crumbs_wanted_);
    log_->setVisible(chrome && log_shown_);
    host_->setVisible(chrome);
    corner_->setVisible(present_);
    for (FloatingWindow *w : windows_)
        w->set_host_visible(chrome);
    restack();
}

void Shell::restack()
{
    // from the bottom: the log, the windows (the pinned ones last), the chrome
    log_->raise();
    host_->raise();
    for (const bool pinned : {false, true})
        for (FloatingWindow *w : windows_)
            if (w->pinned() == pinned)
                w->raise();
    button_->raise();
    pill_->raise();
    crumbs_->raise();
    corner_->raise();
}

FloatingWindow *Shell::add_window(const QString &id, const QString &title)
{
    auto *w = new FloatingWindow(id, title, this);
    w->set_look(look_);
    w->set_scale(scale_);
    windows_.push_back(w);
    connect(w, &FloatingWindow::raise_requested, this, [this, w] { raise_window(w); });
    connect(w, &FloatingWindow::changed, this, [this] { restack(); });
    w->set_host_visible(patch_chrome_);
    restack();
    return w;
}

FloatingWindow *Shell::window(const QString &id) const
{
    for (FloatingWindow *w : windows_)
        if (w->id() == id)
            return w;
    return nullptr;
}

void Shell::raise_window(FloatingWindow *w)
{
    const auto it = std::find(windows_.begin(), windows_.end(), w);
    if (it == windows_.end())
        return;
    if (it + 1 != windows_.end()) {
        windows_.erase(it);
        windows_.push_back(w);
    }
    restack();
}

void Shell::reset_layout()
{
    for (FloatingWindow *w : windows_)
        w->reset();
    restack();
}

bool Shell::eventFilter(QObject *o, QEvent *e)
{
    if (o == corner_ && e->type() == QEvent::Enter)
        Q_EMIT corner_entered();
    if (e->type() == QEvent::MouseButtonPress && o->isWidgetType())
        for (QWidget *w = static_cast<QWidget *>(o); w; w = w->parentWidget())
            if (auto *fw = qobject_cast<FloatingWindow *>(w)) {
                if (fw->parentWidget() == this)
                    raise_window(fw);
                break;
            }
    return false;
}

void Shell::resizeEvent(QResizeEvent *)
{
    layout_children();
    for (FloatingWindow *w : windows_)
        w->host_resized(); // the windows are kept inside the new size
}

QRect Shell::inset_rect() const
{
    const int w = std::max(320, width() * 3 / 4), h = std::max(240, height() * 3 / 4);
    const int cw = std::min(w, width()), ch = std::min(h, height());
    return QRect((width() - cw) / 2, (height() - ch) / 2 + height() / 40, cw, ch);
}

void Shell::set_inset(bool on)
{
    if (inset_ == on)
        return;
    inset_ = on;
    if (!on)
        backdrop_ = {};
    layout_children();
    update();
}

void Shell::paintEvent(QPaintEvent *)
{
    if (!inset_)
        return;
    QPainter p(this);
    const auto qc = [](editor::Rgba c) { return QColor(c.r, c.g, c.b, c.a); };
    if (!backdrop_.isNull())
        p.drawPixmap(rect(), backdrop_);
    else
        p.fillRect(rect(), qc(look_.bg));
    QColor dim = qc(look_.bg);
    dim.setAlpha(170); // the parent shows through, darker
    p.fillRect(rect(), dim);
    // the frame: a table, heavy rules above and below (M13-03)
    const QRect r = inset_rect();
    p.setPen(QPen(qc(look_.rule), 2));
    p.drawLine(r.topLeft() + QPoint(0, -1), r.topRight() + QPoint(0, -1));
    p.drawLine(r.bottomLeft() + QPoint(0, 2), r.bottomRight() + QPoint(0, 2));
}

void Shell::mousePressEvent(QMouseEvent *e)
{
    if (inset_ && !inset_rect().contains(e->position().toPoint())) {
        e->accept();
        Q_EMIT backdrop_clicked();
        return;
    }
    QWidget::mousePressEvent(e);
}

void Shell::layout_children()
{
    stack_->setGeometry(inset_ ? inset_rect() : rect());
    const auto px = [this](int v) { return static_cast<int>(v * scale_ + 0.5); };
    button_->move(px(8), px(8));
    crumbs_->adjustSize();
    crumbs_->setGeometry(px(8 + 30 + 6), px(8), crumbs_->width(), px(30));
    pill_->move((width() - pill_->width()) / 2, px(8));
    const int w = std::min(std::max(0, width() - px(24)), log_->sizeHint().width());
    const int h = log_->sizeHint().height();
    log_->setGeometry(width() - px(12) - w, height() - px(10) - h, w, h);
    corner_->setGeometry(width() - px(16), 0, px(16), px(16));
    // the host: right of the switch, up to the right edge, in the row of the menu button
    const int pill_right = (width() + pill_->width()) / 2 + px(8);
    const int hw = std::min(host_->sizeHint().width(), std::max(0, width() - px(12) - pill_right));
    host_->setGeometry(width() - px(12) - hw, px(8), hw, px(30));
}

} // namespace hy::editor_widgets

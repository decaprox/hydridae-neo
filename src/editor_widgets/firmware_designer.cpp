#include "hy/editor_widgets/firmware_designer.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QVBoxLayout>

#include "hy/editor_core/editor.hpp"

namespace hy::editor_widgets {

namespace {

using esp32::Mode;

QColor qc(editor::Rgba c)
{
    return QColor(c.r, c.g, c.b, c.a);
}

QString q(std::string_view s)
{
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

constexpr std::array<Mode, 8> all_modes{Mode::Off, Mode::In,  Mode::Out,   Mode::Adc,
                                        Mode::Pwm, Mode::Dac, Mode::Touch, Mode::Servo};

QString mode_title(Mode m)
{
    switch (m) {
    case Mode::Off:
        return QStringLiteral("off");
    case Mode::In:
        return QStringLiteral("input");
    case Mode::Out:
        return QStringLiteral("output");
    case Mode::Adc:
        return QStringLiteral("ADC");
    case Mode::Pwm:
        return QStringLiteral("PWM");
    case Mode::Dac:
        return QStringLiteral("DAC");
    case Mode::Touch:
        return QStringLiteral("touch");
    case Mode::Servo:
        return QStringLiteral("servo");
    }
    return {};
}

/// The colours of the modes: the data hues of the theme, so that a tag looks like its port.
QColor mode_color(const editor::Look &l, Mode m)
{
    switch (m) {
    case Mode::In:
        return qc(l.data_bool);
    case Mode::Out:
        return qc(l.data_bang);
    case Mode::Adc:
        return qc(l.data_number);
    case Mode::Pwm:
        return qc(l.data_text);
    case Mode::Dac:
        return qc(l.data_array);
    case Mode::Touch:
        return qc(l.data_list);
    case Mode::Servo:
        return qc(l.series_color(7));
    case Mode::Off:
        break;
    }
    return qc(l.weak);
}

QColor bus_color(const editor::Look &l)
{
    return qc(l.guide);
}

/// What a GPIO is used for: a pin of the config, a pin of a bus, or nothing.
struct Use
{
    const esp32::PinConfig *pin = nullptr;
    const esp32::BusConfig *bus = nullptr;
    bool sda = false;
};

Use use_of(const esp32::Config *c, int gpio)
{
    Use u;
    if (!c)
        return u;
    for (const auto &p : c->pins)
        if (p.gpio == gpio && p.mode != Mode::Off)
            u.pin = &p;
    for (const auto &b : c->buses)
        if (b.sda == gpio || b.scl == gpio) {
            u.bus = &b;
            u.sda = b.sda == gpio;
        }
    return u;
}

QString caps_text(const esp32::PinCaps &c, std::string_view label)
{
    QStringList parts;
    parts << q(label);
    if (c.adc)
        parts << QStringLiteral("ADC%1").arg(c.adc);
    if (c.dac)
        parts << QStringLiteral("DAC");
    if (c.touch >= 0)
        parts << QStringLiteral("touch T%1").arg(c.touch);
    if (!c.note.empty())
        parts << q(c.note);
    return parts.join(QStringLiteral(" · "));
}

std::string_view header_label(const esp32::Board &b, int gpio)
{
    for (const auto *side : {&b.left, &b.right})
        for (const esp32::HeaderPin &h : *side)
            if (h.gpio == gpio)
                return h.label;
    return {};
}

QLabel *caption(QWidget *parent, const QString &text)
{
    auto *l = new QLabel(text, parent);
    l->setObjectName(QStringLiteral("fwcaption"));
    return l;
}

} // namespace

// ============================================================================ BoardView

BoardView::BoardView(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void BoardView::set_look(const editor::Look &look)
{
    look_ = look;
    update();
}

void BoardView::set_selected(int gpio)
{
    selected_ = gpio;
    update();
}

BoardView::Geo BoardView::geo() const
{
    // a DevKit V1 is about 10 pitches wide and 18.5 long (antenna, 15 pins, USB); tags go outside
    const float tags = 150;
    const float pitch = std::clamp(std::min((static_cast<float>(height()) - 30.0f) / 18.5f,
                                            (static_cast<float>(width()) - 2 * tags) / 10.0f),
                                   14.0f, 30.0f);
    const float w = pitch * 10, h = pitch * 18.2f;
    Geo g;
    g.pitch = pitch;
    g.pad = pitch * 0.30f;
    g.board = QRectF((width() - static_cast<double>(w)) / 2.0,
                     (height() - static_cast<double>(h)) / 2.0 - pitch * 0.2, w, h);
    return g;
}

std::optional<QPointF> BoardView::pad_of(int gpio) const
{
    const esp32::Board *b = esp32::board(cfg_ ? cfg_->board : "esp32dev");
    if (!b)
        return std::nullopt;
    const Geo g = geo();
    for (int side = 0; side < 2; ++side) {
        const auto &pins = side ? b->right : b->left;
        for (std::size_t i = 0; i < pins.size(); ++i)
            if (pins[i].gpio == gpio)
                return QPointF(side ? g.board.right() - g.pitch * 0.62
                                    : g.board.left() + g.pitch * 0.62,
                               g.board.top() + g.pitch * (2.6 + static_cast<double>(i)));
    }
    return std::nullopt;
}

int BoardView::gpio_at(QPointF p) const
{
    const esp32::Board *b = esp32::board(cfg_ ? cfg_->board : "esp32dev");
    if (!b)
        return -1;
    const Geo g = geo();
    for (int side = 0; side < 2; ++side)
        for (const esp32::HeaderPin &h : side ? b->right : b->left) {
            if (h.gpio < 0 || !b->pin(h.gpio))
                continue;
            const QPointF pad = *pad_of(h.gpio);
            // the pad, the label beside it and the tag outside: one row
            const double x0 = side ? pad.x() - g.pitch * 1.6 : 0;
            const double x1 = side ? width() : pad.x() + g.pitch * 1.6;
            if (std::abs(p.y() - pad.y()) < g.pitch / 2 && p.x() >= x0 && p.x() <= x1)
                return h.gpio;
        }
    return -1;
}

void BoardView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const esp32::Board *b = esp32::board(cfg_ ? cfg_->board : "esp32dev");
    if (!b)
        return;
    const Geo g = geo();
    const QRectF bd = g.board;
    const float pt = g.pitch;
    const bool dark = qc(look_.bg).lightness() < 128;

    // the board: a dark green PCB, a lighter edge, mounting holes
    const QColor pcb = dark ? QColor(20, 52, 44) : QColor(28, 74, 61);
    QLinearGradient grad(bd.topLeft(), bd.bottomRight());
    grad.setColorAt(0, pcb.lighter(115));
    grad.setColorAt(1, pcb.darker(110));
    p.setPen(QPen(pcb.lighter(150), 1.2));
    p.setBrush(grad);
    p.drawRoundedRect(bd, pt * 0.35, pt * 0.35);
    p.setBrush(qc(look_.bg));
    p.setPen(QPen(QColor(200, 170, 90), pt * 0.08));
    for (const QPointF c : {bd.topLeft() + QPointF(pt * 0.55, pt * 0.55),
                            bd.topRight() + QPointF(-pt * 0.55, pt * 0.55),
                            bd.bottomLeft() + QPointF(pt * 0.55, -pt * 0.55),
                            bd.bottomRight() + QPointF(-pt * 0.55, -pt * 0.55)})
        p.drawEllipse(c, pt * 0.22, pt * 0.22);

    // the module: the antenna's trace, then the shielding can
    const QRectF mod(bd.left() + pt * 1.7, bd.top() + pt * 0.25, bd.width() - pt * 3.4, pt * 7.4);
    p.setPen(QPen(pcb.lighter(170), 1));
    p.setBrush(pcb.darker(125));
    p.drawRoundedRect(mod, 3, 3);
    {
        QPainterPath ant;
        const double y0 = mod.top() + pt * 0.45, y1 = mod.top() + pt * 1.7;
        double x = mod.left() + pt * 0.6;
        ant.moveTo(x, y1);
        bool up = true;
        while (x + pt * 0.55 < mod.right() - pt * 0.5) {
            ant.lineTo(x, up ? y0 : y1);
            x += pt * 0.55;
            ant.lineTo(x, up ? y0 : y1);
            up = !up;
        }
        p.setPen(QPen(QColor(205, 170, 80), pt * 0.09));
        p.setBrush(Qt::NoBrush);
        p.drawPath(ant);
    }
    const QRectF can(mod.left() + pt * 0.3, mod.top() + pt * 2.1, mod.width() - pt * 0.6,
                     mod.height() - pt * 2.4);
    QLinearGradient metal(can.topLeft(), can.bottomRight());
    metal.setColorAt(0, QColor(222, 225, 229));
    metal.setColorAt(0.55, QColor(184, 188, 194));
    metal.setColorAt(1, QColor(160, 164, 170));
    p.setPen(QPen(QColor(120, 124, 130), 1));
    p.setBrush(metal);
    p.drawRoundedRect(can, 2, 2);
    QFont f = font();
    f.setPixelSize(std::max(8, static_cast<int>(pt * 0.42)));
    f.setBold(true);
    p.setFont(f);
    p.setPen(QColor(70, 74, 80));
    p.drawText(can.adjusted(0, pt * 0.6, 0, 0), Qt::AlignHCenter | Qt::AlignTop,
               QStringLiteral("ESP32-WROOM-32"));
    f.setBold(false);
    f.setPixelSize(std::max(7, static_cast<int>(pt * 0.32)));
    p.setFont(f);
    p.drawText(can.adjusted(0, pt * 1.3, 0, 0), Qt::AlignHCenter | Qt::AlignTop,
               QStringLiteral("Wi-Fi · BT · 240 MHz"));

    // the USB-UART chip, the LED, the two buttons, the USB socket
    const QRectF chip(bd.center().x() - pt * 0.9, bd.top() + pt * 10.6, pt * 1.8, pt * 1.8);
    p.setPen(QPen(QColor(60, 60, 60), 1));
    p.setBrush(QColor(30, 30, 32));
    p.drawRect(chip);
    p.setPen(QColor(150, 150, 150));
    f.setPixelSize(std::max(6, static_cast<int>(pt * 0.26)));
    p.setFont(f);
    p.drawText(chip, Qt::AlignCenter, QStringLiteral("CP2102"));
    const bool led_on = [&] {
        const Use u = use_of(cfg_, 2);
        return u.pin && u.pin->mode == Mode::Out;
    }();
    const QPointF led(bd.center().x() + pt * 1.9, bd.top() + pt * 13.4);
    p.setPen(Qt::NoPen);
    p.setBrush(led_on ? mode_color(look_, Mode::Out) : QColor(90, 110, 160));
    p.drawRoundedRect(QRectF(led - QPointF(pt * 0.3, pt * 0.18), QSizeF(pt * 0.6, pt * 0.36)), 2,
                      2);
    for (const auto &[x, label] : {std::pair{bd.left() + pt * 2.6, QStringLiteral("EN")},
                                   std::pair{bd.right() - pt * 2.6, QStringLiteral("BOOT")}}) {
        const QRectF btn(x - pt * 0.65, bd.bottom() - pt * 2.6, pt * 1.3, pt * 1.3);
        p.setPen(QPen(QColor(90, 90, 90), 1));
        p.setBrush(QColor(200, 200, 205));
        p.drawRect(btn);
        p.setBrush(QColor(40, 40, 44));
        p.drawEllipse(btn.center(), pt * 0.4, pt * 0.4);
        p.setPen(QColor(220, 235, 228, 200));
        p.drawText(QRectF(btn.left() - pt, btn.top() - pt * 0.7, btn.width() + 2 * pt, pt * 0.6),
                   Qt::AlignCenter, label);
    }
    const QRectF usb(bd.center().x() - pt * 1.2, bd.bottom() - pt * 1.7, pt * 2.4, pt * 2.0);
    QLinearGradient steel(usb.topLeft(), usb.topRight());
    steel.setColorAt(0, QColor(150, 152, 158));
    steel.setColorAt(0.5, QColor(215, 217, 222));
    steel.setColorAt(1, QColor(150, 152, 158));
    p.setPen(QPen(QColor(110, 112, 118), 1));
    p.setBrush(steel);
    p.drawRoundedRect(usb, 2, 2);
    p.setPen(QColor(220, 235, 228, 160));
    p.drawText(QRectF(bd.left(), bd.top() + pt * 8.0, bd.width(), pt * 0.8), Qt::AlignCenter,
               q(b->title));

    // the pins: pads, silkscreen labels, tags outside
    QFont small = font();
    small.setPixelSize(std::max(8, static_cast<int>(pt * 0.36)));
    QFont tagf = font();
    tagf.setPixelSize(std::max(9, static_cast<int>(pt * 0.42)));
    const QFontMetricsF tm(tagf);
    for (int side = 0; side < 2; ++side) {
        const auto &pins = side ? b->right : b->left;
        for (std::size_t i = 0; i < pins.size(); ++i) {
            const esp32::HeaderPin &h = pins[i];
            const QPointF pad(side ? bd.right() - pt * 0.62 : bd.left() + pt * 0.62,
                              bd.top() + pt * (2.6 + static_cast<double>(i)));
            const bool gpio = h.gpio >= 0 && b->pin(h.gpio);
            const bool reserved = h.gpio >= 0 && !gpio;
            const Use u = gpio ? use_of(cfg_, h.gpio) : Use{};
            const QColor col = u.pin   ? mode_color(look_, u.pin->mode)
                               : u.bus ? bus_color(look_)
                                       : QColor();
            const bool sel = h.gpio >= 0 && h.gpio == selected_;
            const bool hov = h.gpio >= 0 && h.gpio == hover_;

            if (sel || hov) { // the row lights up
                QColor glow = col.isValid() ? col : qc(look_.text);
                glow.setAlpha(sel ? 60 : 30);
                p.setPen(Qt::NoPen);
                p.setBrush(glow);
                p.drawRoundedRect(QRectF(pad.x() - pt * 0.5, pad.y() - pt * 0.46, pt, pt * 0.92),
                                  pt * 0.46, pt * 0.46);
            }
            // the pad: a gold ring; filled with the colour of what it does
            p.setPen(QPen(QColor(214, 180, 96), pt * 0.1));
            p.setBrush(col.isValid() ? col : QColor(30, 30, 30));
            p.drawEllipse(pad, g.pad, g.pad);
            // its silkscreen name, inside the board
            p.setFont(small);
            p.setPen(QColor(226, 238, 232, reserved || !gpio ? 140 : 230));
            const QRectF lab(side ? pad.x() - pt * 1.75 : pad.x() + pt * 0.45, pad.y() - pt * 0.5,
                             pt * 1.3, pt);
            p.drawText(lab, (side ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter, q(h.label));

            // the tag outside: the port (or what the pin is), joined to the pad by a short lead
            QString text;
            QString kind;
            if (u.pin) {
                text = q(esp32::port_name(*u.pin));
                kind = mode_title(u.pin->mode);
            } else if (u.bus) {
                text = q(u.bus->name);
                kind = u.sda ? QStringLiteral("SDA") : QStringLiteral("SCL");
            } else if (reserved) {
                kind = QStringLiteral("link to Hydridae");
            } else if (gpio) {
                kind = QStringLiteral("GPIO %1").arg(h.gpio);
            } else {
                kind = q(h.label) == QStringLiteral("EN") ? QStringLiteral("reset") : QString();
            }
            const double lead = pt * 0.9;
            const double edge = side ? bd.right() + lead : bd.left() - lead;
            p.setFont(tagf);
            if (!text.isEmpty()) {
                const double tw =
                    tm.horizontalAdvance(text) + tm.horizontalAdvance(kind) + pt * 1.1;
                const QRectF tag(side ? edge : edge - tw, pad.y() - pt * 0.39, tw, pt * 0.78);
                p.setPen(QPen(col, 1.4));
                p.drawLine(QPointF(side ? bd.right() : bd.left(), pad.y()),
                           QPointF(side ? tag.left() : tag.right(), pad.y()));
                QColor fill = col;
                fill.setAlpha(sel ? 70 : 38);
                p.setBrush(fill);
                p.setPen(QPen(col, sel ? 2.0 : 1.2));
                p.drawRoundedRect(tag, tag.height() / 2, tag.height() / 2);
                p.setPen(qc(look_.text));
                p.drawText(tag.adjusted(pt * 0.4, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, text);
                QColor kc = col;
                p.setPen(kc);
                p.drawText(tag.adjusted(0, 0, -pt * 0.4, 0), Qt::AlignRight | Qt::AlignVCenter,
                           kind);
            } else if (!kind.isEmpty()) {
                p.setPen(reserved ? qc(look_.dim) : qc(look_.weak));
                const QRectF r(side ? edge : edge - pt * 5, pad.y() - pt * 0.5, pt * 5, pt);
                p.drawText(r, (side ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter, kind);
            }
        }
    }
}

void BoardView::mouseMoveEvent(QMouseEvent *e)
{
    const int g = gpio_at(e->position());
    if (g != hover_) {
        hover_ = g;
        setCursor(g >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void BoardView::mousePressEvent(QMouseEvent *e)
{
    e->accept(); // not through to the overlay (a click there closes it)
    if (e->button() != Qt::LeftButton)
        return;
    if (const int g = gpio_at(e->position()); g >= 0)
        Q_EMIT pin_clicked(g);
}

void BoardView::leaveEvent(QEvent *)
{
    hover_ = -1;
    update();
}

// ============================================================================ FirmwareDesigner

FirmwareDesigner::FirmwareDesigner(QWidget *host)
    : QWidget(host)
    , frame_(new QWidget(this))
{
    setObjectName(QStringLiteral("fwoverlay"));
    frame_->setObjectName(QStringLiteral("fwframe"));
    frame_->setAttribute(Qt::WA_StyledBackground, true);
    host->installEventFilter(this);
    frame_->installEventFilter(this); // a click on it stays in it
    setFocusPolicy(Qt::StrongFocus);

    auto *root = new QVBoxLayout(frame_);
    root->setContentsMargins(18, 12, 18, 12);
    root->setSpacing(10);

    // the header: what, where, the board's state; the actions
    auto *head = new QHBoxLayout;
    head->setSpacing(10);
    title_ = new QLabel(QStringLiteral("ESP32 firmware"), frame_);
    title_->setObjectName(QStringLiteral("fwtitle"));
    port_ = new QLabel(frame_);
    port_->setObjectName(QStringLiteral("fwweak"));
    dot_ = new QLabel(frame_);
    dot_->setFixedSize(10, 10);
    state_ = new QLabel(frame_);
    state_->setObjectName(QStringLiteral("fwweak"));
    head->addWidget(title_);
    head->addWidget(port_);
    head->addSpacing(8);
    head->addWidget(dot_);
    head->addWidget(state_);
    head->addStretch(1);
    revert_ = new QPushButton(QStringLiteral("Revert"), frame_);
    build_ = new QPushButton(QStringLiteral("Build"), frame_);
    flash_ = new QPushButton(QStringLiteral("⚡ Flash"), frame_);
    flash_->setObjectName(QStringLiteral("fwflash"));
    done_ = new QPushButton(QStringLiteral("Done"), frame_);
    revert_->setToolTip(QStringLiteral("Back to the node's firmware"));
    build_->setToolTip(QStringLiteral("Compile with PlatformIO (applies the changes)"));
    flash_->setToolTip(QStringLiteral("Compile and upload to the board (applies the changes)"));
    done_->setToolTip(QStringLiteral("Apply and close (Esc)"));
    for (auto *b : {revert_, build_, flash_, done_}) {
        b->setFixedHeight(28);
        b->setFocusPolicy(Qt::NoFocus);
        head->addWidget(b);
    }
    connect(revert_, &QPushButton::clicked, this, [this] { load_from_node(); });
    connect(build_, &QPushButton::clicked, this, [this] { build(false); });
    connect(flash_, &QPushButton::clicked, this, [this] { build(true); });
    connect(done_, &QPushButton::clicked, this, [this] { close_back(true); });
    root->addLayout(head);

    // the board on the left, the pin and the buses on the right
    auto *mid = new QHBoxLayout;
    mid->setSpacing(16);
    board_ = new BoardView(frame_);
    connect(board_, &BoardView::pin_clicked, this, [this](int g) { select_pin(g); });
    mid->addWidget(board_, 3);
    side_ = new QScrollArea(frame_);
    side_->setObjectName(QStringLiteral("fwside"));
    side_->setWidgetResizable(true);
    side_->setFrameShape(QFrame::NoFrame);
    side_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    side_->setMinimumWidth(330);
    mid->addWidget(side_, 2);
    root->addLayout(mid, 1);

    // the bottom: problems, progress, log
    auto *foot = new QHBoxLayout;
    foot->setSpacing(10);
    problems_ = new QLabel(frame_);
    problems_->setObjectName(QStringLiteral("fwproblems"));
    problems_->setWordWrap(true);
    problems_->setTextFormat(Qt::RichText);
    foot->addWidget(problems_, 1);
    phase_ = new QLabel(frame_);
    phase_->setObjectName(QStringLiteral("fwweak"));
    progress_ = new QProgressBar(frame_);
    progress_->setObjectName(QStringLiteral("fwprogress"));
    progress_->setTextVisible(false);
    progress_->setFixedSize(160, 6);
    progress_->hide();
    log_toggle_ = new QPushButton(QStringLiteral("Log ▸"), frame_);
    log_toggle_->setFixedHeight(24);
    log_toggle_->setFocusPolicy(Qt::NoFocus);
    foot->addWidget(phase_);
    foot->addWidget(progress_);
    foot->addWidget(log_toggle_);
    root->addLayout(foot);
    log_ = new QPlainTextEdit(frame_);
    log_->setObjectName(QStringLiteral("fwlog"));
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(400);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPixelSize(11);
    log_->setFont(mono);
    log_->setFixedHeight(150);
    log_->hide();
    root->addWidget(log_);
    connect(log_toggle_, &QPushButton::clicked, this, [this] {
        log_->setVisible(!log_->isVisible());
        log_toggle_->setText(log_->isVisible() ? QStringLiteral("Log ▾") : QStringLiteral("Log ▸"));
    });

    timer_.setInterval(150);
    connect(&timer_, &QTimer::timeout, this, [this] { refresh(); });
    hide();
}

void FirmwareDesigner::set_look(const editor::Look &look)
{
    look_ = look;
    board_->set_look(look);
    style();
    if (isVisible())
        rebuild_side();
}

void FirmwareDesigner::style()
{
    const QString accent = mode_color(look_, Mode::Out).name();
    frame_->setStyleSheet(
        QStringLiteral(
            "#fwframe { background: %1; border-top: 2px solid %2; border-bottom: 2px solid %2; }"
            "#fwtitle { font-size: 15px; font-weight: 600; color: %3; }"
            "#fwweak { color: %4; }"
            "#fwcaption { color: %4; font-size: 10px; letter-spacing: 1px; margin-top: 10px; }"
            "#fwpinhead { font-size: 18px; font-weight: 600; color: %3; }"
            "#fwproblems { color: %3; }"
            "#fwside, #fwside > QWidget > QWidget { background: transparent; }"
            "#fwflash { border: 1px solid %6; color: %6; font-weight: 600; }"
            "#fwflash:disabled { border-color: %5; color: %4; }"
            "#fwlog { background: %7; color: %3; border: 1px solid %5; }"
            "#fwprogress { background: %5; border: none; border-radius: 3px; }"
            "#fwprogress::chunk { background: %6; border-radius: 3px; }"
            "#buscard { border: 1px solid %5; border-radius: 6px; }"
            "#devrow { border-top: 1px solid %5; }"
            "#fwremove { padding: 0; border: none; font-size: 15px; color: %4; }"
            "#fwremove:hover { color: %3; }")
            .arg(qc(look_.panel).name(), qc(look_.rule).name(), qc(look_.text).name(),
                 qc(look_.weak).name(), qc(look_.border).name(), accent, qc(look_.bg).name()));
    update();
}

void FirmwareDesigner::open(editor::Editor &ed, NodeId id)
{
    ed_ = &ed;
    id_ = id;
    shown_log_.clear();
    shown_phase_.clear();
    log_->clear();
    load_from_node();
    style();
    place();
    show();
    raise();
    setFocus();
    timer_.start();
    refresh();
}

std::string FirmwareDesigner::node_json() const
{
    if (!ed_)
        return {};
    const protocol::NodeView *n = ed_->session().snapshot.node(id_);
    if (!n)
        return {};
    if (const auto it = n->attrs.find("code"); it != n->attrs.end()) {
        std::string text;
        if (const StringPtr *s = it->second.get_if<StringPtr>())
            text = *s ? **s : std::string();
        else
            text = to_string(it->second);
        if (auto c = esp32::parse_config(text))
            return esp32::to_json(*c);
        return text; // not a config: shown as default, applied over
    }
    return esp32::to_json(esp32::default_config());
}

void FirmwareDesigner::load_from_node()
{
    loaded_ = node_json();
    seen_ = loaded_;
    auto c = esp32::parse_config(loaded_);
    cfg_ = c ? *c : esp32::default_config();
    board_->set_config(&cfg_);
    if (selected_ < 0 && !cfg_.pins.empty())
        selected_ = cfg_.pins.front().gpio;
    board_->set_selected(selected_);
    changed(true);
}

esp32::PinConfig *FirmwareDesigner::selected_pin()
{
    for (auto &p : cfg_.pins)
        if (p.gpio == selected_)
            return &p;
    return nullptr;
}

void FirmwareDesigner::select_pin(int gpio)
{
    selected_ = gpio;
    board_->set_selected(gpio);
    rebuild_side();
}

void FirmwareDesigner::edit(const std::function<void(esp32::Config &)> &change, bool rebuild)
{
    change(cfg_);
    changed(rebuild);
}

void FirmwareDesigner::changed(bool rebuild)
{
    board_->update();
    if (rebuild && !rebuild_pending_) { // later: the button that asked may be what goes away
        rebuild_pending_ = true;
        QMetaObject::invokeMethod(
            this,
            [this] {
                rebuild_pending_ = false;
                rebuild_side();
            },
            Qt::QueuedConnection);
    }
    const auto problems = esp32::problems(cfg_);
    const auto warnings = esp32::warnings(cfg_);
    QStringList lines;
    if (problems.empty()) { // what the node gets
        const auto ch = esp32::channels(cfg_);
        const auto ins = std::ranges::count_if(ch, [](const auto &c) { return c.output; });
        const auto outs = static_cast<qsizetype>(ch.size()) - ins;
        lines << QStringLiteral("<span style='color:%1'>✓ the node gets %2 inlet%3 and %4 "
                                "outlet%5</span>")
                     .arg(qc(look_.weak).name())
                     .arg(ins)
                     .arg(ins == 1 ? "" : "s")
                     .arg(outs)
                     .arg(outs == 1 ? "" : "s");
    }
    for (const auto &s : problems)
        lines << QStringLiteral("<span style='color:%1'>✗ %2</span>")
                     .arg(qc(look_.data_error).name(), q(s).toHtmlEscaped());
    for (const auto &s : warnings)
        lines << QStringLiteral("<span style='color:%1'>⚠ %2</span>")
                     .arg(qc(look_.data_list).name(), q(s).toHtmlEscaped());
    problems_->setText(lines.join(QStringLiteral("<br>")));
    refresh();
}

bool FirmwareDesigner::apply()
{
    if (!ed_ || !esp32::problems(cfg_).empty())
        return false;
    const std::string now = esp32::to_json(cfg_);
    if (now != loaded_ && ed_->free()) {
        ed_->session().req(protocol::req::SetAttr{id_, "code", Value::string(now)});
        loaded_ = now;
    }
    return true;
}

void FirmwareDesigner::build(bool flash)
{
    if (!ed_ || !apply())
        return;
    ed_->session().widget_input(id_, Value::symbol(flash ? "flash" : "build"));
    log_->clear();
    shown_log_.clear();
    log_->show();
    log_toggle_->setText(QStringLiteral("Log ▾"));
}

void FirmwareDesigner::close_back(bool apply_it)
{
    if (!isVisible())
        return;
    if (apply_it)
        apply();
    timer_.stop();
    hide();
}

void FirmwareDesigner::refresh()
{
    if (!ed_ || !isVisible())
        return;
    const protocol::NodeView *n = ed_->session().snapshot.node(id_);
    if (!n) { // the node went away
        close_back(false);
        return;
    }
    // the node's firmware changed elsewhere (undo, another editor) while nothing is edited here;
    // what this window applied comes back as it was sent and changes nothing
    if (const std::string now = node_json(); now != seen_) {
        seen_ = now;
        if (now != loaded_ && esp32::to_json(cfg_) == loaded_) {
            load_from_node();
            return;
        }
    }

    port_->setText(n->args.empty() ? QStringLiteral("no port")
                                   : QStringLiteral("on %1").arg(
                                         q(to_string(n->args[0])).remove(QLatin1Char('"'))));
    std::string board = "absent", phase = "idle", log, status, pio;
    std::int64_t progress = -1;
    if (const auto it = ed_->session().ui_states.find(id_); it != ed_->session().ui_states.end())
        if (const DictPtr *d = it->second.get_if<DictPtr>(); d && *d) {
            const auto get = [&](const char *k) -> const Value * {
                const auto f = (*d)->find(Symbol::intern(k));
                return f == (*d)->end() ? nullptr : &f->second;
            };
            const auto text = [&](const char *k) {
                const Value *v = get(k);
                if (!v)
                    return std::string();
                if (const StringPtr *s = v->get_if<StringPtr>())
                    return *s ? **s : std::string();
                return to_string(*v);
            };
            board = text("board");
            phase = text("phase");
            log = text("log");
            status = text("status");
            pio = text("pio");
            if (const Value *v = get("progress"))
                progress = v->as_i64().value_or(-1);
        }
    const QColor dot = board == "ready"   ? qc(look_.data_number)
                       : board == "other" ? qc(look_.data_list)
                       : board == "open"  ? qc(look_.data_array)
                                          : qc(look_.dim);
    dot_->setStyleSheet(QStringLiteral("background: %1; border-radius: 5px;").arg(dot.name()));
    state_->setText(board == "ready" ? QStringLiteral("board ready")
                    : board == "other"
                        ? QStringLiteral("the board runs another firmware — flash it")
                    : board == "open" ? QStringLiteral("port open, waiting for the board")
                    : status.empty()  ? QStringLiteral("no board")
                                      : q(status));
    const bool busy = phase == "building" || phase == "flashing";
    const bool ok = esp32::problems(cfg_).empty();
    const bool can =
        ed_->session().can_operate() && (ed_->free() || esp32::to_json(cfg_) == loaded_);
    build_->setEnabled(ok && can && !busy && !pio.empty());
    flash_->setEnabled(ok && can && !busy && !pio.empty());
    revert_->setEnabled(esp32::to_json(cfg_) != loaded_);
    if (pio.empty() && !busy) {
        build_->setToolTip(QStringLiteral("PlatformIO not found: install it in the engine's Python "
                                          "venv (pip install platformio)"));
        flash_->setToolTip(build_->toolTip());
    }
    if (phase != shown_phase_) {
        shown_phase_ = phase;
        phase_->setText(phase == "building"   ? QStringLiteral("building…")
                        : phase == "flashing" ? QStringLiteral("flashing…")
                        : phase == "done"     ? QStringLiteral("✓ done")
                        : phase == "failed"   ? QStringLiteral("✗ failed")
                                              : QString());
        if (phase == "failed" && !log_->isVisible())
            log_toggle_->click();
    }
    progress_->setVisible(busy);
    if (busy) {
        if (progress < 0)
            progress_->setRange(0, 0); // going, not counted
        else {
            progress_->setRange(0, 100);
            progress_->setValue(static_cast<int>(progress));
        }
    }
    if (log != shown_log_) {
        QScrollBar *bar = log_->verticalScrollBar();
        const bool at_end = bar->value() >= bar->maximum() - 4;
        if (log.starts_with(shown_log_) && !shown_log_.empty())
            log_->appendPlainText(
                q(log.substr(shown_log_.size())).chopped(log.ends_with('\n') ? 1 : 0));
        else
            log_->setPlainText(q(log));
        shown_log_ = log;
        if (at_end)
            bar->setValue(bar->maximum());
    }
    const bool edit_ok = ed_->free();
    board_->setEnabled(true);
    if (side_->widget())
        side_->widget()->setEnabled(edit_ok);
}

// ---------------------------------------------------------------------------- the side panel

void FirmwareDesigner::rebuild_side()
{
    const int scroll = side_->verticalScrollBar()->value();
    auto *w = new QWidget;
    auto *lay = new QVBoxLayout(w);
    lay->setContentsMargins(0, 0, 8, 0);
    lay->setSpacing(6);
    add_pin_editor(lay);
    add_buses(lay);
    lay->addStretch(1);
    delete side_->takeWidget();
    side_->setWidget(w);
    side_->verticalScrollBar()->setValue(scroll);
    if (ed_)
        w->setEnabled(ed_->free());
}

void FirmwareDesigner::add_pin_editor(QVBoxLayout *lay)
{
    QWidget *host = side_; // parent for now; the layout reparents
    const esp32::Board *b = esp32::board(cfg_.board);
    if (!b)
        return;
    lay->addWidget(caption(host, QStringLiteral("PIN")));
    if (selected_ < 0 || !b->pin(selected_)) {
        auto *l = new QLabel(QStringLiteral("Pick a pin on the board."), host);
        l->setObjectName(QStringLiteral("fwweak"));
        lay->addWidget(l);
        return;
    }
    const esp32::PinCaps &caps = *b->pin(selected_);
    auto *head = new QLabel(QStringLiteral("GPIO %1").arg(selected_), host);
    head->setObjectName(QStringLiteral("fwpinhead"));
    lay->addWidget(head);
    auto *sub = new QLabel(caps_text(caps, header_label(*b, selected_)), host);
    sub->setObjectName(QStringLiteral("fwweak"));
    sub->setWordWrap(true);
    lay->addWidget(sub);

    const Use u = use_of(&cfg_, selected_);
    if (u.bus) {
        auto *l = new QLabel(
            QStringLiteral("%1 of the I2C bus “%2” (below).")
                .arg(u.sda ? QStringLiteral("SDA") : QStringLiteral("SCL"), q(u.bus->name)),
            host);
        l->setWordWrap(true);
        lay->addWidget(l);
        return;
    }

    // the modes: chips, in the colour of each, those the pin cannot do greyed out
    esp32::PinConfig *pin = selected_pin();
    const Mode mode = pin ? pin->mode : Mode::Off;
    auto *chips = new QWidget(host);
    chips->setObjectName(QStringLiteral("fwchips"));
    chips->setStyleSheet(QStringLiteral("#fwchips { background: transparent; }"));
    auto *grid = new QGridLayout(chips);
    grid->setContentsMargins(0, 6, 0, 6);
    grid->setSpacing(6);
    int k = 0;
    for (const Mode m : all_modes) {
        auto *btn = new QPushButton(mode_title(m), chips);
        btn->setCheckable(true);
        btn->setChecked(m == mode);
        btn->setEnabled(caps.can(m));
        btn->setFixedHeight(26);
        btn->setFocusPolicy(Qt::NoFocus);
        const QColor c = mode_color(look_, m);
        QColor fill = c;
        fill.setAlpha(60);
        btn->setStyleSheet(
            QStringLiteral("QPushButton { border: 1px solid %1; border-radius: 13px; padding: 2px "
                           "8px; }"
                           "QPushButton:checked { background: rgba(%2,%3,%4,%5); border: 2px solid "
                           "%6; font-weight: 600; }"
                           "QPushButton:disabled { border-color: transparent; color: %7; }")
                .arg(qc(look_.border).name())
                .arg(fill.red())
                .arg(fill.green())
                .arg(fill.blue())
                .arg(fill.alpha())
                .arg(c.name())
                .arg([this] {
                    QColor d = qc(look_.weak);
                    d.setAlpha(90);
                    return QStringLiteral("rgba(%1,%2,%3,%4)")
                        .arg(d.red())
                        .arg(d.green())
                        .arg(d.blue())
                        .arg(d.alpha());
                }()));
        if (!caps.can(m))
            btn->setToolTip(QStringLiteral("GPIO %1 cannot do this").arg(selected_));
        connect(btn, &QPushButton::clicked, this, [this, m] {
            const int g = selected_;
            edit([g, m](esp32::Config &cfg) {
                auto it = std::ranges::find(cfg.pins, g, &esp32::PinConfig::gpio);
                if (m == Mode::Off) {
                    if (it != cfg.pins.end())
                        cfg.pins.erase(it);
                    return;
                }
                if (it == cfg.pins.end()) {
                    esp32::PinConfig p;
                    p.gpio = g;
                    cfg.pins.push_back(p);
                    it = std::prev(cfg.pins.end());
                }
                it->mode = m;
                if (m == Mode::Servo && it->initial == 0)
                    it->initial = 90;
            });
        });
        grid->addWidget(btn, k / 4, k % 4);
        ++k;
    }
    lay->addWidget(chips);
    if (!pin)
        return;

    auto *form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignLeft);
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(6);
    const int g = pin->gpio;
    const auto with_pin = [this, g](auto fn) {
        return [this, g, fn](auto v) {
            edit(
                [&](esp32::Config &c) {
                    for (auto &p : c.pins)
                        if (p.gpio == g)
                            fn(p, v);
                },
                false);
        };
    };
    auto *name = new QLineEdit(q(pin->name), host);
    name->setPlaceholderText(q(std::format("{}{}", esp32::mode_name(pin->mode), g)));
    connect(name, &QLineEdit::textEdited, this, with_pin([](esp32::PinConfig &p, const QString &t) {
                p.name = t.trimmed().replace(QLatin1Char(' '), QLatin1Char('_')).toStdString();
            }));
    form->addRow(QStringLiteral("port"), name);

    const auto spin = [&](int lo, int hi, int v, const QString &suffix, auto setter) {
        auto *s = new QSpinBox(host);
        s->setRange(lo, hi);
        s->setValue(v);
        s->setSuffix(suffix);
        connect(s, &QSpinBox::valueChanged, this, with_pin(setter));
        return s;
    };
    const auto dspin = [&](double lo, double hi, double v, int dec, const QString &suffix,
                           auto setter) {
        auto *s = new QDoubleSpinBox(host);
        s->setRange(lo, hi);
        s->setDecimals(dec);
        s->setValue(v);
        s->setSuffix(suffix);
        connect(s, &QDoubleSpinBox::valueChanged, this, with_pin(setter));
        return s;
    };
    const auto check = [&](bool v, const QString &text, auto setter) {
        auto *c = new QCheckBox(text, host);
        c->setChecked(v);
        connect(c, &QCheckBox::toggled, this, with_pin(setter));
        return c;
    };
    switch (pin->mode) {
    case Mode::In: {
        auto *pull = new QComboBox(host);
        pull->addItems(
            {QStringLiteral("none"), QStringLiteral("pull-up"), QStringLiteral("pull-down")});
        pull->setCurrentIndex(static_cast<int>(pin->pull));
        pull->setEnabled(caps.pull);
        connect(pull, &QComboBox::currentIndexChanged, this,
                with_pin([](esp32::PinConfig &p, int i) { p.pull = static_cast<esp32::Pull>(i); }));
        form->addRow(QStringLiteral("pull"), pull);
        form->addRow(QStringLiteral("debounce"),
                     spin(0, 1000, pin->debounce_ms, QStringLiteral(" ms"),
                          [](esp32::PinConfig &p, int v) { p.debounce_ms = v; }));
        form->addRow(QString(), check(pin->invert, QStringLiteral("inverted (1 when low)"),
                                      [](esp32::PinConfig &p, bool v) { p.invert = v; }));
        break;
    }
    case Mode::Out:
        form->addRow(QString(), check(pin->invert, QStringLiteral("inverted (1 drives it low)"),
                                      [](esp32::PinConfig &p, bool v) { p.invert = v; }));
        form->addRow(QString(), check(pin->initial != 0, QStringLiteral("on at boot"),
                                      [](esp32::PinConfig &p, bool v) { p.initial = v ? 1 : 0; }));
        break;
    case Mode::Adc: {
        form->addRow(QStringLiteral("rate"),
                     dspin(0.1, 1000, pin->rate_hz, 1, QStringLiteral(" Hz"),
                           [](esp32::PinConfig &p, double v) { p.rate_hz = v; }));
        auto *units = new QComboBox(host);
        units->addItems(
            {QStringLiteral("0 … 1"), QStringLiteral("raw 0 … 4095"), QStringLiteral("volts")});
        units->setCurrentIndex(static_cast<int>(pin->units));
        connect(
            units, &QComboBox::currentIndexChanged, this,
            with_pin([](esp32::PinConfig &p, int i) { p.units = static_cast<esp32::Units>(i); }));
        form->addRow(QStringLiteral("value"), units);
        break;
    }
    case Mode::Touch:
        form->addRow(QStringLiteral("rate"),
                     dspin(0.1, 1000, pin->rate_hz, 1, QStringLiteral(" Hz"),
                           [](esp32::PinConfig &p, double v) { p.rate_hz = v; }));
        break;
    case Mode::Pwm:
        form->addRow(QStringLiteral("frequency"),
                     spin(1, 40000000, pin->pwm_freq, QStringLiteral(" Hz"),
                          [](esp32::PinConfig &p, int v) { p.pwm_freq = v; }));
        form->addRow(QStringLiteral("resolution"),
                     spin(1, 16, pin->pwm_bits, QStringLiteral(" bits"),
                          [](esp32::PinConfig &p, int v) { p.pwm_bits = v; }));
        form->addRow(QStringLiteral("at boot"),
                     dspin(0, 1, pin->initial, 2, QString(),
                           [](esp32::PinConfig &p, double v) { p.initial = v; }));
        break;
    case Mode::Dac:
        form->addRow(QStringLiteral("at boot"),
                     dspin(0, 1, pin->initial, 2, QStringLiteral(" × 3.3 V"),
                           [](esp32::PinConfig &p, double v) { p.initial = v; }));
        break;
    case Mode::Servo:
        form->addRow(QStringLiteral("at boot"),
                     dspin(0, 180, pin->initial, 0, QStringLiteral("°"),
                           [](esp32::PinConfig &p, double v) { p.initial = v; }));
        break;
    case Mode::Off:
        break;
    }
    lay->addLayout(form);
    const char *what = esp32::is_output(pin->mode) ? "an inlet: " : "an outlet: ";
    static constexpr std::array<const char *, 8> says{"",
                                                      "0 or 1 when it changes",
                                                      "0 or 1 sets it",
                                                      "the reading at its rate",
                                                      "the duty 0 … 1",
                                                      "0 … 1 is 0 … 3.3 V",
                                                      "the reading at its rate; lower when touched",
                                                      "the angle 0 … 180°"};
    auto *hint = new QLabel(
        QStringLiteral("The node gets %1%2.")
            .arg(QLatin1String(what), QLatin1String(says[static_cast<std::size_t>(pin->mode)])),
        host);
    hint->setObjectName(QStringLiteral("fwweak"));
    hint->setWordWrap(true);
    lay->addWidget(hint);
}

void FirmwareDesigner::add_buses(QVBoxLayout *lay)
{
    QWidget *host = side_;
    const esp32::Board *b = esp32::board(cfg_.board);
    if (!b)
        return;
    auto *capr = new QHBoxLayout;
    capr->addWidget(caption(host, QStringLiteral("I2C BUSES")));
    capr->addStretch(1);
    auto *add = new QPushButton(QStringLiteral("+ bus"), host);
    add->setFixedHeight(24);
    add->setFocusPolicy(Qt::NoFocus);
    add->setEnabled(cfg_.buses.size() < 2);
    connect(add, &QPushButton::clicked, this, [this] {
        edit([](esp32::Config &c) {
            // the first pair of pins nobody uses: the usual ones, then others
            for (const auto &[sda, scl] : {std::pair{21, 22}, {33, 32}, {18, 19}, {16, 17}}) {
                if (use_of(&c, sda).pin || use_of(&c, sda).bus || use_of(&c, scl).pin ||
                    use_of(&c, scl).bus)
                    continue;
                esp32::BusConfig bus;
                bus.name = c.buses.empty() ? "i2c" : "i2c" + std::to_string(c.buses.size());
                bus.sda = sda;
                bus.scl = scl;
                c.buses.push_back(bus);
                return;
            }
        });
    });
    capr->addWidget(add);
    lay->addLayout(capr);
    if (cfg_.buses.empty()) {
        auto *l = new QLabel(
            QStringLiteral(
                "Two pins of the board talking to sensors: add a bus, then sensors on it."),
            host);
        l->setObjectName(QStringLiteral("fwweak"));
        l->setWordWrap(true);
        lay->addWidget(l);
    }

    // the pins a bus can use: both directions
    std::vector<int> pins;
    for (const esp32::PinCaps &c : b->pins)
        if (c.input && c.output)
            pins.push_back(c.gpio);

    for (std::size_t bi = 0; bi < cfg_.buses.size(); ++bi) {
        const esp32::BusConfig &bus = cfg_.buses[bi];
        auto *card = new QFrame(host);
        card->setObjectName(QStringLiteral("buscard"));
        auto *cl = new QVBoxLayout(card);
        cl->setContentsMargins(10, 8, 10, 8);
        cl->setSpacing(6);
        const auto with_bus = [this, bi](auto fn, bool rebuild = false) {
            return [this, bi, fn, rebuild](auto v) {
                edit(
                    [&](esp32::Config &c) {
                        if (bi < c.buses.size())
                            fn(c.buses[bi], v);
                    },
                    rebuild);
            };
        };

        auto *row = new QHBoxLayout;
        auto *dot = new QLabel(card);
        dot->setFixedSize(10, 10);
        dot->setStyleSheet(
            QStringLiteral("background: %1; border-radius: 5px;").arg(bus_color(look_).name()));
        row->addWidget(dot);
        auto *name = new QLineEdit(q(bus.name), card);
        connect(name, &QLineEdit::textEdited, this,
                with_bus([](esp32::BusConfig &b2, const QString &t) {
                    b2.name = t.trimmed().toStdString();
                }));
        row->addWidget(name, 1);
        auto *rm = new QPushButton(QStringLiteral("×"), card);
        rm->setObjectName(QStringLiteral("fwremove"));
        rm->setFixedSize(24, 24);
        rm->setToolTip(QStringLiteral("Remove the bus and its sensors"));
        connect(rm, &QPushButton::clicked, this, [this, bi] {
            edit([bi](esp32::Config &c) {
                if (bi < c.buses.size())
                    c.buses.erase(c.buses.begin() + static_cast<std::ptrdiff_t>(bi));
            });
        });
        row->addWidget(rm);
        cl->addLayout(row);

        auto *pinrow = new QHBoxLayout;
        const auto pin_box = [&](int value, auto setter) {
            auto *box = new QComboBox(card);
            for (const int g : pins)
                box->addItem(QStringLiteral("GPIO %1").arg(g), g);
            box->setCurrentIndex(box->findData(value));
            connect(box, &QComboBox::activated, this, [this, box, bi, setter](int i) {
                const int g = box->itemData(i).toInt();
                edit([&](esp32::Config &c) {
                    if (bi < c.buses.size())
                        setter(c.buses[bi], g);
                });
            });
            return box;
        };
        pinrow->addWidget(new QLabel(QStringLiteral("SDA"), card));
        pinrow->addWidget(pin_box(bus.sda, [](esp32::BusConfig &b2, int g) { b2.sda = g; }), 1);
        pinrow->addWidget(new QLabel(QStringLiteral("SCL"), card));
        pinrow->addWidget(pin_box(bus.scl, [](esp32::BusConfig &b2, int g) { b2.scl = g; }), 1);
        auto *clock = new QComboBox(card);
        for (const int hz : {100000, 400000, 1000000})
            clock->addItem(hz >= 1000000 ? QStringLiteral("1 MHz")
                                         : QStringLiteral("%1 kHz").arg(hz / 1000),
                           hz);
        if (clock->findData(bus.freq) < 0)
            clock->addItem(QStringLiteral("%1 Hz").arg(bus.freq), bus.freq);
        clock->setCurrentIndex(clock->findData(bus.freq));
        connect(clock, &QComboBox::activated, this, [this, clock, bi](int i) {
            const int hz = clock->itemData(i).toInt();
            edit(
                [&](esp32::Config &c) {
                    if (bi < c.buses.size())
                        c.buses[bi].freq = hz;
                },
                false);
        });
        pinrow->addWidget(clock, 1);
        cl->addLayout(pinrow);

        for (std::size_t di = 0; di < bus.devices.size(); ++di) {
            const esp32::DeviceConfig &d = bus.devices[di];
            const esp32::SensorType *t = esp32::sensor_type(d.type);
            auto *dev = new QFrame(card);
            dev->setObjectName(QStringLiteral("devrow"));
            auto *dl = new QGridLayout(dev);
            dl->setContentsMargins(0, 6, 0, 0);
            dl->setHorizontalSpacing(6);
            dl->setVerticalSpacing(4);
            const auto with_dev = [this, bi, di](auto fn, bool rebuild) {
                return [this, bi, di, fn, rebuild](auto v) {
                    edit(
                        [&](esp32::Config &c) {
                            if (bi < c.buses.size() && di < c.buses[bi].devices.size())
                                fn(c.buses[bi].devices[di], v);
                        },
                        rebuild);
                };
            };
            auto *type = new QComboBox(dev);
            for (const esp32::SensorType &st : esp32::sensor_types())
                type->addItem(q(st.title), q(st.id));
            type->setCurrentIndex(type->findData(q(d.type)));
            connect(type, &QComboBox::activated, this,
                    [type, f = with_dev(
                               [](esp32::DeviceConfig &dc, const QString &id) {
                                   dc.type = id.toStdString();
                                   dc.addr = -1;
                               },
                               true)](int i) { f(type->itemData(i).toString()); });
            dl->addWidget(type, 0, 0, 1, 3);
            auto *rmd = new QPushButton(QStringLiteral("×"), dev);
            rmd->setObjectName(QStringLiteral("fwremove"));
            rmd->setToolTip(QStringLiteral("Remove the sensor"));
            rmd->setFixedSize(24, 24);
            connect(rmd, &QPushButton::clicked, this, [this, bi, di] {
                edit([bi, di](esp32::Config &c) {
                    if (bi < c.buses.size() && di < c.buses[bi].devices.size())
                        c.buses[bi].devices.erase(c.buses[bi].devices.begin() +
                                                  static_cast<std::ptrdiff_t>(di));
                });
            });
            dl->addWidget(rmd, 0, 3);
            auto *dname = new QLineEdit(q(d.name), dev);
            dname->setPlaceholderText(t ? q(t->id) : QString());
            connect(
                dname, &QLineEdit::textEdited, this,
                with_dev(
                    [](esp32::DeviceConfig &dc, const QString &s) {
                        dc.name =
                            s.trimmed().replace(QLatin1Char(' '), QLatin1Char('_')).toStdString();
                    },
                    false));
            dl->addWidget(dname, 1, 0);
            auto *addr = new QComboBox(dev);
            if (t)
                for (const int a : t->addrs)
                    addr->addItem(QString::asprintf("0x%02X", a), a);
            addr->setCurrentIndex(addr->findData(d.addr < 0 && t ? t->addr : d.addr));
            connect(addr, &QComboBox::activated, this,
                    [addr, f = with_dev([](esp32::DeviceConfig &dc, int a) { dc.addr = a; },
                                        false)](int i) { f(addr->itemData(i).toInt()); });
            dl->addWidget(addr, 1, 1);
            auto *rate = new QDoubleSpinBox(dev);
            rate->setRange(0.1, 200);
            rate->setDecimals(1);
            rate->setSuffix(QStringLiteral(" Hz"));
            rate->setValue(d.rate_hz);
            connect(rate, &QDoubleSpinBox::valueChanged, this,
                    with_dev([](esp32::DeviceConfig &dc, double v) { dc.rate_hz = v; }, false));
            dl->addWidget(rate, 1, 2, 1, 2);
            if (t) {
                QStringList outs;
                for (std::size_t f = 0; f < t->fields.size(); ++f)
                    outs << QStringLiteral("%1.%2 (%3)")
                                .arg(d.name.empty() ? q(t->id) : q(d.name), q(t->fields[f]),
                                     q(t->units[f]));
                auto *o = new QLabel(QStringLiteral("→ ") + outs.join(QStringLiteral(", ")), dev);
                o->setObjectName(QStringLiteral("fwweak"));
                o->setWordWrap(true);
                dl->addWidget(o, 2, 0, 1, 4);
            }
            cl->addWidget(dev);
        }
        auto *adds = new QPushButton(QStringLiteral("+ sensor"), card);
        adds->setFixedHeight(24);
        adds->setFocusPolicy(Qt::NoFocus);
        connect(adds, &QPushButton::clicked, this, [this, bi] {
            edit([bi](esp32::Config &c) {
                if (bi >= c.buses.size())
                    return;
                // the first sensor type with a free address
                for (const esp32::SensorType &st : esp32::sensor_types())
                    for (const int a : st.addrs) {
                        const bool taken = std::ranges::any_of(c.buses[bi].devices, [&](auto &d) {
                            const esp32::SensorType *t2 = esp32::sensor_type(d.type);
                            return (d.addr < 0 && t2 ? t2->addr : d.addr) == a;
                        });
                        if (taken)
                            continue;
                        esp32::DeviceConfig d;
                        d.type = std::string(st.id);
                        d.addr = a == st.addr ? -1 : a;
                        c.buses[bi].devices.push_back(d);
                        return;
                    }
            });
        });
        cl->addWidget(adds, 0, Qt::AlignLeft);
        lay->addWidget(card);
    }
}

// ---------------------------------------------------------------------------- the overlay

void FirmwareDesigner::place()
{
    if (!parentWidget())
        return;
    setGeometry(parentWidget()->rect());
    const QSize s = size();
    const int w = std::max(860, s.width() * 17 / 20), h = std::max(560, s.height() * 17 / 20);
    frame_->setGeometry((s.width() - std::min(w, s.width())) / 2,
                        (s.height() - std::min(h, s.height())) / 2, std::min(w, s.width()),
                        std::min(h, s.height()));
}

void FirmwareDesigner::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    QColor dim = qc(look_.bg);
    dim.setAlpha(170);
    p.fillRect(rect(), dim);
}

void FirmwareDesigner::mousePressEvent(QMouseEvent *e)
{
    e->accept();
    close_back(true); // outside the frame: done
}

void FirmwareDesigner::resizeEvent(QResizeEvent *)
{
    place();
}

void FirmwareDesigner::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape) {
        close_back(true);
        return;
    }
    QWidget::keyPressEvent(e);
}

bool FirmwareDesigner::eventFilter(QObject *o, QEvent *e)
{
    if (o == parentWidget() && e->type() == QEvent::Resize && isVisible())
        place();
    if (o == frame_ && e->type() == QEvent::MouseButtonPress)
        return true;
    return false;
}

} // namespace hy::editor_widgets

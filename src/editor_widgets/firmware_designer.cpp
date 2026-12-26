#include "hy/editor_widgets/firmware_designer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

#include <QAbstractSpinBox>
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
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QStandardItemModel>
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

/// What a GPIO is used for: a pin of the config, a pin of a bus (its role: SDA, STEP…), or
/// nothing.
struct Use
{
    const esp32::PinConfig *pin = nullptr;
    const esp32::BusConfig *bus = nullptr;
    QString role;
};

Use use_of(const esp32::Config *c, int gpio)
{
    Use u;
    if (!c)
        return u;
    for (const auto &p : c->pins)
        if (p.gpio == gpio && p.mode != Mode::Off)
            u.pin = &p;
    for (const auto &b : c->buses) {
        const auto is = [&](int g, const char *role) {
            if (g < 0 || g != gpio)
                return;
            u.bus = &b;
            u.role = QLatin1String(role);
        };
        if (b.kind == "stepper") {
            is(b.step, "STEP");
            is(b.dir, "DIR");
            is(b.en, "EN");
            is(b.home, "HOME");
        } else if (b.kind == "hx711") {
            is(b.dout, "DOUT");
            is(b.sck, "SCK");
        } else if (b.kind == "uart") {
            is(b.tx, "TX");
            is(b.rx, "RX");
        } else {
            is(b.sda, "SDA");
            is(b.scl, "SCL");
        }
    }
    return u;
}

QString caps_text(const esp32::Board &b, const esp32::PinCaps &c, std::string_view label)
{
    QStringList parts;
    parts << q(label);
    if (c.adc && b.family == esp32::Family::Rp2) // one ADC: its channel is in the note
        parts << QStringLiteral("ADC");
    else if (c.adc)
        parts << QStringLiteral("ADC%1").arg(c.adc);
    if (c.dac)
        parts << QStringLiteral("DAC");
    if (c.touch >= 0)
        parts << QStringLiteral("touch T%1").arg(c.touch);
    if (c.timer > 0)
        parts << (b.family == esp32::Family::Rp2 ? q(b.pwm_name(c))
                                                 : QStringLiteral("PWM ") + q(b.pwm_name(c)));
    if (!c.note.empty())
        parts << q(c.note);
    return parts.join(QStringLiteral(" · "));
}

std::string_view header_label(const esp32::Board &b, int gpio)
{
    for (const auto *side : {&b.left, &b.right, &b.bottom, &b.onboard})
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

namespace {

const esp32::Board *board_of(const esp32::Config *c)
{
    return c ? esp32::board(c->board) : &esp32::default_board();
}

/// A pin the patch can have: on the board, not taken by the link (the S3's depends on the config).
bool usable(const esp32::Config *c, const esp32::Board *b, int gpio)
{
    return b && gpio >= 0 && b->pin(gpio) &&
           !(c && std::ranges::contains(esp32::link_pins(*c), gpio)) &&
           !std::ranges::contains(b->reserved, gpio);
}

/// A development board on headers (the Black Pill, the Pico 2), not a module's castellated pads.
bool is_pill(const esp32::Board *b)
{
    return b && b->on_headers();
}

} // namespace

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
    if (is_pill(board_of(cfg_))) {
        // the Black Pill is 53 × 21 mm (21 × 8.2 pitches of 2.54 mm), the Pico 2 51 × 21 mm:
        // drawn wider, so that the names of the pins clear the parts between the headers; tags go
        // out of the long sides
        const float side_tags = 155, bottom_tags = 70;
        const float pitch =
            std::clamp(std::min((static_cast<float>(height()) - 30.0f - bottom_tags) / 24.6f,
                                (static_cast<float>(width()) - 2 * side_tags) / 11.0f),
                       12.0f, 30.0f);
        const float w = pitch * 11.0f, h = pitch * 24.0f;
        Geo g;
        g.pitch = pitch;
        g.pad = pitch * 0.34f;
        g.board = QRectF((width() - static_cast<double>(w)) / 2.0,
                         (height() - static_cast<double>(h) - bottom_tags) / 2.0 + 20, w, h);
        return g;
    }
    // the WROOM-32 is 18 × 25.5 mm (14.2 × 20 pitches of 1.27 mm), drawn a little longer so that
    // the names of the bottom pads clear those of the sides; tags go out of three sides
    const float side_tags = 155, bottom_tags = 125;
    const float pitch =
        std::clamp(std::min((static_cast<float>(height()) - 20.0f - bottom_tags) / 22.3f,
                            (static_cast<float>(width()) - 2 * side_tags) / 14.2f),
                   12.0f, 28.0f);
    const float w = pitch * 14.2f, h = pitch * 21.8f;
    Geo g;
    g.pitch = pitch;
    g.pad = pitch * 0.30f;
    g.board = QRectF((width() - static_cast<double>(w)) / 2.0,
                     (height() - static_cast<double>(h) - bottom_tags) / 2.0 + 10, w, h);
    return g;
}

std::vector<BoardView::Pad> BoardView::pads() const
{
    std::vector<Pad> out;
    const esp32::Board *b = board_of(cfg_);
    if (!b)
        return out;
    const Geo g = geo();
    const QRectF &m = g.board;
    const bool pill = is_pill(b);
    // the module's pads are on its edge; the pill's headers a little inside
    const double inset = pill ? g.pitch * 0.9 : 0, first = pill ? 1.5 : 5.6;
    for (int side = 0; side < 2; ++side) {
        const auto &list = side ? b->right : b->left;
        for (std::size_t i = 0; i < list.size(); ++i)
            out.push_back({list[i],
                           QPointF(side ? m.right() - inset : m.left() + inset,
                                   m.top() + g.pitch * (first + static_cast<double>(i))),
                           side});
    }
    const double n = static_cast<double>(b->bottom.size());
    for (std::size_t i = 0; i < b->bottom.size(); ++i)
        out.push_back({b->bottom[i],
                       QPointF(m.center().x() + g.pitch * (static_cast<double>(i) - (n - 1) / 2),
                               m.bottom() - inset),
                       2});
    // on the board itself (the Pico's LED): by the top left corner, its tag out to the left above
    // the header's
    for (std::size_t i = 0; i < b->onboard.size(); ++i)
        out.push_back({b->onboard[i],
                       QPointF(m.left() + inset + g.pitch * (1.6 + static_cast<double>(i)),
                               m.top() + g.pitch * 0.45),
                       0});
    return out;
}

std::optional<QPointF> BoardView::pad_of(int gpio) const
{
    for (const Pad &p : pads())
        if (p.h.gpio == gpio)
            return p.at;
    return std::nullopt;
}

int BoardView::gpio_at(QPointF p) const
{
    const esp32::Board *b = board_of(cfg_);
    if (!b)
        return -1;
    const Geo g = geo();
    for (const Pad &pad : pads()) {
        if (!usable(cfg_, b, pad.h.gpio))
            continue;
        // the pad, its label inside and the tag outside: one row (a column at the bottom)
        bool hit = false;
        if (pad.side == 2)
            hit = std::abs(p.x() - pad.at.x()) < g.pitch / 2 && p.y() >= pad.at.y() - g.pitch * 2.6;
        else if (std::abs(p.y() - pad.at.y()) < g.pitch / 2)
            hit = pad.side ? p.x() >= pad.at.x() - g.pitch * 3 : p.x() <= pad.at.x() + g.pitch * 3;
        if (hit)
            return pad.h.gpio;
    }
    return -1;
}

void BoardView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const esp32::Board *b = board_of(cfg_);
    if (!b)
        return;
    const Geo g = geo();
    const QRectF m = g.board;
    const double pt = g.pitch;
    const QColor gold(214, 180, 96);
    const bool pill = is_pill(b);
    if (b->family == esp32::Family::Rp2)
        paint_pico(p);
    else if (pill)
        paint_pill(p);
    else {
        // the module's PCB: near black, the antenna's meander on its top end
        const QColor pcb(26, 30, 38);
        p.setPen(QPen(pcb.lighter(190), 1.2));
        p.setBrush(pcb);
        p.drawRoundedRect(m, pt * 0.25, pt * 0.25);
        {
            QPainterPath ant;
            const double y0 = m.top() + pt * 0.9, y1 = m.top() + pt * 3.6;
            double x = m.left() + pt * 1.6;
            ant.moveTo(m.left() + pt * 1.6, m.top() + pt * 4.6);
            ant.lineTo(x, y1);
            bool up = true;
            while (x + pt * 1.1 < m.right() - pt * 1.2) {
                ant.lineTo(x, up ? y0 : y1);
                x += pt * 1.1;
                ant.lineTo(x, up ? y0 : y1);
                up = !up;
            }
            p.setPen(QPen(gold, pt * 0.22, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(ant);
        }

        // the shielding can over the chip and the flash
        const QRectF can(m.left() + pt * 1.15, m.top() + pt * 5.0, m.width() - pt * 2.3,
                         m.height() - pt * 5.85);
        QLinearGradient metal(can.topLeft(), can.bottomRight());
        metal.setColorAt(0, QColor(226, 229, 233));
        metal.setColorAt(0.55, QColor(188, 192, 198));
        metal.setColorAt(1, QColor(160, 164, 170));
        p.setPen(QPen(QColor(120, 124, 130), 1));
        p.setBrush(metal);
        p.drawRoundedRect(can, 2, 2);
        QFont f = font();
        f.setPixelSize(std::max(9, static_cast<int>(pt * 0.62)));
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(70, 74, 80));
        const QRectF mid(can.left() + pt * 2.6, can.top(), can.width() - pt * 5.2, can.height());
        p.drawText(mid.adjusted(0, pt * 3.2, 0, 0), Qt::AlignHCenter | Qt::AlignTop, q(b->title));
        f.setBold(false);
        f.setPixelSize(std::max(8, static_cast<int>(pt * 0.42)));
        p.setFont(f);
        p.drawText(mid.adjusted(0, pt * 4.3, 0, 0), Qt::AlignHCenter | Qt::AlignTop, q(b->maker));
        p.drawText(mid.adjusted(0, pt * 5.0, 0, 0), Qt::AlignHCenter | Qt::AlignTop, q(b->specs));
    }

    // the pads: castellated, half outside the edge; their names on the can; tags outside
    QFont small = font();
    small.setPixelSize(std::max(8, static_cast<int>(pt * 0.42)));
    QFont tagf = font();
    tagf.setPixelSize(std::max(9, static_cast<int>(pt * 0.48)));
    const QFontMetricsF tm(tagf);
    for (const Pad &pad : pads()) {
        const esp32::HeaderPin &h = pad.h;
        const bool gpio = usable(cfg_, b, h.gpio);
        const bool reserved = h.gpio >= 0 && !gpio;
        const Use u = gpio ? use_of(cfg_, h.gpio) : Use{};
        const QColor col = u.pin   ? mode_color(look_, u.pin->mode)
                           : u.bus ? bus_color(look_)
                                   : QColor();
        const bool sel = h.gpio >= 0 && h.gpio == selected_;
        const bool hov = h.gpio >= 0 && h.gpio == hover_;

        // draw as on the right side: x outward along the edge's normal, y along the edge
        p.save();
        p.translate(pad.at);
        if (pad.side == 0)
            p.scale(-1, 1);
        else if (pad.side == 2)
            p.rotate(90);
        const bool mirrored = pad.side == 0;
        const auto text_rect = [&](QRectF r) { // text upright on the left side
            return mirrored ? QRectF(-r.right(), r.top(), r.width(), r.height()) : r;
        };

        if (sel || hov) {
            QColor glow = col.isValid() ? col : qc(look_.text);
            glow.setAlpha(sel ? 70 : 35);
            p.setPen(Qt::NoPen);
            p.setBrush(glow);
            p.drawRoundedRect(QRectF(-pt * 2.6, -pt * 0.46, pt * 3.1, pt * 0.92), pt * 0.3,
                              pt * 0.3);
        }
        // the pad: gold, the half hole at the edge (the pill: a through hole); filled with what it
        // does
        p.setPen(Qt::NoPen);
        p.setBrush(gold);
        if (pill)
            p.drawEllipse(QPointF(0, 0), g.pad * 1.15, g.pad * 1.15);
        else
            p.drawRoundedRect(QRectF(-pt * 0.75, -pt * 0.26, pt * 0.95, pt * 0.52), pt * 0.1,
                              pt * 0.1);
        p.setBrush(col.isValid() ? col : QColor(40, 40, 40));
        p.drawEllipse(QPointF(0, 0), g.pad * 0.75, g.pad * 0.75);

        // the tag outside
        QString text, kind;
        if (u.pin) {
            text = q(esp32::port_name(*cfg_, *u.pin));
            kind = mode_title(u.pin->mode);
        } else if (u.bus) {
            text = q(u.bus->name);
            kind = u.role;
        } else if (cfg_ && std::ranges::contains(esp32::link_pins(*cfg_), h.gpio)) {
            kind =
                pill ? QStringLiteral("USB: link to Hydridae") : QStringLiteral("link to Hydridae");
        } else if (reserved) {
            kind = pill ? QStringLiteral("32 kHz crystal") : QStringLiteral("flash");
        } else if (gpio) {
            kind = q(b->pin_name(h.gpio));
        } else if (h.label == "EN" || h.label == "R" || h.label == "RUN") {
            kind = QStringLiteral("reset");
        } else if (h.label == "VB") {
            kind = QStringLiteral("battery (RTC)");
        }
        const double lead = pill ? pt * 1.6 : pt * 0.9;
        p.setFont(tagf);
        if (mirrored) // text must read left to right: undo the mirror for it
            p.scale(-1, 1);
        if (!text.isEmpty()) {
            const double tw = tm.horizontalAdvance(text) + tm.horizontalAdvance(kind) + pt * 1.3;
            QRectF tag(lead, -pt * 0.4, tw, pt * 0.8);
            if (mirrored)
                tag.moveRight(-lead);
            p.setPen(QPen(col, 1.4));
            p.drawLine(QPointF(mirrored ? -pt * 0.2 : pt * 0.2, 0),
                       QPointF(mirrored ? tag.right() : tag.left(), 0));
            QColor fill = col;
            fill.setAlpha(sel ? 70 : 38);
            p.setBrush(fill);
            p.setPen(QPen(col, sel ? 2.0 : 1.2));
            p.drawRoundedRect(tag, tag.height() / 2, tag.height() / 2);
            p.setPen(qc(look_.text));
            p.drawText(tag.adjusted(pt * 0.45, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, text);
            p.setPen(col);
            p.drawText(tag.adjusted(0, 0, -pt * 0.45, 0), Qt::AlignRight | Qt::AlignVCenter, kind);
        } else if (!kind.isEmpty()) {
            p.setPen(reserved ? qc(look_.dim) : qc(look_.weak));
            const QRectF r = mirrored ? QRectF(-lead - pt * 6, -pt * 0.5, pt * 6, pt)
                                      : QRectF(lead, -pt * 0.5, pt * 6, pt);
            p.drawText(r, (mirrored ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter, kind);
        }
        // its name inside, on the module (the pill: white silkscreen next to the hole)
        p.setFont(small);
        if (pill)
            p.setPen(QColor(230, 232, 236, reserved || !gpio ? 140 : 235));
        else
            p.setPen(QColor(55, 58, 64, reserved || !gpio ? 150 : 255));
        const QRectF lab = text_rect(pill ? QRectF(-pt * 2.35, -pt * 0.5, pt * 1.6, pt)
                                          : QRectF(-pt * 3.1, -pt * 0.5, pt * 1.85, pt));
        if (pad.side == 2 && pill) // the SWD header: the name above the pin
            p.drawText(QRectF(-pt * 2.0, -pt * 0.5, pt * 1.3, pt),
                       Qt::AlignRight | Qt::AlignVCenter, q(h.label));
        else if (pad.side == 2) // the bottom: the name reads down to the pad, on the can
            p.drawText(QRectF(-pt * 2.85, -pt * 0.5, pt * 1.9, pt),
                       Qt::AlignRight | Qt::AlignVCenter, q(h.label));
        else
            p.drawText(lab, (mirrored ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter,
                       q(h.label));
        p.restore();
    }
}

void BoardView::paint_pill(QPainter &p) const
{
    const Geo g = geo();
    const QRectF m = g.board;
    const double pt = g.pitch;

    // the PCB: black, the WeAct way; a thin rule along the headers
    const QColor pcb(22, 24, 28);
    p.setPen(QPen(pcb.lighter(220), 1.2));
    p.setBrush(pcb);
    p.drawRoundedRect(m, pt * 0.45, pt * 0.45);
    p.setPen(QPen(QColor(230, 232, 236, 60), 1));
    p.setBrush(Qt::NoBrush);
    for (const double x : {m.left() + pt * 0.9, m.right() - pt * 0.9})
        p.drawRoundedRect(QRectF(x - pt * 0.5, m.top() + pt * 0.95, pt, pt * 20.1), pt * 0.2,
                          pt * 0.2);
    // the SWD header at the bottom end
    p.drawRoundedRect(QRectF(m.center().x() - pt * 2.05, m.bottom() - pt * 1.4, pt * 4.1, pt),
                      pt * 0.2, pt * 0.2);

    // USB-C at the top, over the edge
    const QRectF usb(m.center().x() - pt * 1.7, m.top() - pt * 0.7, pt * 3.4, pt * 2.6);
    QLinearGradient metal(usb.topLeft(), usb.bottomRight());
    metal.setColorAt(0, QColor(226, 229, 233));
    metal.setColorAt(1, QColor(150, 154, 160));
    p.setPen(QPen(QColor(120, 124, 130), 1));
    p.setBrush(metal);
    p.drawRoundedRect(usb, pt * 0.5, pt * 0.5);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(60, 62, 68));
    p.drawRoundedRect(usb.adjusted(pt * 0.5, pt * 0.25, -pt * 0.5, -pt * 1.9), pt * 0.15,
                      pt * 0.15);

    QFont f = font();
    f.setPixelSize(std::max(8, static_cast<int>(pt * 0.40)));
    p.setFont(f);
    // the buttons: BOOT0, NRST under the connector, KEY lower
    const auto button = [&](QPointF c, const QString &name) {
        const QRectF body(c.x() - pt * 0.75, c.y() - pt * 0.55, pt * 1.5, pt * 1.1);
        p.setPen(QPen(QColor(150, 154, 160), 1));
        p.setBrush(QColor(200, 203, 208));
        p.drawRoundedRect(body, pt * 0.12, pt * 0.12);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(40, 42, 46));
        p.drawEllipse(c, pt * 0.32, pt * 0.32);
        p.setPen(QColor(230, 232, 236, 220));
        p.drawText(QRectF(c.x() - pt * 1.5, body.bottom(), pt * 3, pt * 0.7),
                   Qt::AlignHCenter | Qt::AlignTop, name);
    };
    button(QPointF(m.center().x() - pt * 1.15, m.top() + pt * 3.2), QStringLiteral("BOOT0"));
    button(QPointF(m.center().x() + pt * 1.15, m.top() + pt * 3.2), QStringLiteral("NRST"));
    button(QPointF(m.center().x(), m.top() + pt * 16.6), QStringLiteral("KEY"));

    // the LED on PC13, by its pin
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(90, 150, 255));
    p.drawRoundedRect(QRectF(m.left() + pt * 2.75, m.top() + pt * 1.25, pt * 0.4, pt * 0.7),
                      pt * 0.08, pt * 0.08);

    // the chip, turned 45° as on the board
    p.save();
    p.translate(m.center().x(), m.top() + pt * 9.4);
    p.rotate(45);
    const double c = pt * 2.4;
    p.setPen(QPen(QColor(170, 174, 180), pt * 0.08));
    for (int k = 0; k < 12; ++k) { // its pads, three a side shown as a comb
        const double o = -c / 2 + c * (k % 12 + 0.5) / 12;
        p.drawLine(QPointF(o, -c / 2 - pt * 0.15), QPointF(o, -c / 2));
        p.drawLine(QPointF(o, c / 2), QPointF(o, c / 2 + pt * 0.15));
        p.drawLine(QPointF(-c / 2 - pt * 0.15, o), QPointF(-c / 2, o));
        p.drawLine(QPointF(c / 2, o), QPointF(c / 2 + pt * 0.15, o));
    }
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(42, 44, 50));
    p.drawRect(QRectF(-c / 2, -c / 2, c, c));
    p.restore();
    QFont bold = f;
    bold.setBold(true);
    bold.setPixelSize(std::max(9, static_cast<int>(pt * 0.5)));
    p.setFont(bold);
    p.setPen(QColor(230, 232, 236, 235));
    const QRectF mid(m.left() + pt * 3.0, m.top(), m.width() - pt * 6.0, m.height());
    p.drawText(mid.adjusted(0, pt * 12.0, 0, 0), Qt::AlignHCenter | Qt::AlignTop,
               QStringLiteral("STM32F411"));
    p.setFont(f);
    p.setPen(QColor(230, 232, 236, 170));
    p.drawText(mid.adjusted(0, pt * 12.7, 0, 0), Qt::AlignHCenter | Qt::AlignTop,
               QStringLiteral("100 MHz · 512 KB"));
    p.drawText(mid.adjusted(0, pt * 18.6, 0, 0), Qt::AlignHCenter | Qt::AlignTop,
               QStringLiteral("WeAct"));
    p.drawText(mid.adjusted(0, pt * 19.2, 0, 0), Qt::AlignHCenter | Qt::AlignTop,
               QStringLiteral("Black Pill"));
}

void BoardView::paint_pico(QPainter &p) const
{
    const Geo g = geo();
    const QRectF m = g.board;
    const double pt = g.pitch;

    // the PCB: Raspberry Pi's green; the headers' outlines, the debug header at the bottom end
    const QColor pcb(22, 104, 58);
    p.setPen(QPen(pcb.lighter(150), 1.2));
    p.setBrush(pcb);
    p.drawRoundedRect(m, pt * 0.35, pt * 0.35);
    p.setPen(QPen(QColor(236, 240, 236, 70), 1));
    p.setBrush(Qt::NoBrush);
    for (const double x : {m.left() + pt * 0.9, m.right() - pt * 0.9})
        p.drawRoundedRect(QRectF(x - pt * 0.5, m.top() + pt * 0.95, pt, pt * 20.1), pt * 0.2,
                          pt * 0.2);
    const double n = static_cast<double>(board_of(cfg_)->bottom.size());
    p.drawRoundedRect(
        QRectF(m.center().x() - pt * (n / 2 + 0.05), m.bottom() - pt * 1.4, pt * (n + 0.1), pt),
        pt * 0.2, pt * 0.2);

    // micro-USB at the top, over the edge
    const QRectF usb(m.center().x() - pt * 1.3, m.top() - pt * 0.5, pt * 2.6, pt * 2.0);
    QLinearGradient metal(usb.topLeft(), usb.bottomRight());
    metal.setColorAt(0, QColor(226, 229, 233));
    metal.setColorAt(1, QColor(150, 154, 160));
    p.setPen(QPen(QColor(120, 124, 130), 1));
    p.setBrush(metal);
    p.drawRoundedRect(usb, pt * 0.25, pt * 0.25);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(60, 62, 68));
    p.drawRoundedRect(usb.adjusted(pt * 0.4, pt * 0.2, -pt * 0.4, -pt * 1.35), pt * 0.1, pt * 0.1);

    QFont f = font();
    f.setPixelSize(std::max(8, static_cast<int>(pt * 0.40)));
    p.setFont(f);
    // BOOTSEL: white, under the connector
    {
        const QPointF c(m.center().x() - pt * 1.4, m.top() + pt * 4.0);
        const QRectF body(c.x() - pt * 0.8, c.y() - pt * 0.65, pt * 1.6, pt * 1.3);
        p.setPen(QPen(QColor(150, 154, 160), 1));
        p.setBrush(QColor(200, 203, 208));
        p.drawRoundedRect(body, pt * 0.12, pt * 0.12);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(245, 245, 245));
        p.drawEllipse(c, pt * 0.4, pt * 0.4);
        p.setPen(QColor(236, 240, 236, 220));
        p.drawText(QRectF(c.x() - pt * 1.5, body.bottom(), pt * 3, pt * 0.7),
                   Qt::AlignHCenter | Qt::AlignTop, QStringLiteral("BOOTSEL"));
    }
    // the flash, then the chip
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(42, 44, 50));
    p.drawRect(QRectF(m.center().x() + pt * 0.4, m.top() + pt * 3.3, pt * 1.6, pt * 1.3));
    const double c = pt * 2.6;
    const QRectF chip(m.center().x() - c / 2, m.top() + pt * 8.2, c, c);
    p.setPen(QPen(QColor(170, 174, 180), pt * 0.08));
    for (int k = 0; k < 15; ++k) { // its pads, as a comb on each side
        const double o = c * (k + 0.5) / 15;
        p.drawLine(QPointF(chip.left() + o, chip.top() - pt * 0.15),
                   QPointF(chip.left() + o, chip.top()));
        p.drawLine(QPointF(chip.left() + o, chip.bottom()),
                   QPointF(chip.left() + o, chip.bottom() + pt * 0.15));
        p.drawLine(QPointF(chip.left() - pt * 0.15, chip.top() + o),
                   QPointF(chip.left(), chip.top() + o));
        p.drawLine(QPointF(chip.right(), chip.top() + o),
                   QPointF(chip.right() + pt * 0.15, chip.top() + o));
    }
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(42, 44, 50));
    p.drawRect(chip);
    QFont bold = f;
    bold.setBold(true);
    bold.setPixelSize(std::max(8, static_cast<int>(pt * 0.42)));
    p.setFont(bold);
    p.setPen(QColor(230, 232, 236, 220));
    p.drawText(chip, Qt::AlignCenter, QStringLiteral("RP2350"));

    bold.setPixelSize(std::max(9, static_cast<int>(pt * 0.5)));
    p.setFont(bold);
    p.setPen(QColor(236, 240, 236, 235));
    const QRectF mid(m.left() + pt * 3.0, m.top(), m.width() - pt * 6.0, m.height());
    p.drawText(mid.adjusted(0, pt * 12.0, 0, 0), Qt::AlignHCenter | Qt::AlignTop,
               QStringLiteral("Pico 2"));
    p.setFont(f);
    p.setPen(QColor(236, 240, 236, 170));
    p.drawText(mid.adjusted(0, pt * 12.7, 0, 0), Qt::AlignHCenter | Qt::AlignTop,
               QStringLiteral("150 MHz · 4 MB"));
    p.drawText(mid.adjusted(0, pt * 18.6, 0, 0), Qt::AlignHCenter | Qt::AlignTop,
               QStringLiteral("Raspberry Pi"));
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
    connect(revert_, &QPushButton::clicked, this, [this] {
        esp32::Config before = cfg_;
        load_from_node();
        remember(std::move(before), nullptr);
    });
    connect(build_, &QPushButton::clicked, this, [this] { build(false); });
    connect(flash_, &QPushButton::clicked, this, [this] { build(true); });
    connect(done_, &QPushButton::clicked, this, [this] { close_back(true); });
    root->addLayout(head);

    // the module on the left, the pin and the buses on the right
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
    log_->installEventFilter(this);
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
    undo_.clear();
    redo_.clear();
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
    return esp32::to_json(esp32::default_config(node_board()));
}

std::string FirmwareDesigner::node_board() const
{
    const protocol::NodeView *n = ed_ ? ed_->session().snapshot.node(id_) : nullptr;
    const esp32::Board *b = n ? esp32::board_of_node(n->ty) : nullptr;
    return std::string(b ? b->id : esp32::default_board().id);
}

void FirmwareDesigner::load_from_node()
{
    loaded_ = node_json();
    seen_ = loaded_;
    auto c = esp32::parse_config(loaded_);
    cfg_ = c ? *c : esp32::default_config(node_board());
    const esp32::Board *b = esp32::board(cfg_.board);
    title_->setText(QStringLiteral("%1 firmware").arg(q(b ? b->name : "ESP32")));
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
    esp32::Config before = cfg_;
    change(cfg_);
    remember(std::move(before), sender());
    changed(rebuild);
}

void FirmwareDesigner::remember(esp32::Config before, QObject *field)
{
    constexpr std::size_t max_steps = 200;
    constexpr qint64 pause_ms = 1000;
    if (before == cfg_)
        return;
    if (!qobject_cast<QLineEdit *>(field) && !qobject_cast<QAbstractSpinBox *>(field))
        field = nullptr; // a button, a list: each choice is a step
    const bool joins = field && field == typing_ && !undo_.empty() && typed_.elapsed() < pause_ms;
    typing_ = field;
    typed_.start();
    redo_.clear();
    if (joins)
        return;
    undo_.push_back({std::move(before), selected_});
    if (undo_.size() > max_steps)
        undo_.erase(undo_.begin());
}

bool FirmwareDesigner::step(std::vector<Step> &from, std::vector<Step> &to)
{
    if (from.empty() || !ed_ || !ed_->free())
        return false;
    Step s = std::move(from.back());
    from.pop_back();
    to.push_back({std::move(cfg_), s.selected});
    cfg_ = std::move(s.cfg);
    selected_ = s.selected;
    board_->set_selected(selected_);
    typing_ = nullptr;
    changed(true);
    return true;
}

bool FirmwareDesigner::undo()
{
    return step(undo_, redo_);
}

bool FirmwareDesigner::redo()
{
    return step(redo_, undo_);
}

bool FirmwareDesigner::history_key(QEvent *e)
{
    if (e->type() != QEvent::ShortcutOverride && e->type() != QEvent::KeyPress)
        return false;
    auto *k = static_cast<QKeyEvent *>(e);
    const bool back = k->matches(QKeySequence::Undo);
    const bool forth = k->matches(QKeySequence::Redo) ||
                       (k->key() == Qt::Key_Y && k->modifiers() == Qt::ControlModifier);
    if (!back && !forth)
        return false;
    e->accept(); // with nothing to undo too: the patch behind is not to change unseen
    if (e->type() == QEvent::KeyPress)
        back ? undo() : redo();
    return true;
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
            undo_.clear(); // of the config that is no more
            redo_.clear();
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
    add_uarts(lay);
    add_steppers(lay);
    add_bridges(lay);
    add_upload(lay);
    lay->addStretch(1);
    // the fields' own undo knows one field only: the keys are the window's
    for (QWidget *c : w->findChildren<QWidget *>())
        c->installEventFilter(this);
    // the keys stay here when the field that had them goes
    const QWidget *focus = window()->focusWidget();
    if (side_->widget() && focus && side_->widget()->isAncestorOf(focus))
        setFocus();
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
    if (!usable(&cfg_, b, selected_)) {
        auto *l = new QLabel(QStringLiteral("Pick a pin on the board."), host);
        l->setObjectName(QStringLiteral("fwweak"));
        lay->addWidget(l);
        return;
    }
    const esp32::PinCaps &caps = *b->pin(selected_);
    auto *head = new QLabel(q(b->pin_name(selected_)), host);
    head->setObjectName(QStringLiteral("fwpinhead"));
    lay->addWidget(head);
    auto *sub = new QLabel(caps_text(*b, caps, header_label(*b, selected_)), host);
    sub->setObjectName(QStringLiteral("fwweak"));
    sub->setWordWrap(true);
    lay->addWidget(sub);

    const Use u = use_of(&cfg_, selected_);
    if (u.bus) {
        auto *l = new QLabel(QStringLiteral("%1 of the %2 “%3” (below).")
                                 .arg(u.role,
                                      u.bus->kind == "stepper" ? QStringLiteral("stepper")
                                      : u.bus->kind == "hx711" ? QStringLiteral("bridge ADC")
                                      : u.bus->kind == "uart"  ? QStringLiteral("UART")
                                                               : QStringLiteral("I2C bus"),
                                      q(u.bus->name)),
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
            btn->setToolTip(QStringLiteral("%1 cannot do this").arg(q(b->pin_name(selected_))));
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
    {
        esp32::PinConfig unnamed = *pin;
        unnamed.name.clear();
        name->setPlaceholderText(q(esp32::port_name(cfg_, unnamed)));
    }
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
    auto *hint =
        new QLabel(QStringLiteral("The node gets %1%2.")
                       .arg(QLatin1String(what),
                            pin->mode == Mode::Touch && b->touch_rises
                                ? QStringLiteral("the reading at its rate; higher when touched")
                                : QLatin1String(says[static_cast<std::size_t>(pin->mode)])),
                   host);
    hint->setObjectName(QStringLiteral("fwweak"));
    hint->setWordWrap(true);
    lay->addWidget(hint);
}

void FirmwareDesigner::add_upload(QVBoxLayout *lay)
{
    QWidget *host = side_;
    const esp32::Board *b = esp32::board(cfg_.board);
    if (!b)
        return;
    if (b->links.size() > 1) { // the S3: its own USB or UART0; the other's pins are free
        lay->addWidget(caption(host, QStringLiteral("LINK TO HYDRIDAE")));
        auto *link = new QComboBox(host);
        link->setObjectName(QStringLiteral("fwlink"));
        for (const esp32::Link &l : b->links)
            link->addItem(q(l.title), q(l.id));
        link->setCurrentIndex(std::max(0, link->findData(q(esp32::link_of(cfg_)))));
        connect(link, &QComboBox::activated, this, [this, link](int i) {
            const std::string id = link->itemData(i).toString().toStdString();
            edit([&id](esp32::Config &c) {
                const esp32::Board *bd = esp32::board(c.board);
                c.link = bd && !bd->links.empty() && bd->links.front().id == id ? "" : id;
            });
        });
        lay->addWidget(link);
    }
    if (b->uploads.size() < 2)
        return;
    lay->addWidget(caption(host, QStringLiteral("FLASHING")));
    auto *box = new QComboBox(host);
    for (const std::string_view u : b->uploads)
        box->addItem(u == "dfu"         ? QStringLiteral("USB DFU (hold BOOT0, press NRST)")
                     : u == "stlink"    ? QStringLiteral("ST-Link on the SWD pins")
                     : u == "picotool"  ? QStringLiteral("USB boot loader (picotool)")
                     : u == "cmsis-dap" ? QStringLiteral("Debug Probe on the SWD header")
                                        : q(u),
                     q(u));
    box->setCurrentIndex(std::max(0, box->findData(q(esp32::upload_of(cfg_)))));
    connect(box, &QComboBox::activated, this, [this, box](int i) {
        const std::string u = box->itemData(i).toString().toStdString();
        edit(
            [&u](esp32::Config &c) {
                // the board's default is left out of the config
                const esp32::Board *bd = esp32::board(c.board);
                c.upload = bd && !bd->uploads.empty() && bd->uploads.front() == u ? "" : u;
            },
            false);
    });
    lay->addWidget(box);
}

bool FirmwareDesigner::add_i2c_bus(int controller)
{
    const esp32::Board *b = esp32::board(cfg_.board);
    const auto p = esp32::i2c_pins_for(cfg_, controller);
    const std::vector<int> now = esp32::i2c_controllers(cfg_);
    const bool pio = controller == esp32::pio_i2c;
    if (!b || !p)
        return false;
    if (pio ? esp32::pio_machines_left(cfg_) <= 0
            : std::ranges::contains(now, controller) ||
                  std::ranges::count_if(cfg_.buses, [](const esp32::BusConfig &x) {
                      return x.kind == "i2c" && !x.pio;
                  }) >= b->i2c_buses)
        return false;
    edit([&](esp32::Config &c) {
        esp32::BusConfig bus;
        bus.name = QString::fromStdString(b->i2c_name(controller)).toLower().toStdString();
        if (pio) // "pio", "pio2"…: a name each
            for (int k = 2; std::ranges::contains(c.buses, bus.name, &esp32::BusConfig::name); ++k)
                bus.name = std::format("pio{}", k);
        bus.sda = p->first;
        bus.scl = p->second;
        bus.pio = pio;
        if (b->i2c.empty()) // the ESP32: named (an STM32's pins say it)
            bus.controller = controller - 1;
        c.buses.push_back(bus);
    });
    return true;
}

void FirmwareDesigner::add_buses(QVBoxLayout *lay)
{
    QWidget *host = side_;
    const esp32::Board *b = esp32::board(cfg_.board);
    if (!b)
        return;
    auto *capr = new QHBoxLayout;
    capr->addWidget(caption(host, QStringLiteral("BUSES")));
    capr->addStretch(1);
    auto *add = new QPushButton(QStringLiteral("+ bus"), host);
    add->setFixedHeight(24);
    add->setFocusPolicy(Qt::NoFocus);
    const auto hw_count = std::ranges::count_if(
        cfg_.buses, [](const esp32::BusConfig &x) { return x.kind == "i2c" && !x.pio; });
    const int pio_left = esp32::pio_machines_left(cfg_);
    const bool uart_left = esp32::uart_pins_for(cfg_).has_value();
    add->setEnabled(hw_count < b->i2c_buses || pio_left > 0 || uart_left);
    // the controllers: an STM32's with their pins, the ESP32's (any pins) as Wire and Wire1
    const std::vector<int> on = esp32::i2c_controllers(cfg_);
    const auto taken_by = [this, &on](int ctl, std::size_t except) -> const esp32::BusConfig * {
        if (ctl == esp32::pio_i2c) // as many as there are state machines
            return nullptr;
        for (std::size_t i = 0; i < cfg_.buses.size(); ++i)
            if (i != except && on[i] == ctl)
                return &cfg_.buses[i];
        return nullptr;
    };
    std::vector<std::pair<int, QString>> controllers;
    if (b->i2c.empty())
        for (int k = 1; k <= b->i2c_buses; ++k)
            controllers.emplace_back(
                k, QStringLiteral("%1 (%2) — any pins")
                       .arg(q(b->i2c_name(k)),
                            k == 1 ? QStringLiteral("Wire") : QStringLiteral("Wire%1").arg(k - 1)));
    else
        for (const esp32::I2cPins &ctl : b->i2c) {
            QStringList sda, scl;
            for (const int g : ctl.sda)
                sda << q(b->pin_name(g));
            for (const int g : ctl.scl)
                scl << q(b->pin_name(g));
            controllers.emplace_back(ctl.controller, QStringLiteral("%1 — SDA %2, SCL %3")
                                                         .arg(q(b->i2c_name(ctl.controller)),
                                                              sda.join(QLatin1Char('/')),
                                                              scl.join(QLatin1Char('/'))));
        }
    if (b->pio_machines) // the RP2350: more buses on the PIO's state machines
        controllers.emplace_back(esp32::pio_i2c,
                                 QStringLiteral("PIO — any two pins in a row, SCL after SDA"));
    // which controller the new bus is on; those with a bus or no free pins greyed
    auto *menu = new QMenu(add);
    for (const auto &[ctl, title] : controllers) {
        QAction *a = menu->addAction(title);
        a->setData(ctl);
        const esp32::BusConfig *other = taken_by(ctl, cfg_.buses.size());
        const auto pins = esp32::i2c_pins_for(cfg_, ctl);
        const bool no_machine = ctl == esp32::pio_i2c && pio_left <= 0;
        a->setEnabled(!other && pins && !no_machine);
        if (other)
            a->setToolTip(QStringLiteral("the bus “%1” is on it").arg(q(other->name)));
        else if (no_machine)
            a->setToolTip(QStringLiteral("no PIO state machine left (bridge ADCs use them too)"));
        else if (!pins)
            a->setToolTip(QStringLiteral("no free pins"));
        connect(a, &QAction::triggered, this, [this, n = ctl] { add_i2c_bus(n); });
    }
    QAction *uart = menu->addAction(QStringLiteral("UART — TX and RX, one sensor"));
    uart->setObjectName(QStringLiteral("add_uart"));
    uart->setEnabled(uart_left);
    if (!uart_left)
        uart->setToolTip(QStringLiteral("no UART with free pins left (the %1 has %2)")
                             .arg(q(b->name))
                             .arg(b->uarts));
    connect(uart, &QAction::triggered, this, [this] { add_uart_bus(); });
    menu->setToolTipsVisible(true);
    add->setMenu(menu);
    capr->addWidget(add);
    lay->addLayout(capr);
    if (std::ranges::none_of(cfg_.buses, [](const esp32::BusConfig &x) {
            return x.kind == "i2c" || x.kind == "uart";
        })) {
        auto *l = new QLabel(QStringLiteral("Two pins of the board talking to sensors (I2C: "
                                            "several, UART: one, as the MH-Z19B): add a bus, then "
                                            "sensors on it."),
                             host);
        l->setObjectName(QStringLiteral("fwweak"));
        l->setWordWrap(true);
        lay->addWidget(l);
    }

    // the pins a bus can use: both directions (an STM32: those of its controller)
    std::vector<int> pins;
    for (const esp32::PinCaps &c : b->pins)
        if (c.input && c.output && usable(&cfg_, b, c.gpio))
            pins.push_back(c.gpio);

    for (std::size_t bi = 0; bi < cfg_.buses.size(); ++bi) {
        const esp32::BusConfig &bus = cfg_.buses[bi];
        if (bus.kind != "i2c")
            continue;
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

        // the controller, then its pins: an STM32's own (a pair of none: every controller's),
        // the ESP32's any
        std::vector<int> sda_pins = pins, scl_pins = pins;
        const int now = on[bi];
        const bool esp = b->i2c.empty();
        if (now == esp32::pio_i2c) { // SDA with a free pin after it, SCL that one
            sda_pins.clear();
            for (const int g : pins)
                if (std::ranges::contains(pins, g + 1) || g == bus.sda)
                    sda_pins.push_back(g);
            scl_pins = {bus.sda + 1};
        } else if (!esp) {
            sda_pins.clear();
            scl_pins.clear();
            for (const esp32::I2cPins &ctl : b->i2c)
                if (now == 0 || ctl.controller == now) {
                    sda_pins.insert(sda_pins.end(), ctl.sda.begin(), ctl.sda.end());
                    scl_pins.insert(scl_pins.end(), ctl.scl.begin(), ctl.scl.end());
                }
            for (auto *v : {&sda_pins, &scl_pins}) {
                std::ranges::sort(*v);
                v->erase(std::ranges::unique(*v).begin(), v->end());
            }
        }
        auto *ctlbox = new QComboBox(card);
        ctlbox->setObjectName(QStringLiteral("i2c_controller"));
        // a controller's title lists its pins (the Pico's: seven SDA): it must not widen the panel
        ctlbox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        ctlbox->setMinimumContentsLength(16);
        if (now == 0)
            ctlbox->addItem(esp ? QStringLiteral("no controller left")
                                : QStringLiteral("SDA and SCL of two controllers"),
                            0);
        for (const auto &[ctl, title] : controllers) {
            const esp32::BusConfig *other = taken_by(ctl, bi);
            // the ESP32: a controller another bus has is swapped with it
            ctlbox->addItem(other && esp
                                ? QStringLiteral("%1 (swap with “%2”)").arg(title, q(other->name))
                                : title,
                            ctl);
            const bool free =
                esp || esp32::i2c_pins_for(cfg_, ctl, static_cast<int>(bi)).has_value();
            // to the PIO: a state machine must be left; to a controller: one with no bus
            const bool no_machine = ctl == esp32::pio_i2c && now != ctl && pio_left <= 0;
            if ((other && !esp) || !free || no_machine) { // greyed out, and why
                auto *model = qobject_cast<QStandardItemModel *>(ctlbox->model());
                if (QStandardItem *item = model ? model->item(ctlbox->count() - 1) : nullptr) {
                    item->setEnabled(false);
                    item->setToolTip(
                        other        ? QStringLiteral("the bus “%1” is on it").arg(q(other->name))
                        : no_machine ? QStringLiteral("no PIO state machine left")
                                     : QStringLiteral("its pins are taken"));
                }
            }
        }
        ctlbox->setCurrentIndex(std::max(0, ctlbox->findData(now)));
        connect(ctlbox, &QComboBox::activated, this, [this, ctlbox, bi, esp, b](int i) {
            const int ctl = ctlbox->itemData(i).toInt();
            edit([&](esp32::Config &c) {
                if (bi >= c.buses.size() || ctl == 0)
                    return;
                const std::vector<int> was_on = esp32::i2c_controllers(c);
                const int was = was_on[bi];
                if (ctl == was)
                    return;
                const auto follows = [b](esp32::BusConfig &which, int from, int to) {
                    // a name that was the controller's follows it
                    const auto low = [b](int k) {
                        return QString::fromStdString(b->i2c_name(k)).toLower().toStdString();
                    };
                    if (from != 0 && which.name == low(from))
                        which.name = low(to);
                };
                esp32::BusConfig &bus2 = c.buses[bi];
                if (esp) {
                    for (std::size_t k = 0; k < c.buses.size(); ++k)
                        if (k != bi && was_on[k] == ctl) { // swapped
                            c.buses[k].controller = was > 0 ? was - 1 : -1;
                            follows(c.buses[k], ctl, was);
                        }
                    follows(bus2, was, ctl);
                    bus2.controller = ctl - 1;
                    return;
                }
                // its pins stay when the new controller can have them
                esp32::BusConfig moved = bus2;
                moved.pio = ctl == esp32::pio_i2c;
                std::optional<std::pair<int, int>> p;
                if (moved.pio ? moved.scl == moved.sda + 1
                              : b->i2c_controller(moved.sda, moved.scl) == ctl)
                    p = std::pair{moved.sda, moved.scl};
                else
                    p = esp32::i2c_pins_for(c, ctl, static_cast<int>(bi));
                if (!p)
                    return;
                follows(bus2, was, ctl);
                bus2.pio = moved.pio;
                bus2.sda = p->first;
                bus2.scl = p->second;
            });
        });
        cl->addWidget(ctlbox);

        auto *pinrow = new QHBoxLayout;
        const auto pin_box = [&](const std::vector<int> &choices, int value, auto setter) {
            auto *box = new QComboBox(card);
            for (const int g : choices)
                box->addItem(q(b->pin_name(g)), g);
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
        pinrow->addWidget(pin_box(sda_pins, bus.sda,
                                  [](esp32::BusConfig &b2, int g) {
                                      b2.sda = g;
                                      if (b2.pio) // SCL follows: the pin after
                                          b2.scl = g + 1;
                                  }),
                          1);
        pinrow->addWidget(new QLabel(QStringLiteral("SCL"), card));
        pinrow->addWidget(
            pin_box(scl_pins, bus.scl, [](esp32::BusConfig &b2, int g) { b2.scl = g; }), 1);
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

void FirmwareDesigner::add_steppers(QVBoxLayout *lay)
{
    QWidget *host = side_;
    const esp32::Board *b = esp32::board(cfg_.board);
    if (!b)
        return;
    auto *capr = new QHBoxLayout;
    capr->addWidget(caption(host, QStringLiteral("STEPPERS")));
    capr->addStretch(1);
    auto *add = new QPushButton(QStringLiteral("+ stepper"), host);
    add->setFixedHeight(24);
    add->setFocusPolicy(Qt::NoFocus);
    const auto count =
        std::ranges::count(cfg_.buses, std::string("stepper"), &esp32::BusConfig::kind);
    add->setEnabled(count < 8);
    connect(add, &QPushButton::clicked, this, [this, b] {
        edit([b](esp32::Config &c) {
            // STEP and DIR on the first two free outputs that are not strapping pins
            std::vector<int> free;
            for (const esp32::PinCaps &pc : b->pins) {
                const Use u = use_of(&c, pc.gpio);
                if (pc.output && !pc.strapping && !pc.caution && !u.pin && !u.bus &&
                    usable(&c, b, pc.gpio))
                    free.push_back(pc.gpio);
            }
            if (free.size() < 2)
                return;
            esp32::BusConfig bus;
            bus.kind = "stepper";
            const auto n =
                std::ranges::count(c.buses, std::string("stepper"), &esp32::BusConfig::kind);
            static constexpr std::array<const char *, 8> names{"x", "y", "z", "a",
                                                               "b", "c", "u", "v"};
            bus.name = names[static_cast<std::size_t>(n) % names.size()];
            bus.step = free[0];
            bus.dir = free[1];
            c.buses.push_back(bus);
        });
    });
    capr->addWidget(add);
    lay->addLayout(capr);
    if (count == 0) {
        auto *l = new QLabel(
            QStringLiteral("A stepper motor through its driver (A4988, DRV8825, TMC2208…): STEP "
                           "and DIR, the driver's EN if wired, a home switch if there is one."),
            host);
        l->setObjectName(QStringLiteral("fwweak"));
        l->setWordWrap(true);
        lay->addWidget(l);
    }

    std::vector<int> outs, ins;
    for (const esp32::PinCaps &c : b->pins) {
        if (!usable(&cfg_, b, c.gpio))
            continue;
        if (c.output)
            outs.push_back(c.gpio);
        if (c.input)
            ins.push_back(c.gpio);
    }

    for (std::size_t bi = 0; bi < cfg_.buses.size(); ++bi) {
        const esp32::BusConfig &bus = cfg_.buses[bi];
        if (bus.kind != "stepper")
            continue;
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
                    b2.name = t.trimmed().replace(QLatin1Char(' '), QLatin1Char('_')).toStdString();
                }));
        row->addWidget(name, 1);
        auto *rm = new QPushButton(QStringLiteral("×"), card);
        rm->setObjectName(QStringLiteral("fwremove"));
        rm->setFixedSize(24, 24);
        rm->setToolTip(QStringLiteral("Remove the stepper"));
        connect(rm, &QPushButton::clicked, this, [this, bi] {
            edit([bi](esp32::Config &c) {
                if (bi < c.buses.size())
                    c.buses.erase(c.buses.begin() + static_cast<std::ptrdiff_t>(bi));
            });
        });
        row->addWidget(rm);
        cl->addLayout(row);

        auto *grid = new QGridLayout;
        grid->setHorizontalSpacing(6);
        grid->setVerticalSpacing(4);
        const auto pin_box = [&](const std::vector<int> &pins, int value, bool optional,
                                 auto setter) {
            auto *box = new QComboBox(card);
            if (optional)
                box->addItem(QStringLiteral("none"), -1);
            for (const int g : pins)
                box->addItem(q(b->pin_name(g)), g);
            box->setCurrentIndex(std::max(0, box->findData(value)));
            connect(box, &QComboBox::activated, this, [this, box, bi, setter](int i) {
                const int g = box->itemData(i).toInt();
                edit([&](esp32::Config &c) {
                    if (bi < c.buses.size())
                        setter(c.buses[bi], g);
                });
            });
            return box;
        };
        grid->addWidget(new QLabel(QStringLiteral("STEP"), card), 0, 0);
        grid->addWidget(
            pin_box(outs, bus.step, false, [](esp32::BusConfig &b2, int g) { b2.step = g; }), 0, 1);
        grid->addWidget(new QLabel(QStringLiteral("DIR"), card), 0, 2);
        grid->addWidget(
            pin_box(outs, bus.dir, false, [](esp32::BusConfig &b2, int g) { b2.dir = g; }), 0, 3);
        grid->addWidget(new QLabel(QStringLiteral("EN"), card), 1, 0);
        grid->addWidget(pin_box(outs, bus.en, true, [](esp32::BusConfig &b2, int g) { b2.en = g; }),
                        1, 1);
        grid->addWidget(new QLabel(QStringLiteral("HOME"), card), 1, 2);
        grid->addWidget(pin_box(ins, bus.home, true,
                                [b](esp32::BusConfig &b2, int g) {
                                    b2.home = g;
                                    // a pin without a pull resistor needs an external one
                                    if (const esp32::PinCaps *pc = b->pin(g); pc && !pc->pull)
                                        b2.home_pull = esp32::Pull::None;
                                }),
                        1, 3);

        const auto spin = [&](double lo, double hi, int dec, const QString &suffix, double v,
                              auto setter) {
            auto *sp = new QDoubleSpinBox(card);
            sp->setRange(lo, hi);
            sp->setDecimals(dec);
            sp->setSuffix(suffix);
            sp->setValue(v);
            connect(sp, &QDoubleSpinBox::valueChanged, this, with_bus(setter));
            return sp;
        };
        grid->addWidget(new QLabel(QStringLiteral("speed"), card), 2, 0);
        grid->addWidget(spin(1, esp32::max_step_rate, 0, QStringLiteral(" st/s"), bus.max_speed,
                             [](esp32::BusConfig &b2, double v) { b2.max_speed = v; }),
                        2, 1);
        grid->addWidget(new QLabel(QStringLiteral("accel"), card), 2, 2);
        auto *acc = spin(0, 1e6, 0, QStringLiteral(" st/s²"), bus.accel,
                         [](esp32::BusConfig &b2, double v) { b2.accel = v; });
        acc->setSpecialValueText(QStringLiteral("none"));
        acc->setToolTip(QStringLiteral("0: no ramps, full speed at once"));
        grid->addWidget(acc, 2, 3);
        grid->addWidget(new QLabel(QStringLiteral("report"), card), 3, 0);
        grid->addWidget(spin(0.5, 1000, 1, QStringLiteral(" Hz"), bus.rate_hz,
                             [](esp32::BusConfig &b2, double v) { b2.rate_hz = v; }),
                        3, 1);
        grid->setColumnStretch(1, 1);
        grid->setColumnStretch(3, 1);
        cl->addLayout(grid);

        const auto check = [&](const QString &text, bool on, const QString &tip, auto setter) {
            auto *c = new QCheckBox(text, card);
            c->setChecked(on);
            c->setToolTip(tip);
            connect(c, &QCheckBox::toggled, this, with_bus(setter));
            return c;
        };
        auto *flags = new QGridLayout;
        flags->addWidget(check(QStringLiteral("reverse"), bus.dir_invert,
                               QStringLiteral("The motor turns the other way"),
                               [](esp32::BusConfig &b2, bool v) { b2.dir_invert = v; }),
                         0, 0);
        if (bus.en >= 0) {
            flags->addWidget(check(QStringLiteral("EN active high"), bus.en_high,
                                   QStringLiteral("Most drivers are enabled by a low EN"),
                                   [](esp32::BusConfig &b2, bool v) { b2.en_high = v; }),
                             0, 1);
            flags->addWidget(check(QStringLiteral("on at boot"), bus.enabled,
                                   QStringLiteral("The driver is enabled before the patch says"),
                                   [](esp32::BusConfig &b2, bool v) { b2.enabled = v; }),
                             1, 0);
        }
        cl->addLayout(flags);
        if (bus.home >= 0) {
            auto *hrow = new QHBoxLayout;
            hrow->addWidget(new QLabel(QStringLiteral("home pull"), card));
            auto *pull = new QComboBox(card);
            pull->addItems(
                {QStringLiteral("none"), QStringLiteral("pull-up"), QStringLiteral("pull-down")});
            pull->setCurrentIndex(static_cast<int>(bus.home_pull));
            const esp32::PinCaps *hc = b->pin(bus.home);
            pull->setEnabled(hc && hc->pull);
            if (hc && !hc->pull)
                pull->setToolTip(QStringLiteral("This pin has no internal pull: an external "
                                                "resistor"));
            connect(pull, &QComboBox::currentIndexChanged, this,
                    with_bus([](esp32::BusConfig &b2, int i) {
                        b2.home_pull = static_cast<esp32::Pull>(i);
                    }));
            hrow->addWidget(pull, 1);
            hrow->addWidget(check(QStringLiteral("closed = low"), bus.home_low,
                                  QStringLiteral("A switch to GND (with the pull-up) reads low "
                                                 "when closed"),
                                  [](esp32::BusConfig &b2, bool v) { b2.home_low = v; }));
            cl->addLayout(hrow);
        }

        QStringList ins_t, outs_t;
        for (const esp32::Channel &ch : esp32::channels(cfg_))
            if (ch.bus == static_cast<int>(bi) && ch.stepper != esp32::StepperPort::None)
                (ch.output ? ins_t : outs_t) << q(ch.name);
        auto *o = new QLabel(
            QStringLiteral("← %1\n→ %2")
                .arg(ins_t.join(QStringLiteral(", ")), outs_t.join(QStringLiteral(", "))),
            card);
        o->setObjectName(QStringLiteral("fwweak"));
        o->setWordWrap(true);
        cl->addWidget(o);
        lay->addWidget(card);
    }
}

void FirmwareDesigner::add_bridges(QVBoxLayout *lay)
{
    QWidget *host = side_;
    const esp32::Board *b = esp32::board(cfg_.board);
    if (!b)
        return;
    auto *capr = new QHBoxLayout;
    capr->addWidget(caption(host, QStringLiteral("BRIDGE ADCS")));
    capr->addStretch(1);
    auto *add = new QPushButton(QStringLiteral("+ bridge ADC"), host);
    add->setFixedHeight(24);
    add->setFocusPolicy(Qt::NoFocus);
    const auto count =
        std::ranges::count(cfg_.buses, std::string("hx711"), &esp32::BusConfig::kind);
    add->setEnabled(count < 8);
    // the chip: what the extra pulses pick depends on it
    auto *menu = new QMenu(add);
    for (const esp32::BridgeChip &chip : esp32::bridge_chips()) {
        QAction *a = menu->addAction(q(chip.title));
        connect(a, &QAction::triggered, this, [this, id = chip.id] { add_bridge(id); });
    }
    add->setMenu(menu);
    capr->addWidget(add);
    lay->addLayout(capr);
    if (count == 0) {
        auto *l = new QLabel(
            QStringLiteral("A 24-bit ADC of a bridge sensor on two pins, OUT (DOUT) and SCK: "
                           "HX711 load cells, HX710B or TM7711 pressure modules (MPS20N0040D)."),
            host);
        l->setObjectName(QStringLiteral("fwweak"));
        l->setWordWrap(true);
        lay->addWidget(l);
    }

    std::vector<int> outs, ins;
    for (const esp32::PinCaps &c : b->pins) {
        if (!usable(&cfg_, b, c.gpio))
            continue;
        if (c.output)
            outs.push_back(c.gpio);
        if (c.input)
            ins.push_back(c.gpio);
    }

    for (std::size_t bi = 0; bi < cfg_.buses.size(); ++bi) {
        const esp32::BusConfig &bus = cfg_.buses[bi];
        if (bus.kind != "hx711")
            continue;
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
                    b2.name = t.trimmed().replace(QLatin1Char(' '), QLatin1Char('_')).toStdString();
                }));
        row->addWidget(name, 1);
        auto *rm = new QPushButton(QStringLiteral("×"), card);
        rm->setObjectName(QStringLiteral("fwremove"));
        rm->setFixedSize(24, 24);
        rm->setToolTip(QStringLiteral("Remove the bridge ADC"));
        connect(rm, &QPushButton::clicked, this, [this, bi] {
            edit([bi](esp32::Config &c) {
                if (bi < c.buses.size())
                    c.buses.erase(c.buses.begin() + static_cast<std::ptrdiff_t>(bi));
            });
        });
        row->addWidget(rm);
        cl->addLayout(row);

        auto *grid = new QGridLayout;
        grid->setHorizontalSpacing(6);
        grid->setVerticalSpacing(4);
        const auto pin_box = [&](const std::vector<int> &pins, int value, auto setter) {
            auto *box = new QComboBox(card);
            for (const int g : pins)
                box->addItem(q(b->pin_name(g)), g);
            box->setCurrentIndex(std::max(0, box->findData(value)));
            connect(box, &QComboBox::activated, this, [this, box, bi, setter](int i) {
                const int g = box->itemData(i).toInt();
                edit([&](esp32::Config &c) {
                    if (bi < c.buses.size())
                        setter(c.buses[bi], g);
                });
            });
            return box;
        };
        auto *dl = new QLabel(QStringLiteral("DOUT"), card);
        dl->setToolTip(QStringLiteral("OUT on most modules"));
        grid->addWidget(dl, 0, 0);
        grid->addWidget(pin_box(ins, bus.dout, [](esp32::BusConfig &b2, int g) { b2.dout = g; }), 0,
                        1);
        grid->addWidget(new QLabel(QStringLiteral("SCK"), card), 0, 2);
        grid->addWidget(pin_box(outs, bus.sck, [](esp32::BusConfig &b2, int g) { b2.sck = g; }), 0,
                        3);

        auto *chipbox = new QComboBox(card);
        chipbox->setObjectName(QStringLiteral("bridge_chip"));
        for (const esp32::BridgeChip &chip : esp32::bridge_chips())
            chipbox->addItem(q(chip.title), q(chip.id));
        chipbox->setCurrentIndex(std::max(0, chipbox->findData(q(bus.chip))));
        connect(chipbox, &QComboBox::activated, this, [this, chipbox, bi](int i) {
            const std::string id = chipbox->itemData(i).toString().toStdString();
            edit([&](esp32::Config &c) {
                if (bi >= c.buses.size())
                    return;
                c.buses[bi].chip = id;
                if (const esp32::BridgeChip *ch = esp32::bridge_chip(id))
                    c.buses[bi].rate_hz = std::min(c.buses[bi].rate_hz, ch->max_hz);
            });
        });
        grid->addWidget(new QLabel(QStringLiteral("chip"), card), 1, 0);
        grid->addWidget(chipbox, 1, 1);
        // what the reading is of: the pulses after the 24 bits
        auto *input = new QComboBox(card);
        input->setObjectName(QStringLiteral("bridge_input"));
        if (const esp32::BridgeChip *chip = esp32::bridge_chip(bus.chip))
            for (int k = 0; k < 3; ++k)
                input->addItem(q(chip->inputs[static_cast<std::size_t>(k)]), 25 + k);
        input->setCurrentIndex(std::max(0, input->findData(bus.pulses)));
        input->setToolTip(QStringLiteral("What the chip measures: SCK pulses after the 24 bits "
                                         "(25, 26, 27)"));
        connect(input, &QComboBox::activated, this, [this, input, bi](int i) {
            const int p = input->itemData(i).toInt();
            edit([&](esp32::Config &c) {
                if (bi < c.buses.size())
                    c.buses[bi].pulses = p;
            });
        });
        grid->addWidget(new QLabel(QStringLiteral("input"), card), 1, 2);
        grid->addWidget(input, 1, 3);

        const auto spin = [&](double lo, double hi, int dec, const QString &suffix, double v,
                              auto setter) {
            auto *sp = new QDoubleSpinBox(card);
            sp->setRange(lo, hi);
            sp->setDecimals(dec);
            sp->setSuffix(suffix);
            sp->setValue(v);
            connect(sp, &QDoubleSpinBox::valueChanged, this, with_bus(setter));
            return sp;
        };
        const esp32::BridgeChip *chip = esp32::bridge_chip(bus.chip);
        grid->addWidget(new QLabel(QStringLiteral("rate"), card), 2, 0);
        grid->addWidget(spin(0.1, chip ? chip->max_hz : 80, 1, QStringLiteral(" Hz"), bus.rate_hz,
                             [](esp32::BusConfig &b2, double v) { b2.rate_hz = v; }),
                        2, 1);
        grid->addWidget(new QLabel(QStringLiteral("unit"), card), 2, 2);
        auto *unit = new QLineEdit(q(bus.unit), card);
        unit->setPlaceholderText(QStringLiteral("counts"));
        connect(unit, &QLineEdit::textEdited, this,
                with_bus([](esp32::BusConfig &b2, const QString &t) {
                    b2.unit = t.trimmed().toStdString();
                }));
        grid->addWidget(unit, 2, 3);
        grid->addWidget(new QLabel(QStringLiteral("offset"), card), 3, 0);
        auto *off = spin(-16777216, 16777216, 0, QString(), bus.offset,
                         [](esp32::BusConfig &b2, double v) { b2.offset = v; });
        off->setToolTip(QStringLiteral("The count at zero (the value is (count − offset) × "
                                       "scale); the tare inlet zeroes it while running"));
        grid->addWidget(off, 3, 1);
        grid->addWidget(new QLabel(QStringLiteral("scale"), card), 3, 2);
        auto *sc = spin(-1e6, 1e6, 8, QString(), bus.scale,
                        [](esp32::BusConfig &b2, double v) { b2.scale = v; });
        sc->setToolTip(QStringLiteral("Units per count"));
        grid->addWidget(sc, 3, 3);
        grid->setColumnStretch(1, 1);
        grid->setColumnStretch(3, 1);
        cl->addLayout(grid);

        QStringList ins_t, outs_t;
        for (const esp32::Channel &ch : esp32::channels(cfg_))
            if (ch.bus == static_cast<int>(bi) && ch.bridge != esp32::BridgePort::None)
                (ch.output ? ins_t : outs_t) << q(ch.name);
        auto *o = new QLabel(
            QStringLiteral("← %1\n→ %2")
                .arg(ins_t.join(QStringLiteral(", ")), outs_t.join(QStringLiteral(", "))),
            card);
        o->setObjectName(QStringLiteral("fwweak"));
        o->setWordWrap(true);
        cl->addWidget(o);
        lay->addWidget(card);
    }
}

bool FirmwareDesigner::add_bridge(std::string_view chip)
{
    const esp32::Board *b = esp32::board(cfg_.board);
    if (!b || !esp32::bridge_chip(chip) ||
        std::ranges::count(cfg_.buses, std::string("hx711"), &esp32::BusConfig::kind) >= 8)
        return false;
    // OUT on a free input, SCK on a free output: neither a strapping pin
    std::vector<int> free;
    for (const esp32::PinCaps &pc : b->pins) {
        const Use u = use_of(&cfg_, pc.gpio);
        if (pc.input && pc.output && !pc.strapping && !pc.caution && !u.pin && !u.bus &&
            usable(&cfg_, b, pc.gpio))
            free.push_back(pc.gpio);
    }
    if (free.size() < 2)
        return false;
    edit([&](esp32::Config &c) {
        esp32::BusConfig bus;
        bus.kind = "hx711";
        bus.chip = std::string(chip);
        const auto n = std::ranges::count(c.buses, std::string("hx711"), &esp32::BusConfig::kind);
        bus.name = chip == "hx711" ? "load" : "pressure";
        if (n > 0)
            bus.name += std::to_string(n);
        bus.dout = free[0];
        bus.sck = free[1];
        bus.rate_hz = 10;
        c.buses.push_back(bus);
    });
    return true;
}

void FirmwareDesigner::add_uarts(QVBoxLayout *lay)
{
    QWidget *host = side_;
    const esp32::Board *b = esp32::board(cfg_.board);
    if (!b)
        return;
    // the pins a UART can have: an STM32's and an RP2350's own, the ESP32's any
    std::vector<int> txs, rxs;
    if (b->uart.empty()) {
        for (const esp32::PinCaps &c : b->pins) {
            if (!usable(&cfg_, b, c.gpio))
                continue;
            if (c.output)
                txs.push_back(c.gpio);
            if (c.input)
                rxs.push_back(c.gpio);
        }
    } else {
        for (const esp32::UartPins &u : b->uart) {
            txs.insert(txs.end(), u.tx.begin(), u.tx.end());
            rxs.insert(rxs.end(), u.rx.begin(), u.rx.end());
        }
        std::ranges::sort(txs);
        std::ranges::sort(rxs);
    }

    const std::vector<int> on = esp32::uart_controllers(cfg_);
    for (std::size_t bi = 0; bi < cfg_.buses.size(); ++bi) {
        const esp32::BusConfig &bus = cfg_.buses[bi];
        if (bus.kind != "uart")
            continue;
        const auto change = [this, bi](auto fn) {
            edit([&](esp32::Config &c) {
                if (bi < c.buses.size())
                    fn(c.buses[bi]);
            });
        };
        auto *card = new QFrame(host);
        card->setObjectName(QStringLiteral("buscard"));
        auto *cl = new QVBoxLayout(card);
        cl->setContentsMargins(10, 8, 10, 8);
        cl->setSpacing(6);

        auto *row = new QHBoxLayout;
        auto *dot = new QLabel(card);
        dot->setFixedSize(10, 10);
        dot->setStyleSheet(
            QStringLiteral("background: %1; border-radius: 5px;").arg(bus_color(look_).name()));
        row->addWidget(dot);
        auto *name = new QLineEdit(q(bus.name), card);
        connect(name, &QLineEdit::textEdited, this, [this, bi](const QString &t) {
            edit(
                [&](esp32::Config &c) {
                    if (bi < c.buses.size())
                        c.buses[bi].name =
                            t.trimmed().replace(QLatin1Char(' '), QLatin1Char('_')).toStdString();
                },
                false);
        });
        row->addWidget(name, 1);
        auto *uart =
            new QLabel(on[bi] > 0 ? q(b->uart_name(on[bi])) : QStringLiteral("no UART"), card);
        uart->setObjectName(QStringLiteral("fwweak"));
        row->addWidget(uart);
        auto *rm = new QPushButton(QStringLiteral("×"), card);
        rm->setObjectName(QStringLiteral("fwremove"));
        rm->setFixedSize(24, 24);
        rm->setToolTip(QStringLiteral("Remove the UART"));
        connect(rm, &QPushButton::clicked, this, [this, bi] {
            edit([bi](esp32::Config &c) {
                if (bi < c.buses.size())
                    c.buses.erase(c.buses.begin() + static_cast<std::ptrdiff_t>(bi));
            });
        });
        row->addWidget(rm);
        cl->addLayout(row);

        auto *grid = new QGridLayout;
        grid->setHorizontalSpacing(6);
        grid->setVerticalSpacing(4);
        // where the pins are fixed, one of another UART takes the other line there too
        const auto pin_box = [&](const std::vector<int> &pins, bool tx) {
            auto *box = new QComboBox(card);
            box->setObjectName(tx ? QStringLiteral("uart_tx") : QStringLiteral("uart_rx"));
            for (const int g : pins)
                box->addItem(q(b->pin_name(g)), g);
            box->setCurrentIndex(box->findData(tx ? bus.tx : bus.rx));
            connect(box, &QComboBox::activated, this, [this, box, change, tx, b](int i) {
                const int g = box->itemData(i).toInt();
                change([&](esp32::BusConfig &b2) {
                    const int was = b->uart_controller(b2.tx, b2.rx);
                    (tx ? b2.tx : b2.rx) = g;
                    for (const esp32::UartPins &u : b->uart) {
                        if (b->uart_controller(b2.tx, b2.rx) != 0)
                            break;
                        if (!std::ranges::contains(tx ? u.tx : u.rx, g))
                            continue;
                        const std::span<const int> others = tx ? u.rx : u.tx;
                        const auto free = std::ranges::find_if(others, [this](int o) {
                            const Use use = use_of(&cfg_, o);
                            return !use.pin && !use.bus;
                        });
                        (tx ? b2.rx : b2.tx) = free != others.end() ? *free : others.front();
                    }
                    // named after its UART: the name follows
                    const auto uart_id = [b](int u) {
                        return q(b->uart_name(u)).toLower().toStdString();
                    };
                    if (const int now = b->uart_controller(b2.tx, b2.rx);
                        was > 0 && now > 0 && was != now && b2.name == uart_id(was))
                        b2.name = uart_id(now);
                });
            });
            return box;
        };
        auto *txl = new QLabel(QStringLiteral("TX"), card);
        txl->setToolTip(QStringLiteral("The board's: to the sensor's RX"));
        grid->addWidget(txl, 0, 0);
        grid->addWidget(pin_box(txs, true), 0, 1);
        auto *rxl = new QLabel(QStringLiteral("RX"), card);
        rxl->setToolTip(QStringLiteral("The board's: to the sensor's TX"));
        grid->addWidget(rxl, 0, 2);
        grid->addWidget(pin_box(rxs, false), 0, 3);

        grid->setColumnStretch(1, 1);
        grid->setColumnStretch(3, 1);
        cl->addLayout(grid);

        for (std::size_t di = 0; di < bus.devices.size(); ++di)
            cl->addWidget(uart_sensor_row(card, bi, di));
        if (bus.devices.empty()) { // no addresses: one sensor a line
            auto *adds = new QPushButton(QStringLiteral("+ sensor"), card);
            adds->setObjectName(QStringLiteral("uart_add_sensor"));
            adds->setFixedHeight(24);
            adds->setFocusPolicy(Qt::NoFocus);
            auto *menu = new QMenu(adds);
            for (const esp32::UartSensorType &t : esp32::uart_sensor_types())
                connect(menu->addAction(q(t.title)), &QAction::triggered, this, [this, bi, &t] {
                    edit([&](esp32::Config &c) {
                        if (bi >= c.buses.size())
                            return;
                        esp32::DeviceConfig d;
                        d.type = std::string(t.id);
                        d.rate_hz = t.rate_hz;
                        // a second one of a type needs a name: its ports would be the first's
                        const auto taken = [&c](const std::string &n2) {
                            return std::ranges::any_of(c.buses, [&](const esp32::BusConfig &b2) {
                                return std::ranges::any_of(b2.devices, [&](const auto &o) {
                                    return (o.name.empty() ? o.type : o.name) == n2;
                                });
                            });
                        };
                        if (taken(d.type)) {
                            int n = 2;
                            while (taken(d.type + std::to_string(n)))
                                ++n;
                            d.name = d.type + std::to_string(n);
                        }
                        c.buses[bi].devices.push_back(std::move(d));
                    });
                });
            adds->setMenu(menu);
            cl->addWidget(adds, 0, Qt::AlignLeft);
        }
        lay->addWidget(card);
    }
}

QWidget *FirmwareDesigner::uart_sensor_row(QWidget *card, std::size_t bi, std::size_t di)
{
    const esp32::DeviceConfig &d = cfg_.buses[bi].devices[di];
    const esp32::UartSensorType *t = esp32::uart_sensor_type(d.type);
    auto *dev = new QFrame(card);
    dev->setObjectName(QStringLiteral("devrow"));
    auto *dl = new QGridLayout(dev);
    dl->setContentsMargins(0, 6, 0, 0);
    dl->setHorizontalSpacing(6);
    dl->setVerticalSpacing(4);
    const auto change = [this, bi, di](auto fn, bool rebuild) {
        edit(
            [&](esp32::Config &c) {
                if (bi < c.buses.size() && di < c.buses[bi].devices.size())
                    fn(c.buses[bi].devices[di]);
            },
            rebuild);
    };
    dl->addWidget(new QLabel(t ? q(t->title) : q(d.type), dev), 0, 0, 1, 3);
    auto *rm = new QPushButton(QStringLiteral("×"), dev);
    rm->setObjectName(QStringLiteral("fwremove"));
    rm->setToolTip(QStringLiteral("Remove the sensor"));
    rm->setFixedSize(24, 24);
    connect(rm, &QPushButton::clicked, this, [this, bi, di] {
        edit([bi, di](esp32::Config &c) {
            if (bi < c.buses.size() && di < c.buses[bi].devices.size())
                c.buses[bi].devices.erase(c.buses[bi].devices.begin() +
                                          static_cast<std::ptrdiff_t>(di));
        });
    });
    dl->addWidget(rm, 0, 3);
    auto *name = new QLineEdit(q(d.name), dev);
    name->setPlaceholderText(q(d.type));
    connect(name, &QLineEdit::textEdited, this, [change](const QString &s) {
        change(
            [&s](esp32::DeviceConfig &dc) {
                dc.name = s.trimmed().replace(QLatin1Char(' '), QLatin1Char('_')).toStdString();
            },
            false);
    });
    dl->addWidget(name, 1, 0);
    auto *rate = new QDoubleSpinBox(dev);
    rate->setRange(0.01, t ? t->max_hz : 1);
    rate->setDecimals(2);
    rate->setSingleStep(0.1);
    rate->setSuffix(QStringLiteral(" Hz"));
    rate->setValue(d.rate_hz);
    connect(rate, &QDoubleSpinBox::valueChanged, this, [change](double v) {
        change([v](esp32::DeviceConfig &dc) { dc.rate_hz = v; }, false);
    });
    if (d.type == "mhz19b") {
        auto *range = new QComboBox(dev);
        range->setObjectName(QStringLiteral("co2_range"));
        range->setToolTip(QStringLiteral("The detection range"));
        for (const int r : {2000, 5000, 10000})
            range->addItem(QStringLiteral("%1 ppm").arg(r), r);
        range->setCurrentIndex(range->findData(d.range));
        connect(range, &QComboBox::activated, this, [range, change](int i) {
            const int r = range->itemData(i).toInt();
            change([r](esp32::DeviceConfig &dc) { dc.range = r; }, false);
        });
        dl->addWidget(range, 1, 1);
        auto *abc = new QCheckBox(QStringLiteral("automatic baseline (ABC)"), dev);
        abc->setObjectName(QStringLiteral("co2_abc"));
        abc->setChecked(d.abc);
        abc->setToolTip(QStringLiteral("The sensor takes the lowest reading of each 24 hours for "
                                       "400 ppm: off where the air is never fresh (a greenhouse)"));
        connect(abc, &QCheckBox::toggled, this, [change](bool on) {
            change([on](esp32::DeviceConfig &dc) { dc.abc = on; }, false);
        });
        dl->addWidget(abc, 2, 0, 1, 4);
    }
    dl->addWidget(rate, 1, 2, 1, 2);
    if (t) {
        const QString prefix = d.name.empty() ? q(d.type) : q(d.name);
        QStringList ins, outs;
        for (const std::string_view c : t->commands)
            ins << QStringLiteral("%1.%2").arg(prefix, q(c));
        for (std::size_t f = 0; f < t->fields.size(); ++f)
            outs << QStringLiteral("%1.%2 (%3)").arg(prefix, q(t->fields[f]), q(t->units[f]));
        QString text = QStringLiteral("→ ") + outs.join(QStringLiteral(", "));
        if (!ins.empty())
            text = QStringLiteral("← ") + ins.join(QStringLiteral(", ")) + QLatin1Char('\n') + text;
        auto *o = new QLabel(text, dev);
        o->setObjectName(QStringLiteral("fwweak"));
        o->setWordWrap(true);
        dl->addWidget(o, 3, 0, 1, 4);
    }
    return dev;
}

bool FirmwareDesigner::add_uart_bus()
{
    const auto pins = esp32::uart_pins_for(cfg_);
    if (!pins)
        return false;
    edit([&](esp32::Config &c) {
        esp32::BusConfig bus;
        bus.kind = "uart";
        bus.tx = pins->first;
        bus.rx = pins->second;
        c.buses.push_back(bus);
        // named after its UART: "uart1", "usart2"
        const esp32::Board *b = esp32::board(c.board);
        const QString name = q(b->uart_name(esp32::uart_controllers(c).back())).toLower();
        c.buses.back().name = name.toStdString();
    });
    return true;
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

bool FirmwareDesigner::event(QEvent *e)
{
    return history_key(e) || QWidget::event(e);
}

bool FirmwareDesigner::eventFilter(QObject *o, QEvent *e)
{
    if (o != parentWidget() && history_key(e))
        return true;
    if (o == parentWidget() && e->type() == QEvent::Resize && isVisible())
        place();
    if (o == frame_ && e->type() == QEvent::MouseButtonPress)
        return true;
    return false;
}

} // namespace hy::editor_widgets

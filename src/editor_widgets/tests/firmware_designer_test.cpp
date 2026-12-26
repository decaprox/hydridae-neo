// The firmware designer of an `esp32` node, against a stand-in node of that type (ports from the
// config as the real one makes them; a fixed ui_state; it records what on_ui() got).
#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QtTest/QtTest>

#include "hy/editor_core/geometry.hpp"
#include "hy/editor_widgets/firmware_designer.hpp"
#include "hy/editor_widgets/main_window.hpp"
#include "hy/esp32/config.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "loopback.hpp"

using namespace hy;
using namespace hy::editor;
using namespace hy::editor_widgets;
using namespace hy::client::testing;

namespace {

std::vector<std::string> ui_got; // what the stand-ins were told

class FakeEsp32 final : public Node
{
public:
    void on_ui(Ctx &ctx, Value v) override
    {
        ui_got.push_back(to_string(v));
        flashing_ = true;
        ctx.ui_changed();
    }
    std::optional<Value> ui_state() override
    {
        if (!flashing_)
            return Value::dict({{Symbol::intern("phase"), Value::symbol("idle")},
                                {Symbol::intern("board"), Value::symbol("ready")},
                                {Symbol::intern("pio"), Value::string("/venv/bin/pio")}});
        return Value::dict(
            {{Symbol::intern("phase"), Value::symbol("flashing")},
             {Symbol::intern("progress"), Value::from(std::int64_t{42})},
             {Symbol::intern("log"), Value::string("Compiling .pio/build/hydridae/src/main.cpp.o\n"
                                                   "Writing at 0x00010000... (42 %)\n")},
             {Symbol::intern("board"), Value::symbol("ready")},
             {Symbol::intern("status"), Value::string("ready")},
             {Symbol::intern("pio"), Value::string("/venv/bin/pio")}});
    }

private:
    bool flashing_ = false;
};

Registry registry()
{
    Registry r = nodes_std::make_registry();
    for (const esp32::Board &b : esp32::boards())
        r.add(NodeDoc(std::string(b.node), "device", "a board (stand-in)"),
              [id = std::string(b.id)](std::span<const Value>,
                                       const Attrs &attrs) -> std::expected<Instance, std::string> {
                  esp32::Config c = esp32::default_config(id);
                  if (const auto it = attrs.find("code"); it != attrs.end())
                      if (const StringPtr *s = it->second.get_if<StringPtr>(); s && *s)
                          if (auto parsed = esp32::parse_config(**s))
                              c = *parsed;
                  Ports p;
                  for (const auto &ch : esp32::channels(c))
                      p = ch.output ? std::move(p).hot(ch.name, PortType::Any)
                                    : std::move(p).outlet(ch.name, PortType::Any);
                  return Instance::make<FakeEsp32>(std::move(p)).with_ui();
              });
    return r;
}

std::string config_of(const protocol::NodeView &n)
{
    const auto it = n.attrs.find("code");
    if (it == n.attrs.end())
        return {};
    const StringPtr *s = it->second.get_if<StringPtr>();
    return s && *s ? **s : std::string();
}

} // namespace

class FirmwareDesignerTest : public QObject
{
    Q_OBJECT

    Engine engine{registry(), ClockMode::Virtual};
    hub::Hub hub{hub::HubConfig{std::filesystem::temp_directory_path(), "test", false}, engine};
    int flushes = 0;

    /// The hub sends what is due (widget states every so often), the window takes it.
    bool pump(MainWindow &w)
    {
        hub.flush(engine, hub::Hub::Clock::now() + std::chrono::seconds(++flushes));
        w.poll();
        return false;
    }

    void select_and_shoot(MainWindow &w, FirmwareDesigner &d)
    {
        d.select_pin(34);
        QApplication::processEvents();
        QTest::qWait(50);
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty()) {
            w.grab().save(dir + QStringLiteral("/firmware-designer.png"));
            w.trigger("view.theme.Light");
            QApplication::processEvents();
            QTest::qWait(50);
            w.grab().save(dir + QStringLiteral("/firmware-designer-light.png"));
            w.trigger("view.theme.Dark");
        }
    }

private Q_SLOTS:
    void an_esp32_s3_is_drawn_and_its_link_moves()
    {
        auto w = std::make_unique<MainWindow>(Settings{}, false);
        w->resize(1400, 860);
        w->show();
        w->attach(std::make_unique<LoopbackTransport>(hub, engine, 1, protocol::Role::Editor),
                  "loop");
        w->poll();
        w->session()->req(protocol::req::New{});
        w->poll();
        QTRY_VERIFY(w->shell()->width() > 600);
        QVERIFY(w->editor()->add_object("esp32s3 /dev/ttyACM0", {80, 80}));
        w->poll();
        const editor::Rect r = node_rect(w->session()->snapshot.nodes[0], w->editor()->view);
        const QPoint mid(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2));
        QTest::mouseClick(w->view(), Qt::MiddleButton, {}, mid);
        QTRY_VERIFY(w->firmware_designer() && w->firmware_designer()->isVisible());
        FirmwareDesigner *d = w->firmware_designer();
        QCOMPARE(d->config().board, std::string("esp32-s3-devkitc-1"));
        QVERIFY(d->config().pins.empty());
        // all 36 GPIO pads, the bottom edge's twelve among them
        for (const int g : {0, 1, 3, 19, 20, 21, 35, 43, 44, 45, 46, 47, 48})
            QVERIFY2(d->board()->pad_of(g), qPrintable(QString::number(g)));
        QVERIFY(!d->board()->pad_of(26));
        // GPIO 19 is the USB link: a click there picks nothing; GPIO 4 can be touch
        QTest::mouseClick(d->board(), Qt::LeftButton, {},
                          (*d->board()->pad_of(19) + QPointF(-8, 0)).toPoint());
        QApplication::processEvents();
        QVERIFY(d->board()->selected() != 19);
        d->edit([](esp32::Config &c) {
            esp32::PinConfig p;
            p.gpio = 4;
            p.mode = esp32::Mode::Touch;
            c.pins.push_back(p);
            esp32::PinConfig led;
            led.gpio = 2;
            led.mode = esp32::Mode::Out;
            led.name = "led";
            c.pins.push_back(led);
        });
        // two I2C buses: "+ bus" offers I2C0 (Wire) and I2C1 (Wire1), any pins
        const auto button = [d](const QString &text) -> QPushButton * {
            for (QPushButton *b : d->findChildren<QPushButton *>())
                if (b->text() == text && b->isVisible())
                    return b;
            return nullptr;
        };
        QTRY_VERIFY(button(QStringLiteral("+ bus")) != nullptr);
        QMenu *menu = button(QStringLiteral("+ bus"))->menu();
        QVERIFY(menu);
        QCOMPARE(menu->actions().size(), qsizetype{3});
        QCOMPARE(menu->actions()[1]->text(), QStringLiteral("I2C1 (Wire1) — any pins"));
        menu->actions()[1]->trigger(); // I2C1 first: on the usual pins 8, 9
        QApplication::processEvents();
        QVERIFY(d->add_i2c_bus(1));
        QVERIFY(!d->add_i2c_bus(1));
        QCOMPARE(d->config().buses.size(), std::size_t{2});
        QCOMPARE(d->config().buses[0].name, std::string("i2c1"));
        QCOMPARE(d->config().buses[0].controller, 1);
        QCOMPARE(d->config().buses[0].sda, 8);
        QCOMPARE(d->config().buses[1].name, std::string("i2c0"));
        QCOMPARE(d->config().buses[1].controller, 0);
        QVERIFY(d->config().buses[1].sda != 8);
        // the first bus to I2C0 in its card: swapped with the other, the names follow
        QList<QComboBox *> ctl;
        QTRY_VERIFY((ctl = d->findChildren<QComboBox *>(QStringLiteral("i2c_controller"))).size() ==
                    2);
        const int i0 = ctl[0]->findData(1);
        QVERIFY(ctl[0]->itemText(i0).contains(QStringLiteral("swap with")));
        ctl[0]->setCurrentIndex(i0);
        Q_EMIT ctl[0]->activated(i0);
        QApplication::processEvents();
        QCOMPARE(d->config().buses[0].controller, 0);
        QCOMPARE(d->config().buses[0].name, std::string("i2c0"));
        QCOMPARE(d->config().buses[1].controller, 1);
        QCOMPARE(d->config().buses[1].name, std::string("i2c1"));
        QVERIFY(esp32::problems(d->config()).empty());
        // a TM7711 pressure module: "+ bridge ADC" asks the chip; its card has OUT and SCK
        QTRY_VERIFY(button(QStringLiteral("+ bridge ADC")) != nullptr);
        QMenu *chips = button(QStringLiteral("+ bridge ADC"))->menu();
        QVERIFY(chips);
        QAction *tm = nullptr;
        for (QAction *a : chips->actions())
            if (a->text() == QStringLiteral("TM7711"))
                tm = a;
        QVERIFY(tm);
        tm->trigger();
        QApplication::processEvents();
        QCOMPARE(d->config().buses.size(), std::size_t{3});
        QCOMPARE(d->config().buses[2].kind, std::string("hx711"));
        QCOMPARE(d->config().buses[2].chip, std::string("tm7711"));
        QCOMPARE(d->config().buses[2].name, std::string("pressure"));
        QVERIFY(d->config().buses[2].dout >= 0 && d->config().buses[2].sck >= 0);
        QComboBox *input = nullptr;
        QTRY_VERIFY((input = d->findChild<QComboBox *>(QStringLiteral("bridge_input"))) != nullptr);
        QCOMPARE(input->itemText(1), QStringLiteral("temperature, 40 Hz"));
        input->setCurrentIndex(2);
        Q_EMIT input->activated(2);
        QApplication::processEvents();
        QCOMPARE(d->config().buses[2].pulses, 27);
        QVERIFY(esp32::problems(d->config()).empty());
        d->select_pin(4);
        // the link to UART0: GPIO 19 is free to pick, 43 is the link
        QComboBox *link = nullptr;
        QTRY_VERIFY((link = d->findChild<QComboBox *>(QStringLiteral("fwlink"))) != nullptr);
        const int uart = link->findData(QStringLiteral("uart"));
        QVERIFY(uart > 0);
        link->setCurrentIndex(uart);
        Q_EMIT link->activated(uart);
        QApplication::processEvents();
        QCOMPARE(d->config().link, std::string("uart"));
        QTest::mouseClick(d->board(), Qt::LeftButton, {},
                          (*d->board()->pad_of(19) + QPointF(-8, 0)).toPoint());
        QTRY_COMPARE(d->board()->selected(), 19);
        d->select_pin(4);
        QApplication::processEvents();
        QTest::qWait(50);
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty())
            w->grab().save(dir + QStringLiteral("/firmware-designer-esp32s3.png"));
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty()) {
            // the bridge ADC's card, at the bottom of the side
            d->select_pin(d->config().buses[2].dout);
            QApplication::processEvents();
            for (QScrollArea *a : d->findChildren<QScrollArea *>())
                a->verticalScrollBar()->setValue(a->verticalScrollBar()->maximum());
            QApplication::processEvents();
            w->grab().save(dir + QStringLiteral("/firmware-designer-bridge.png"));
        }
        QVERIFY(esp32::problems(d->config()).empty());
        d->close_back(true);
        w->poll();
        // led, pressure.tare; touch4, pressure.value
        QCOMPARE(w->session()->snapshot.nodes[0].ports.inlets.size(), std::size_t{2});
        QCOMPARE(w->session()->snapshot.nodes[0].ports.outlets.size(), std::size_t{2});
    }

    void a_pico_2_is_drawn_with_its_pins_and_led()
    {
        auto w = std::make_unique<MainWindow>(Settings{}, false);
        w->resize(1400, 860);
        w->show();
        w->attach(std::make_unique<LoopbackTransport>(hub, engine, 1, protocol::Role::Editor),
                  "loop");
        w->poll();
        w->session()->req(protocol::req::New{});
        w->poll();
        QTRY_VERIFY(w->shell()->width() > 600);
        QVERIFY(w->editor()->add_object("pico2 /dev/ttyACM0", {80, 80}));
        w->poll();
        const editor::Rect r = node_rect(w->session()->snapshot.nodes[0], w->editor()->view);
        const QPoint mid(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2));
        QTest::mouseClick(w->view(), Qt::MiddleButton, {}, mid);
        QTRY_VERIFY(w->firmware_designer() && w->firmware_designer()->isVisible());
        FirmwareDesigner *d = w->firmware_designer();
        QCOMPARE(d->config().board, std::string("rpipico2"));
        QCOMPARE(d->config().pins.size(), std::size_t{1}); // the LED
        // the 26 header GPIOs, and the LED on the board itself
        for (const int g : {0, 1, 15, 16, 22, 25, 26, 27, 28})
            QVERIFY2(d->board()->pad_of(g), qPrintable(QString::number(g)));
        QVERIFY(!d->board()->pad_of(23));
        QVERIFY(!d->board()->pad_of(29));
        // a click on the LED's pad picks GP25; one on GP26 picks it
        QTest::mouseClick(d->board(), Qt::LeftButton, {},
                          (*d->board()->pad_of(25) + QPointF(-8, 0)).toPoint());
        QTRY_COMPARE(d->board()->selected(), 25);
        QTest::mouseClick(d->board(), Qt::LeftButton, {},
                          (*d->board()->pad_of(26) + QPointF(8, 0)).toPoint());
        QTRY_COMPARE(d->board()->selected(), 26);
        d->edit([](esp32::Config &c) {
            esp32::PinConfig p;
            p.gpio = 26;
            p.mode = esp32::Mode::Adc;
            p.name = "pot";
            c.pins.push_back(p);
            esp32::BusConfig bus;
            bus.kind = "hx711";
            bus.name = "pressure";
            bus.chip = "tm7711";
            bus.dout = 14;
            bus.sck = 15;
            c.buses.push_back(bus);
        });
        // a UART: UART0 first; its TX moved to a pin of UART1 takes RX there
        const auto uart_item = [d] { // of "+ bus", beside the I2C ones
            return d->findChild<QAction *>(QStringLiteral("add_uart"));
        };
        QTRY_VERIFY(uart_item() != nullptr);
        QVERIFY(uart_item()->isEnabled());
        uart_item()->trigger();
        QApplication::processEvents();
        QCOMPARE(d->config().buses.back().name, std::string("uart0"));
        QCOMPARE(d->config().buses.back().tx, 0);
        QCOMPARE(d->config().buses.back().rx, 1);
        QComboBox *tx = nullptr;
        QTRY_VERIFY((tx = d->findChild<QComboBox *>(QStringLiteral("uart_tx"))) != nullptr);
        const int gp8 = tx->findData(8);
        QVERIFY(gp8 >= 0);
        tx->setCurrentIndex(gp8);
        Q_EMIT tx->activated(gp8);
        QApplication::processEvents();
        QCOMPARE(d->config().buses.back().tx, 8);
        QCOMPARE(d->config().buses.back().rx, 9);
        QCOMPARE(d->config().buses.back().name, std::string("uart1")); // the name follows
        // a sensor on it, and one on a second UART: a name of its own
        const auto add_sensor = [d] {
            QPushButton *adds = nullptr;
            QTRY_VERIFY((adds = d->findChild<QPushButton *>(QStringLiteral("uart_add_sensor"))) !=
                        nullptr);
            QCOMPARE(adds->menu()->actions()[0]->text(), QStringLiteral("MH-Z19B CO2"));
            adds->menu()->actions()[0]->trigger();
            QApplication::processEvents();
        };
        add_sensor();
        QCOMPARE(d->config().buses.back().devices.size(), std::size_t{1});
        QCOMPARE(d->config().buses.back().devices[0].type, std::string("mhz19b"));
        QCOMPARE(d->config().buses.back().devices[0].rate_hz, 0.2);
        QVERIFY(!d->findChild<QPushButton *>(QStringLiteral("uart_add_sensor"))); // one a line
        QVERIFY(d->add_uart_bus());
        QApplication::processEvents();
        QCOMPARE(d->config().buses.back().name, std::string("uart0"));
        add_sensor();
        QCOMPARE(d->config().buses.back().devices[0].name, std::string("mhz19b2"));
        QVERIFY(!d->add_uart_bus()); // both are taken
        QVERIFY(!uart_item()->isEnabled());
        QVERIFY(esp32::problems(d->config()).empty());
        d->edit([](esp32::Config &c) { c.buses.pop_back(); });
        QApplication::processEvents();
        QVERIFY(esp32::problems(d->config()).empty());
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty()) {
            d->select_pin(8);
            QApplication::processEvents();
            for (QScrollArea *a : d->findChildren<QScrollArea *>())
                a->verticalScrollBar()->setValue(0);
            QApplication::processEvents();
            w->grab().save(dir + QStringLiteral("/firmware-designer-uart.png"));
        }
        d->edit([](esp32::Config &c) { c.buses.pop_back(); });
        QApplication::processEvents();
        // "+ bus": I2C0, I2C1 with their pins, and the PIO: two pins in a row, as many buses as
        // there are state machines
        const auto button = [d](const QString &text) -> QPushButton * {
            for (QPushButton *b : d->findChildren<QPushButton *>())
                if (b->text() == text && b->isVisible())
                    return b;
            return nullptr;
        };
        QTRY_VERIFY(button(QStringLiteral("+ bus")) != nullptr);
        QMenu *menu = button(QStringLiteral("+ bus"))->menu();
        QVERIFY(menu);
        QCOMPARE(menu->actions().size(), qsizetype{4});
        QVERIFY(menu->actions()[0]->text().startsWith(QStringLiteral("I2C0 — SDA GP0/GP4")));
        QVERIFY(menu->actions()[2]->text().startsWith(QStringLiteral("PIO")));
        menu->actions()[2]->trigger();
        QApplication::processEvents();
        QVERIFY(d->add_i2c_bus(esp32::pio_i2c));
        QCOMPARE(d->config().buses.size(), std::size_t{3});
        QVERIFY(d->config().buses[1].pio);
        QCOMPARE(d->config().buses[1].name, std::string("pio"));
        QCOMPARE(d->config().buses[1].sda, 0);
        QCOMPARE(d->config().buses[1].scl, 1);
        QCOMPARE(d->config().buses[2].name, std::string("pio2"));
        QCOMPARE(d->config().buses[2].sda, 2);
        QCOMPARE(d->config().buses[2].scl, 3);
        QVERIFY(esp32::problems(d->config()).empty());
        // the first one to I2C0 in its card: GP0/GP1 are I2C0's, they stay; the name follows
        QList<QComboBox *> ctl;
        QTRY_VERIFY((ctl = d->findChildren<QComboBox *>(QStringLiteral("i2c_controller"))).size() ==
                    2);
        QCOMPARE(ctl[0]->currentData().toInt(), esp32::pio_i2c);
        const int i0 = ctl[0]->findData(1);
        QVERIFY(i0 >= 0);
        ctl[0]->setCurrentIndex(i0);
        Q_EMIT ctl[0]->activated(i0);
        QApplication::processEvents();
        QVERIFY(!d->config().buses[1].pio);
        QCOMPARE(d->config().buses[1].name, std::string("i2c0"));
        QCOMPARE(d->config().buses[1].sda, 0);
        QCOMPARE(d->config().buses[1].scl, 1);
        QCOMPARE(esp32::i2c_controller_of(d->config(), 1), 1);
        QVERIFY(esp32::problems(d->config()).empty());
        d->select_pin(26);
        QApplication::processEvents();
        QTest::qWait(50);
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty())
            w->grab().save(dir + QStringLiteral("/firmware-designer-pico2.png"));
        QVERIFY(esp32::problems(d->config()).empty());
        d->close_back(true);
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes[0].ports.inlets.size(), std::size_t{2}); // led, tare
        QCOMPARE(w->session()->snapshot.nodes[0].ports.outlets.size(),
                 std::size_t{2}); // pot, pressure.value
    }

    void a_black_pill_is_drawn_with_its_pins_and_buses()
    {
        auto w = std::make_unique<MainWindow>(Settings{}, false);
        w->resize(1400, 860);
        w->show();
        w->attach(std::make_unique<LoopbackTransport>(hub, engine, 1, protocol::Role::Editor),
                  "loop");
        w->poll();
        w->session()->req(protocol::req::New{});
        w->poll();
        QTRY_VERIFY(w->shell()->width() > 600);
        QVERIFY(w->editor()->add_object("blackpill /dev/ttyACM0", {80, 80}));
        w->poll();
        const editor::Rect r = node_rect(w->session()->snapshot.nodes[0], w->editor()->view);
        const QPoint mid(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2));
        QTest::mouseClick(w->view(), Qt::MiddleButton, {}, mid);
        QTRY_VERIFY(w->firmware_designer() && w->firmware_designer()->isVisible());
        FirmwareDesigner *d = w->firmware_designer();
        QCOMPARE(d->config().board, std::string("blackpill_f411ce"));
        QCOMPARE(d->config().pins.at(0).gpio, 45); // the LED on PC13

        // a click on PA0's pad (left header, sixth) picks it; ADC there
        const auto pa0 = d->board()->pad_of(0);
        QVERIFY(pa0);
        QVERIFY(!d->board()->pad_of(27)); // no PB11 on this chip
        QTest::mouseClick(d->board(), Qt::LeftButton, {}, (*pa0 + QPointF(-8, 0)).toPoint());
        QTRY_COMPARE(d->board()->selected(), 0);
        d->edit([](esp32::Config &c) {
            esp32::PinConfig p;
            p.gpio = 0;
            p.mode = esp32::Mode::Adc;
            c.pins.push_back(p);
        });
        const auto button = [d](const QString &text) -> QPushButton * {
            for (QPushButton *b : d->findChildren<QPushButton *>())
                if (b->text() == text && b->isVisible())
                    return b;
            return nullptr;
        };
        // "+ bus" asks which controller: I2C1 (PB7/PB6), then I2C2 (PB3/PB10)
        QTRY_VERIFY(button(QStringLiteral("+ bus")) != nullptr);
        QMenu *menu = button(QStringLiteral("+ bus"))->menu();
        QVERIFY(menu);
        QCOMPARE(menu->actions().size(), qsizetype{4});
        QVERIFY(menu->actions()[0]->text().startsWith(QStringLiteral("I2C1 — SDA PB7/PB9")));
        menu->actions()[0]->trigger();
        QApplication::processEvents();
        QVERIFY(d->add_i2c_bus(2));
        QVERIFY(!d->add_i2c_bus(1)); // a bus is on it
        QApplication::processEvents();
        QCOMPARE(d->config().buses.size(), std::size_t{2});
        QCOMPARE(d->config().buses[0].name, std::string("i2c1"));
        QCOMPARE(d->config().buses[0].sda, 23);
        QCOMPARE(d->config().buses[0].scl, 22);
        QCOMPARE(d->config().buses[1].sda, 19);
        QCOMPARE(d->config().buses[1].scl, 26);
        QTRY_VERIFY(!button(QStringLiteral("+ bus"))->menu()->actions()[0]->isEnabled());
        // the second bus moves to I2C3 in its card: PB4/PA8, and its pin lists are I2C3's
        QList<QComboBox *> ctl;
        QTRY_VERIFY((ctl = d->findChildren<QComboBox *>(QStringLiteral("i2c_controller"))).size() ==
                    2);
        QComboBox *second = ctl[1];
        const int i3 = second->findData(3);
        QVERIFY(i3 >= 0);
        second->setCurrentIndex(i3);
        Q_EMIT second->activated(i3);
        QApplication::processEvents();
        QCOMPARE(d->config().buses[1].sda, 20);
        QCOMPARE(d->config().buses[1].scl, 8);
        QCOMPARE(d->config().buses[1].name, std::string("i2c3")); // the name follows
        QVERIFY(esp32::problems(d->config()).empty());
        QApplication::processEvents();
        QTest::qWait(50);
        if (const QString dir = qEnvironmentVariable("HY_SCREENSHOTS"); !dir.isEmpty())
            w->grab().save(dir + QStringLiteral("/firmware-designer-blackpill.png"));
        d->close_back(true);
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes[0].ports.outlets.size(), std::size_t{1}); // adc_pa0
        QCOMPARE(w->session()->snapshot.nodes[0].ports.outlets[0].name, std::string("adc_pa0"));
    }

    void the_middle_button_opens_it_and_pins_and_sensors_become_ports()
    {
        auto w = std::make_unique<MainWindow>(Settings{}, false);
        w->resize(1400, 860);
        w->show();
        w->attach(std::make_unique<LoopbackTransport>(hub, engine, 1, protocol::Role::Editor),
                  "loop");
        w->poll();
        w->session()->req(protocol::req::New{});
        w->poll();
        QTRY_VERIFY(w->shell()->width() > 600);
        QVERIFY(w->editor()->add_object("esp32 /dev/ttyUSB0", {80, 80}));
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{1});
        const NodeId id = w->session()->snapshot.nodes[0].id;
        QCOMPARE(w->session()->snapshot.nodes[0].ports.inlets.size(), std::size_t{1}); // led

        // the middle button opens the designer
        const editor::Rect r = node_rect(w->session()->snapshot.nodes[0], w->editor()->view);
        const QPoint mid(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2));
        QTest::mouseClick(w->view(), Qt::MiddleButton, {}, mid);
        QTRY_VERIFY(w->firmware_designer() && w->firmware_designer()->isVisible());
        FirmwareDesigner *d = w->firmware_designer();
        QCOMPARE(d->node(), id);
        QCOMPARE(d->config().pins.size(), std::size_t{1});

        // GPIO 34 on the board: picked, made an ADC input
        const auto pad = d->board()->pad_of(34);
        QVERIFY(pad);
        QTest::mouseClick(d->board(), Qt::LeftButton, {}, pad->toPoint());
        QCOMPARE(d->board()->selected(), 34);
        QApplication::processEvents();
        const auto button = [d](const QString &text) -> QPushButton * {
            for (QPushButton *b : d->findChildren<QPushButton *>())
                if (b->text() == text && b->isVisible())
                    return b;
            return nullptr;
        };
        QTRY_VERIFY(button(QStringLiteral("ADC")) != nullptr);
        QVERIFY(!button(QStringLiteral("DAC"))->isEnabled()); // GPIO 34 has none
        button(QStringLiteral("ADC"))->click();
        QApplication::processEvents();
        QCOMPARE(d->config().pins.size(), std::size_t{2});
        QCOMPARE(d->config().pins[1].mode, esp32::Mode::Adc);

        // an I2C bus with a sensor: "+ bus" asks which controller, I2C0 (Wire) here
        QTRY_VERIFY(button(QStringLiteral("+ bus")) != nullptr);
        QVERIFY(button(QStringLiteral("+ bus"))->menu());
        button(QStringLiteral("+ bus"))->menu()->actions()[0]->trigger();
        QApplication::processEvents();
        QTRY_VERIFY(button(QStringLiteral("+ sensor")) != nullptr);
        button(QStringLiteral("+ sensor"))->click();
        QApplication::processEvents();
        QCOMPARE(d->config().buses.size(), std::size_t{1});
        QCOMPARE(d->config().buses[0].devices.size(), std::size_t{1});
        QVERIFY(d->problems_label()->text().contains(QStringLiteral("1 inlet and 2 outlets")));

        // nothing reached the node yet
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes[0].ports.outlets.size(), std::size_t{0});

        // Flash: the config goes to the node first (new ports), then `flash`
        ui_got.clear();
        QTRY_VERIFY(d->flash_button()->isEnabled() || pump(*w));
        d->flash_button()->click();
        QTRY_VERIFY(!ui_got.empty() || pump(*w));
        QCOMPARE(ui_got.back(), std::string("flash"));
        // PlatformIO's progress and output, from the node's ui_state
        QTRY_VERIFY(d->log_view()->toPlainText().contains(QStringLiteral("Writing at")) ||
                    pump(*w));
        QVERIFY(!d->flash_button()->isEnabled()); // busy
        select_and_shoot(*w, *d);
        const protocol::NodeView *n = w->session()->snapshot.node(id);
        QVERIFY(n);
        QVERIFY(config_of(*n).find("\"mode\":\"adc\"") != std::string::npos);
        QCOMPARE(n->ports.outlets.size(), std::size_t{2});
        QCOMPARE(n->ports.outlets[1].name, std::string("bh1750.lux"));

        // a change and Esc: applied, closed
        d->edit([](esp32::Config &c) { c.pins[0].name = "lamp"; });
        QTest::keyClick(d, Qt::Key_Escape);
        QVERIFY(!d->isVisible());
        w->poll();
        QCOMPARE(w->session()->snapshot.node(id)->ports.inlets[0].name, std::string("lamp"));

        // a config with a problem is not applied
        QTest::mouseClick(w->view(), Qt::MiddleButton, {}, mid);
        QTRY_VERIFY(d->isVisible());
        QCOMPARE(d->config().pins[0].name, std::string("lamp")); // loaded from the node
        d->edit([](esp32::Config &c) { c.pins[0].gpio = 1; });   // the link's TX
        QVERIFY(d->problems_label()->text().contains(QStringLiteral("reserved")));
        QVERIFY(!d->flash_button()->isEnabled());
        QVERIFY(!d->apply());
        d->close_back(false);
    }

    // X-42: a stepper's card, its pins and options, with a sensor bus next to it
    void a_stepper_card_is_made_and_edited()
    {
        auto w = std::make_unique<MainWindow>(Settings{}, false);
        w->resize(1400, 860);
        w->show();
        w->attach(std::make_unique<LoopbackTransport>(hub, engine, 1, protocol::Role::Editor),
                  "loop");
        w->poll();
        w->session()->req(protocol::req::New{});
        w->poll();
        QTRY_VERIFY(w->shell()->width() > 600);
        QVERIFY(w->editor()->add_object("esp32 /dev/ttyUSB0", {80, 80}));
        w->poll();
        const editor::Rect r = node_rect(w->session()->snapshot.nodes[0], w->editor()->view);
        const QPoint mid(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2));
        QTest::mouseClick(w->view(), Qt::MiddleButton, {}, mid);
        QTRY_VERIFY(w->firmware_designer() && w->firmware_designer()->isVisible());
        FirmwareDesigner *d = w->firmware_designer();
        const auto button = [d](const QString &text) -> QPushButton * {
            for (QPushButton *b : d->findChildren<QPushButton *>())
                if (b->text() == text && b->isVisible())
                    return b;
            return nullptr;
        };
        QTRY_VERIFY(button(QStringLiteral("+ stepper")) != nullptr);
        button(QStringLiteral("+ stepper"))->click();
        QApplication::processEvents();
        QCOMPARE(d->config().buses.size(), std::size_t{1});
        QCOMPARE(d->config().buses[0].kind, std::string("stepper"));
        QVERIFY(d->config().buses[0].step >= 0 && d->config().buses[0].dir >= 0);
        // EN and HOME on: the card is made again with their options
        d->edit([](esp32::Config &c) {
            c.buses[0].en = 27;
            c.buses[0].home = 34; // no pull there
            c.buses[0].home_pull = esp32::Pull::None;
        });
        QApplication::processEvents();
        d->edit([](esp32::Config &c) { c.buses[0].max_speed = 2500; }, false);
        QApplication::processEvents();
        QVERIFY(d->add_i2c_bus(1)); // "+ bus", I2C0
        QApplication::processEvents();
        button(QStringLiteral("+ sensor"))->click();
        QApplication::processEvents();
        button(QStringLiteral("+ stepper"))->click();
        QApplication::processEvents();
        QCOMPARE(d->config().buses.size(), std::size_t{3});
        // a pad of the stepper: its role on the board
        const auto pad = d->board()->pad_of(27);
        QVERIFY(pad);
        QTest::mouseClick(d->board(), Qt::LeftButton, {}, pad->toPoint());
        QApplication::processEvents();
        QVERIFY(esp32::problems(d->config()).empty());
        // close and open again: loaded from the node
        QTest::keyClick(d, Qt::Key_Escape);
        w->poll();
        QTest::mouseClick(w->view(), Qt::MiddleButton, {}, mid);
        QTRY_VERIFY(d->isVisible());
        QCOMPARE(d->config().buses.size(), std::size_t{3});
        d->close_back(false);
    }

    void ctrl_z_goes_through_the_edits()
    {
        auto w = std::make_unique<MainWindow>(Settings{}, false);
        w->resize(1400, 860);
        w->show();
        w->activateWindow();
        w->attach(std::make_unique<LoopbackTransport>(hub, engine, 1, protocol::Role::Editor),
                  "loop");
        w->poll();
        w->session()->req(protocol::req::New{});
        w->poll();
        QTRY_VERIFY(w->shell()->width() > 600);
        QVERIFY(w->editor()->add_object("esp32 /dev/ttyUSB0", {80, 80}));
        w->poll();
        const editor::Rect r = node_rect(w->session()->snapshot.nodes[0], w->editor()->view);
        const QPoint mid(static_cast<int>(r.x + r.w / 2), static_cast<int>(r.y + r.h / 2));
        QTest::mouseClick(w->view(), Qt::MiddleButton, {}, mid);
        QTRY_VERIFY(w->firmware_designer() && w->firmware_designer()->isVisible());
        FirmwareDesigner *d = w->firmware_designer();
        // as a user's keys: to the widget with the focus, through the window's shortcuts
        const auto keys = [&](Qt::Key k, Qt::KeyboardModifiers m) {
            QTest::keyClick(w->windowHandle(), k, m);
            QApplication::processEvents();
        };
        const auto back = [&] { keys(Qt::Key_Z, Qt::ControlModifier); };
        const auto forth = [&] { keys(Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier); };
        const auto button = [d](const QString &text) -> QPushButton * {
            for (QPushButton *b : d->findChildren<QPushButton *>())
                if (b->text() == text && b->isVisible())
                    return b;
            return nullptr;
        };
        QTRY_COMPARE(QApplication::focusWidget(), d);

        // nothing to undo here: the patch behind keeps its node
        const esp32::Config first = d->config();
        back();
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{1});
        QVERIFY(d->config() == first);

        // a button's edit, back and forth; the pin that was picked is picked again
        d->select_pin(25);
        QApplication::processEvents();
        button(QStringLiteral("output"))->click();
        QApplication::processEvents();
        const esp32::Config with_pin = d->config();
        QVERIFY(with_pin != first);
        d->select_pin(34);
        back();
        QVERIFY(d->config() == first);
        QCOMPARE(d->board()->selected(), 25);
        forth();
        QVERIFY(d->config() == with_pin);
        keys(Qt::Key_Z, Qt::ControlModifier);
        keys(Qt::Key_Y, Qt::ControlModifier);
        QVERIFY(d->config() == with_pin);

        // typing in a field is one step, undone from the field itself; the keys stay here after
        QLineEdit *name = nullptr;
        for (QLineEdit *e : d->findChildren<QLineEdit *>())
            if (e->isVisible() && !qobject_cast<QAbstractSpinBox *>(e->parentWidget())) {
                name = e;
                break;
            }
        QVERIFY(name);
        name->setFocus();
        for (const Qt::Key k : {Qt::Key_L, Qt::Key_E, Qt::Key_D})
            QTest::keyClick(w->windowHandle(), k);
        const esp32::Config named = d->config();
        QVERIFY(std::ranges::contains(named.pins, std::string("led"), &esp32::PinConfig::name));
        back();
        QVERIFY(d->config() == with_pin);
        QCOMPARE(QApplication::focusWidget(), d);
        forth();
        QVERIFY(d->config() == named);

        // Revert is a step too, and a new edit drops what was undone
        button(QStringLiteral("Revert"))->click();
        QApplication::processEvents();
        QVERIFY(d->config() == first);
        back();
        QVERIFY(d->config() == named);
        QVERIFY(d->add_uart_bus());
        QVERIFY(!d->redo());
        back();
        QVERIFY(d->config() == named);
        back();
        back();
        back();
        QVERIFY(d->config() == first);
        w->poll();
        QCOMPARE(w->session()->snapshot.nodes.size(), std::size_t{1});

        // opened again: a history of its own
        QVERIFY(d->redo());
        d->close_back(true);
        w->poll();
        QTest::mouseClick(w->view(), Qt::MiddleButton, {}, mid);
        QTRY_VERIFY(d->isVisible());
        QVERIFY(!d->undo());
        QVERIFY(!d->redo());
        d->close_back(false);
    }
};

QTEST_MAIN(FirmwareDesignerTest)
#include "firmware_designer_test.moc"

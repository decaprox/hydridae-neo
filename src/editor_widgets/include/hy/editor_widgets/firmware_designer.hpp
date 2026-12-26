// The firmware designer of an `esp32`, `esp32s3`, `blackpill` or `pico2` node (a middle click on
// it, or the inspector's button): over the main window like the large code editor. On the left the
// board, drawn, with each pad's port as a coloured tag; a click picks a pin. On the right what the
// picked pin does (input, output, ADC, PWM, DAC, touch, servo and their settings) and the I2C buses
// with their sensors. Below: what is wrong with the firmware, and PlatformIO's progress and output
// when it builds or flashes.
//
// Edits stay here until they are applied: Esc, a click outside or "Done" apply them (the node is
// made again with the new ports); Build and Flash apply first. "Revert" goes back to the node's.
// Ctrl+Z and Ctrl+Shift+Z (Ctrl+Y) go through the edits made since it opened, from any field here;
// the patch's own undo is not reached while the window is open.
#pragma once

#include <functional>
#include <optional>
#include <string_view>
#include <vector>

#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include "hy/core/graph.hpp"
#include "hy/editor_core/look.hpp"
#include "hy/esp32/config.hpp"

class QLabel;
class QPainter;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace hy::editor {
class Editor;
}

namespace hy::editor_widgets {

/// The board, drawn: an ESP32 module (WROOM-32, S3-WROOM-1) with its pads on three sides, or the
/// Black Pill with its two headers; each pad's tag; a click picks a pin.
class BoardView : public QWidget
{
    Q_OBJECT
public:
    explicit BoardView(QWidget *parent);
    void set_look(const editor::Look &look);
    void set_config(const esp32::Config *c)
    {
        cfg_ = c;
        update();
    }
    void set_selected(int gpio);
    int selected() const noexcept { return selected_; }
    /// Where the pad of `gpio` is drawn (for tests); null when the module has no such pad.
    std::optional<QPointF> pad_of(int gpio) const;
    QSize minimumSizeHint() const override { return {420, 420}; }

Q_SIGNALS:
    void pin_clicked(int gpio);

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;

private:
    struct Geo
    {
        QRectF board;
        float pitch = 0, pad = 0;
    };
    Geo geo() const;
    /// Every pad: where it is (on the module's edge) and which side (0 left, 1 right, 2 bottom).
    struct Pad
    {
        esp32::HeaderPin h;
        QPointF at;
        int side = 0;
    };
    std::vector<Pad> pads() const;
    int gpio_at(QPointF p) const;
    void paint_pill(QPainter &p) const; // the Black Pill's board, under its pads
    void paint_pico(QPainter &p) const; // the Pico 2's board, under its pads
    const esp32::Config *cfg_ = nullptr;
    editor::Look look_ = editor::Look::dark();
    int selected_ = -1, hover_ = -1;
};

class FirmwareDesigner : public QWidget
{
    Q_OBJECT
public:
    explicit FirmwareDesigner(QWidget *host);
    void set_look(const editor::Look &look);
    /// Opens on the node `id` (an `esp32`) of `ed`'s patch.
    void open(editor::Editor &ed, NodeId id);
    /// Folds back; `apply`: what was changed goes to the node first.
    void close_back(bool apply);
    NodeId node() const noexcept { return id_; }

    const esp32::Config &config() const noexcept { return cfg_; }
    /// Changes the config as the side panel does (tests, and the panel itself).
    void edit(const std::function<void(esp32::Config &)> &change, bool rebuild = true);
    void select_pin(int gpio);
    /// One edit back, or forward again; the pin that was picked at the edit is picked. Typing in
    /// one field without a pause is one edit. False when there is nothing (or no right) to.
    bool undo();
    bool redo();
    /// A new I2C bus on that controller (1-based: an STM32's I2C1…, an ESP32's I2C0 is 1), on
    /// free pins. False when a bus is on it already or no pins are free.
    bool add_i2c_bus(int controller);
    /// A new bridge ADC (BridgeChip id) with OUT and SCK on two free pins. False: none free.
    bool add_bridge(std::string_view chip);
    /// A new UART bus, with no sensor yet. False: no UART or no pins are free.
    bool add_uart_bus();
    /// The changed config to the node (nothing when it did not change). False if it has problems.
    bool apply();
    void build(bool flash);

    BoardView *board() const noexcept { return board_; }
    QPushButton *flash_button() const noexcept { return flash_; }
    QPushButton *build_button() const noexcept { return build_; }
    QLabel *problems_label() const noexcept { return problems_; }
    QPlainTextEdit *log_view() const noexcept { return log_; }

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    bool event(QEvent *e) override;

private:
    void place();
    void style();
    void load_from_node();
    std::string node_json() const;  // the node's config, canonical
    std::string node_board() const; // the board its type is for (Board::id)
    void refresh();                 // status, progress, log, buttons (timer)
    void changed(bool rebuild);     // after an edit
    /// The config before an edit, and the pin picked at it.
    struct Step
    {
        esp32::Config cfg;
        int selected = -1;
    };
    void remember(esp32::Config before, QObject *field); // a step for undo()
    bool step(std::vector<Step> &from, std::vector<Step> &to);
    bool history_key(QEvent *e); // Ctrl+Z and the like: taken here
    void rebuild_side();
    void add_pin_editor(QVBoxLayout *lay);
    void add_buses(QVBoxLayout *lay); // the I2C ones; "+ bus" makes a UART too
    void add_steppers(QVBoxLayout *lay);
    void add_bridges(QVBoxLayout *lay); // HX711-kind ADCs: load cells, pressure sensors
    void add_uarts(QVBoxLayout *lay);   // their cards, under the I2C ones
    QWidget *uart_sensor_row(QWidget *card, std::size_t bus, std::size_t device);
    void add_upload(QVBoxLayout *lay); // the link and the flashing, where a board has choices
    esp32::PinConfig *selected_pin();

    editor::Editor *ed_ = nullptr;
    NodeId id_{};
    esp32::Config cfg_;
    std::string loaded_; // to_json of what the node has (or was last sent)
    std::string seen_;   // the node's config at the last look
    bool rebuild_pending_ = false;
    std::vector<Step> undo_, redo_;
    QPointer<QObject> typing_; // the field of the last step: what follows at once joins it
    QElapsedTimer typed_;
    int selected_ = -1;
    editor::Look look_ = editor::Look::dark();
    QTimer timer_;

    QWidget *frame_;
    QLabel *title_ = nullptr, *port_ = nullptr, *dot_ = nullptr, *state_ = nullptr;
    QPushButton *revert_ = nullptr, *build_ = nullptr, *flash_ = nullptr, *done_ = nullptr;
    QPushButton *log_toggle_ = nullptr;
    BoardView *board_ = nullptr;
    QScrollArea *side_ = nullptr;
    QLabel *problems_ = nullptr, *phase_ = nullptr;
    QProgressBar *progress_ = nullptr;
    QPlainTextEdit *log_ = nullptr;
    std::string shown_log_, shown_phase_;
};

} // namespace hy::editor_widgets

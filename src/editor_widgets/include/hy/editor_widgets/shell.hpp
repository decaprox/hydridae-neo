// The shell of the main window (06-editor §2, §10, §12, §14; M12-02): the canvas fills the window
// and a few small widgets lie over it. They are children of the shell, not docks and not
// `Qt::Tool` windows (on Wayland the application does not place such windows).
//   - the menu button with the LED of the connection (top left) and the menu header,
//   - the "Patch | Panel" switch with the run button (top centre),
//   - the breadcrumbs of the open subpatches (right of the menu button),
//   - in Present, a hot corner at the top right: the mouse there opens the presets,
//   - the name of the engine's host, dim, in the top right corner,
//   - the log, a dim watermark in the bottom right corner,
//   - the floating windows (Palette, Inspector, Log window: floating_window.hpp), kept inside it.
// They are drawn as trays and tables (editor-style §4.12), without frames or shadows. Pictures
// follow `docs/internals/editor-style` (D1, D2, N1, N6).
#pragma once

#include <QPixmap>

#include <vector>

#include <QLabel>
#include <QStackedWidget>
#include <QString>
#include <QStringList>
#include <QWidget>

#include "hy/editor_core/look.hpp"

class QPainter;
class QPushButton;

namespace hy::editor_widgets {

class FloatingWindow;

/// What the LED says (by its shape, not by colour): a filled square — connected, the role of
/// editor; an outline — connected, read-only; a crossed square — no connection.
enum class Link { Editor, ReadOnly, Lost };

/// Draws the LED of `link` in the square `r`, in the colour `ink`.
void paint_led(QPainter &p, const QRectF &r, Link link, const QColor &ink);

/// The menu button: three bars and the LED in its lower right corner, 30 × 30 px.
class MenuButton : public QWidget
{
    Q_OBJECT
public:
    explicit MenuButton(QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    void set_scale(double scale);
    void set_link(Link link);
    Link link() const noexcept { return link_; }
    /// The menu is open: the fill of the tray is that of hover.
    void set_open(bool open);
    QSize sizeHint() const override;

Q_SIGNALS:
    void pressed();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void enterEvent(QEnterEvent *) override;
    void leaveEvent(QEvent *) override;

private:
    editor::Look look_ = editor::Look::dark();
    double scale_ = 1;
    Link link_ = Link::Lost;
    bool open_ = false, hover_ = false;
};

/// The header of the menu: the LED, the address (monospace), the role, and one action: "Take lock"
/// for a read-only client, "Cancel" while connecting, "Retry" after the connection was lost.
class MenuHeader : public QWidget
{
    Q_OBJECT
public:
    explicit MenuHeader(QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    void set_state(Link link, const QString &address, const QString &role, const QString &action);
    Link link() const noexcept { return link_; }
    QString address() const;
    QString role() const;
    /// The text of the action button; empty: no action.
    QString action_text() const;
    QPushButton *action_button() noexcept { return action_; }

Q_SIGNALS:
    void action_clicked();

private:
    class Led;
    Led *led_;
    QLabel *address_, *role_;
    QPushButton *action_;
    Link link_ = Link::Lost;
};

/// The switch: the tabs "Patch | Panel", the lock button (a padlock: closed while the canvas is
/// locked) and the presets button (three sliders) in a tray of 184 × 30 px.
class ModePill : public QWidget
{
    Q_OBJECT
public:
    enum class Part { Patch, Panel, Run, Presets }; // Run: the lock button
    explicit ModePill(QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    void set_scale(double scale);
    /// Which tab is the active one: the mode the window is in.
    enum class Mode { Patch, Panel };
    void set_mode(Mode mode);
    Mode mode() const noexcept { return mode_; }
    /// Lock (`Ctrl+E`, once "run mode"): the canvas is locked.
    void set_run(bool run);
    bool run() const noexcept { return run_; }
    /// The lock button works only for a client with the edit lock.
    void set_run_enabled(bool enabled);
    bool run_enabled() const noexcept { return run_enabled_; }
    /// The presets window is open: the button has the active fill.
    void set_presets_open(bool open);
    bool presets_open() const noexcept { return presets_open_; }
    QRect part_rect(Part part) const;
    QSize sizeHint() const override;

Q_SIGNALS:
    void patch_clicked();
    void panel_clicked();
    void run_clicked();
    void presets_clicked();

protected:
    bool event(QEvent *e) override;
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;

private:
    int px(int v) const { return static_cast<int>(v * scale_ + 0.5); }
    editor::Look look_ = editor::Look::dark();
    double scale_ = 1;
    bool run_ = false, run_enabled_ = true, presets_open_ = false;
    Mode mode_ = Mode::Patch;
};

/// The breadcrumbs of the open subpatches: "main › outer › inner"; a click on a level leaves the
/// subpatches below it. Shown only while a subpatch is open (06 §14).
class CrumbBar : public QWidget
{
    Q_OBJECT
public:
    explicit CrumbBar(QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    void set_crumbs(const QStringList &names);

Q_SIGNALS:
    /// A level was clicked: its index in the list given to `set_crumbs`.
    void level_clicked(int index);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    editor::Look look_ = editor::Look::dark();
};

/// The log as a watermark: the last ten lines, right-aligned, dim, with a halo of the colour of the
/// canvas so that it reads over the grid. The mouse goes through it to the canvas.
class LogMark : public QWidget
{
    Q_OBJECT
public:
    static constexpr int max_lines = 10;
    struct Line
    {
        QString time; // "11:42:07"
        QString node; // "#6", or empty
        QString text;
        bool error = false;
    };
    explicit LogMark(QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    void set_scale(double scale);
    /// Keeps the last `max_lines`.
    void set_lines(std::vector<Line> lines);
    const std::vector<Line> &lines() const noexcept { return lines_; }
    /// The size the ten lines need at the current scale.
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    int px(int v) const { return static_cast<int>(v * scale_ + 0.5); }
    editor::Look look_ = editor::Look::dark();
    double scale_ = 1;
    std::vector<Line> lines_;
};

/// The host the client is connected to, in the top right corner: dim monospace text with a halo of
/// the colour of the canvas, like the log. The mouse goes through it to the canvas.
class HostMark : public QWidget
{
    Q_OBJECT
public:
    explicit HostMark(QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    void set_scale(double scale);
    /// The host part of an engine address: "ws://pi.local:7777/x" → "pi.local", "[::1]:7777" →
    /// "::1".
    static QString host_of(const QString &address);
    void set_host(const QString &host);
    QString host() const { return host_; }
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QFont font() const;
    int px(int v) const { return static_cast<int>(v * scale_ + 0.5); }
    editor::Look look_ = editor::Look::dark();
    double scale_ = 1;
    QString host_;
};

/// The central widget: a stack (connect screen, patch view, panel) with the small widgets and the
/// floating windows over it. From the bottom: the stack, the log, the windows (the pinned ones
/// last), the menu button, the switch, the crumbs.
class Shell : public QWidget
{
    Q_OBJECT
public:
    explicit Shell(QWidget *parent = nullptr);
    ~Shell() override;
    QStackedWidget *stack() noexcept { return stack_; }
    MenuButton *menu_button() noexcept { return button_; }
    ModePill *mode_pill() noexcept { return pill_; }
    CrumbBar *crumb_bar() noexcept { return crumbs_; }
    LogMark *log_mark() noexcept { return log_; }
    HostMark *host_mark() noexcept { return host_; }
    /// The top right corner while presenting (a few pixels): the mouse there says
    /// `corner_entered`.
    QWidget *hot_corner() noexcept { return corner_; }
    /// The engine's address ("host:port"): its host is shown in the top right corner.
    void set_host(const QString &address);
    void set_look(const editor::Look &look);
    void set_scale(double scale);
    /// Without a patch (the connect screen) only the menu button is shown.
    void set_patch_chrome(bool on);
    /// Present: nothing over the panel, not even the menu button.
    void set_present(bool on);
    bool presenting() const noexcept { return present_; }
    /// The log watermark is shown (View → Log) and a patch is on.
    void set_log_shown(bool shown);
    bool log_shown() const noexcept { return log_shown_; }
    /// The breadcrumbs; shown only while a subpatch is open (more than one name).
    void set_crumbs(const QStringList &names);
    /// A new floating window, a child of the shell, hidden until the patch is up.
    FloatingWindow *add_window(const QString &id, const QString &title);
    FloatingWindow *window(const QString &id) const;
    /// The windows from the bottom up (not counting the pinned ones, which go over them).
    const std::vector<FloatingWindow *> &windows() const noexcept { return windows_; }
    /// Brings a window to the top of the unpinned ones (a pinned window stays over them).
    void raise_window(FloatingWindow *w);
    /// Every window back to its default place, open or closed as by default, unfolded, not pinned.
    void reset_layout();
    /// An open subpatch (06 §10): the patch view in a frame without a title, not full screen, over
    /// `backdrop` (the parent patch as it was) dimmed; the floating windows stay over it. A press
    /// on the backdrop says `backdrop_clicked`.
    void set_inset(bool on);
    bool inset() const noexcept { return inset_; }
    void set_backdrop(const QPixmap &backdrop)
    {
        backdrop_ = backdrop;
        update();
    }
    /// Where the patch view goes while inset.
    QRect inset_rect() const;

Q_SIGNALS:
    void backdrop_clicked();
    void corner_entered();

protected:
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;

private:
    void apply_visibility();
    void layout_children();
    void restack();
    QStackedWidget *stack_;
    bool inset_ = false;
    QPixmap backdrop_;
    MenuButton *button_;
    ModePill *pill_;
    CrumbBar *crumbs_;
    LogMark *log_;
    HostMark *host_;
    QWidget *corner_;
    std::vector<FloatingWindow *> windows_; // by the time of the last raise, the top last
    editor::Look look_ = editor::Look::dark();
    bool patch_chrome_ = false, log_shown_ = true, crumbs_wanted_ = false, present_ = false;
    double scale_ = 1;
};

} // namespace hy::editor_widgets

// The command line (owner, 2026-12-08): Alt+X opens a line at the bottom of the window, as
// Emacs's M-x; it offers every command of the menus by its name (`open`, `copy-files`,
// `theme-dark`), what is typed narrowing the list, and runs the chosen one. Shown only while it
// is called.
#pragma once

#include <vector>

#include <QFrame>
#include <QString>

#include "hy/editor_core/look.hpp"

class QLabel;
class QLineEdit;
class QListWidget;

namespace hy::editor_widgets {

class CommandLine : public QFrame
{
    Q_OBJECT
public:
    struct Command
    {
        QString id;       // what MainWindow::trigger takes
        QString name;     // what is typed: "theme-dark" (editor::command_name)
        QString label;    // where it is in the menu: "View › Theme › Dark"
        QString shortcut; // "Ctrl+S", or empty
    };

    /// Lies over the bottom of `host`, following its size.
    explicit CommandLine(QWidget *host);

    /// Shows the line with these commands and takes the keyboard.
    void open(std::vector<Command> commands);
    void close_line();
    void set_look(const editor::Look &look);

    QLineEdit *edit() const noexcept { return edit_; }
    QListWidget *list() const noexcept { return list_; }
    /// The commands what is typed leaves, best first: the exact name, the names that begin with
    /// it, contain it, whose words begin with its words (`c-f`: `copy-files`), then menu labels.
    std::vector<Command> matches(const QString &text) const;

Q_SIGNALS:
    void run(const QString &id);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void filter();
    void place();
    void accept_line();

    std::vector<Command> commands_;
    QLabel *prompt_;
    QLineEdit *edit_;
    QListWidget *list_;
};

} // namespace hy::editor_widgets

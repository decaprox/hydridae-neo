// The presets window (X-43; owner, 2026-12-07): opens like a menu under the presets button of the
// switch (or from the top right corner in Present) and holds everything about presets: the list
// (a click recalls; the active one bold, " •" once a widget moved since), replace and delete on
// each row, a name and Store for a new one, and the keys.
#pragma once

#include <QFrame>
#include <QString>
#include <QStringList>

#include "hy/editor_core/look.hpp"

class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

namespace hy::editor_widgets {

class PresetsPopup : public QFrame
{
    Q_OBJECT
public:
    struct State
    {
        QStringList names;
        QString active;        // empty: none
        bool modified = false; // a widget moved since the active one was recalled or stored
        bool can_recall = false, can_store = false;
        QString note; // instead of the list: "Not connected", "This engine has no presets"…
        friend bool operator==(const State &, const State &) = default;
    };
    explicit PresetsPopup(QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    /// Rebuilds the rows only when something changed (it is called on every poll while open).
    void set_state(const State &state);
    const State &state() const noexcept { return state_; }
    /// Opens with its top left corner at `global` (kept on the screen by the window system).
    void open_at(const QPoint &global);
    /// For tests: the row texts as shown ("1  warm", "2  cold •"), the store field and button.
    QStringList row_texts() const;
    QLineEdit *name_field() noexcept { return name_; }
    QPushButton *store_button() noexcept { return store_; }
    /// The buttons of row `i` (nullptr when there is no such row or the button is not there).
    QPushButton *recall_button(int i) const;
    QPushButton *replace_button(int i) const;
    QPushButton *delete_button(int i) const;

Q_SIGNALS:
    void recall(const QString &name);
    void store(const QString &name); // a new name, or an existing one to replace
    void remove(const QString &name);
    void closed();

protected:
    void hideEvent(QHideEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    void rebuild();
    void update_store_button();
    QString fresh_name() const;
    editor::Look look_ = editor::Look::dark();
    State state_;
    bool built_ = false;
    QLabel *note_;
    QWidget *rows_;
    QVBoxLayout *rows_lay_;
    QWidget *store_row_;
    QLineEdit *name_;
    QPushButton *store_;
    QString confirm_delete_; // the row whose × was clicked once: the second click deletes
};

} // namespace hy::editor_widgets

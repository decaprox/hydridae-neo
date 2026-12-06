// The object palette (06-editor §8; M12-03): a search field and the node types in collapsible
// groups, all folded but `ui`; the widgets (`ui`) as a grid of 44 px cells with 24 px icons, the
// rest as a list. A query replaces the groups with the ranked hits: the name, the category and the
// description of each. A click or Enter adds an object, dragging one onto the canvas drops it where
// released. There are no key hints in the palette.
#pragma once

#include <map>
#include <set>

#include <QLineEdit>
#include <QListWidget>
#include <QScrollArea>
#include <QWidget>

#include "hy/core/ports.hpp"
#include "hy/editor_core/look.hpp"

class QVBoxLayout;
class QToolButton;

namespace hy::editor_widgets {

/// The MIME type of a dragged palette entry; the data is the node type's name in UTF-8.
inline constexpr const char *node_mime = "application/x-hy-node-type";

class PaletteView : public QWidget
{
    Q_OBJECT
public:
    explicit PaletteView(QWidget *parent = nullptr);

    /// The node types of the engine (copied); rebuilds the sections.
    void set_types(std::vector<NodeDoc> types);
    void set_look(const editor::Look &look);
    /// A viewer only looks: no click, no `Enter`, no drag.
    void set_read_only(bool ro);

    QLineEdit *search_field() noexcept { return search_; }
    /// The types matching the query, in display order (sections in order; collapsed ones included).
    QStringList visible_types() const;
    /// The entry of a type, or nullptr (it is not shown).
    QListWidgetItem *item(const QString &type) const;
    /// The category headers shown, in order (none while a query shows the hits), and whether a
    /// group is folded: every group but `ui` is, until the user opens it.
    QStringList categories() const;
    bool collapsed(const QString &category) const;
    void set_collapsed(const QString &category, bool c);
    /// The header row of a group (a click folds or unfolds it), or nullptr.
    QWidget *header(const QString &category) const;
    /// How many types of a group are known (the number at the right of its header).
    int count(const QString &category) const;
    /// The list of ranked hits while a query is typed, else nullptr; the row `Enter` adds.
    QListWidget *results() const noexcept { return results_; }
    int current_result() const noexcept { return current_; }
    /// A drag of the type as the list would start it: its data (for tests and the view).
    static QMimeData *mime_of(const QString &type);

Q_SIGNALS:
    /// The user began dragging an entry (the drag runs until the button is released).
    void drag_started(const QString &type);
    /// A click on an entry, or `Enter` in the search field (the current hit, the best by default).
    void chosen(const QString &type);
    /// A query was typed or cleared: the window around widens for the hits.
    void searching(bool on);
    /// `Esc` in the search field: the query is cleared; the canvas takes the keyboard.
    void left();

protected:
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

private:
    void rebuild();
    void fit();
    void move_current(int by);

    std::vector<NodeDoc> types_;
    editor::Look look_ = editor::Look::dark();
    bool read_only_ = false;
    QString best_; // the hit `Enter` adds: the current row of the results
    int current_ = 0;
    std::map<QString, bool> folded_; // what the user chose; the default is: all but `ui` folded
    QListWidget *results_ = nullptr;
    QLineEdit *search_;
    QScrollArea *scroll_;
    QWidget *body_ = nullptr;
    struct Block
    {
        QString category;
        QWidget *header; // nullptr for the hits of a query
        QListWidget *list;
        bool grid;
        int count;
    };
    std::vector<Block> blocks_;
};

} // namespace hy::editor_widgets

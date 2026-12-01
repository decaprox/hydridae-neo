// The object palette (06-editor §8): a search field and the node types in collapsible categories;
// widgets (`ui`) as a grid of 40x40 icons, the rest as a list. A click or Enter adds an object,
// dragging one onto the canvas drops it where released.
#pragma once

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
    /// The category headers shown, in order, and whether a section is collapsed.
    QStringList categories() const;
    bool collapsed(const QString &category) const { return collapsed_.contains(category); }
    void set_collapsed(const QString &category, bool c);
    /// A drag of the type as the list would start it: its data (for tests and the view).
    static QMimeData *mime_of(const QString &type);

Q_SIGNALS:
    /// The user began dragging an entry (the drag runs until the button is released).
    void drag_started(const QString &type);
    /// A click on an entry, or `Enter` in the search field (the best hit).
    void chosen(const QString &type);

protected:
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

private:
    void rebuild();
    void fit();

    std::vector<NodeDoc> types_;
    editor::Look look_ = editor::Look::graphite();
    bool read_only_ = false;
    QString best_; // the best hit of the query: `Enter` adds it
    std::set<QString> collapsed_;
    QLineEdit *search_;
    QScrollArea *scroll_;
    QWidget *body_ = nullptr;
    struct Block
    {
        QString category;
        QToolButton *header;
        QListWidget *list;
        bool grid;
    };
    std::vector<Block> blocks_;
};

} // namespace hy::editor_widgets

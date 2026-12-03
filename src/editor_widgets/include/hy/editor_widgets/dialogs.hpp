// The Devices window and the file dialog over the engine's files (06-editor §2, §10).
#pragma once

#include "hy/editor_core/look.hpp"

#include <map>

#include <QTreeWidget>

#include <functional>

#include <QDialog>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>

#include "hy/client/session.hpp"

namespace hy::editor_widgets {

class PatchPreview;

/// A table of the device and protocol nodes of the patch with their status and error.
class DevicesWindow : public QWidget
{
    Q_OBJECT
public:
    explicit DevicesWindow(client::Session &session, QWidget *parent = nullptr);
    void refresh();
    QTableWidget *table() noexcept { return table_; }
    /// "No device or protocol nodes in this patch." while the list is empty.
    QString empty_text() const;

private:
    client::Session *s_;
    QTableWidget *table_;
    QLabel *empty_;
};

/// Files of the engine's machine (not of this one), under its `--root`: a window without a frame
/// (06 §1): a title to drag it by, the path as buttons and Up, a tree of the folders (loaded as
/// they open), the folders and patches of the current one (`..` first), and the picture of the
/// patch under the cursor with its description (`ReadPatch`, X-31). A name field for "Save as"
/// (`.hyp` added when no extension is given). The dialog asks the session for listings
/// (`ListFiles`) and shows the answers; `accepted_path()` is the result.
class FileDialog : public QDialog
{
    Q_OBJECT
public:
    FileDialog(client::Session &session, bool saving, QWidget *parent = nullptr);
    /// Processes what the session has received: listings, patch texts.
    void refresh();
    void go_to(const QString &dir);
    QString directory() const { return dir_; }
    QListWidget *list() noexcept { return list_; }
    QTreeWidget *tree() noexcept { return tree_; }
    QLineEdit *name_edit() noexcept { return name_; }
    PatchPreview *preview() noexcept { return preview_; }
    QLabel *caption() noexcept { return caption_; }
    void set_look(const editor::Look &look);
    QString accepted_path() const { return path_; }
    /// What a double click or Enter on the current entry / the name field does.
    void activate(QListWidgetItem *item);
    void accept_name();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void ask_listing(const QString &dir);
    void fill_list();
    void fill_tree(QTreeWidgetItem *item);
    void update_crumbs();
    QTreeWidgetItem *tree_item(const QString &dir) const;
    void show_preview(QListWidgetItem *item);
    void update_preview();

    client::Session *s_;
    bool saving_;
    QString dir_;
    QString path_;
    QLabel *title_;
    QWidget *crumbs_;
    QTreeWidget *tree_;
    QListWidget *list_;
    QLineEdit *name_;
    PatchPreview *preview_;
    QLabel *caption_;
    QString preview_shown_, preview_name_;
    std::map<QString, std::vector<protocol::FileEntry>> shown_; // what each folder showed last
    QPoint drag_from_;
    bool dragging_ = false;
};

/// View → Lock key…: press the key that locks and unlocks the canvas (Settings::lock_key). One
/// key combination; OK is off while it is empty or taken by another command (`taken` names it).
class LockKeyDialog : public QDialog
{
    Q_OBJECT
public:
    LockKeyDialog(const QKeySequence &current, std::function<QString(const QKeySequence &)> taken,
                  QWidget *parent = nullptr);
    QKeySequence key() const;
    QKeySequenceEdit *edit() noexcept { return edit_; }
    QPushButton *ok() noexcept { return ok_; }
    /// Why OK is off ("" when it is on).
    QString problem() const { return problem_->text(); }

private:
    void check();
    std::function<QString(const QKeySequence &)> taken_;
    QKeySequenceEdit *edit_;
    QLabel *problem_;
    QPushButton *ok_;
};

} // namespace hy::editor_widgets

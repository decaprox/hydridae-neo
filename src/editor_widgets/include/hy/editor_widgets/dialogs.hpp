// The Devices window and the file dialog over the engine's files (06-editor §2, §10).
#pragma once

#include "hy/editor_core/look.hpp"

#include <map>

#include <QComboBox>
#include <QToolButton>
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

/// Files of the engine's machine (not of this one), under its `--root`, as an ordinary file
/// dialog without a window frame (06 §1): a title to drag it by; back, forward, up and the path
/// (it can be typed); the places on the left (the root and the bookmarked folders, "+" adds the
/// current one, a right click removes one); every file of the folder with its size and time
/// (`ListDir`, X-32), a filter (all files or the patches); the picture of the patch under the
/// cursor (`ReadPatch`, X-31); the file name and Open / Save. `accepted_path()` is the result.
class FileDialog : public QDialog
{
    Q_OBJECT
public:
    FileDialog(client::Session &session, bool saving, QWidget *parent = nullptr);
    /// Processes what the session has received: listings, patch texts.
    void refresh();
    void go_to(const QString &dir);
    QString directory() const { return dir_; }
    QTreeWidget *files() noexcept { return files_; }
    QListWidget *places() noexcept { return places_; }
    QLineEdit *path_edit() noexcept { return path_; }
    QLineEdit *name_edit() noexcept { return name_; }
    QComboBox *filter() noexcept { return filter_; }
    PatchPreview *preview() noexcept { return preview_; }
    QLabel *caption() noexcept { return caption_; }
    void set_look(const editor::Look &look);
    /// The bookmarked folders (kept by the caller in the settings).
    void set_bookmarks(std::vector<std::string> b);
    const std::vector<std::string> &bookmarks() const noexcept { return bookmarks_; }
    void add_bookmark();
    QString accepted_path() const { return path_out_; }
    /// What a double click or Enter on an entry does: a folder opens, a file is taken.
    void activate(QTreeWidgetItem *item);
    /// The name field (or the selected file) is taken.
    void accept_name();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void fill_files();
    void fill_places();
    void visit(const QString &dir, bool record);
    void show_preview(QTreeWidgetItem *item);
    void update_preview();

    client::Session *s_;
    bool saving_;
    QString dir_;
    QString path_out_;
    std::vector<QString> back_, forward_;
    std::vector<std::string> bookmarks_;
    QLabel *title_;
    QToolButton *back_button_, *forward_button_, *up_button_;
    QLineEdit *path_;
    QListWidget *places_;
    QTreeWidget *files_;
    QLineEdit *name_;
    QComboBox *filter_;
    PatchPreview *preview_;
    QLabel *caption_;
    QString preview_shown_, preview_name_;
    std::vector<protocol::res::DirEntry> shown_; // what the list shows now
    QString shown_dir_;
    int shown_filter_ = -1;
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

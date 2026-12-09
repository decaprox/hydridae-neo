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
#include "hy/editor_core/settings.hpp"

class QCheckBox;
class QSpinBox;
class QVBoxLayout;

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

/// Files of the engine's machine (not of this one): its whole file system, laid out like the file
/// browser of Blender (06 §1), in a window without a frame: on the left the sections Bookmarks
/// ("Add Bookmark", a right click removes one), System (the engine's working folder, home, `/`),
/// Volumes (mounted for the user) and Recent (`ListPlaces`, X-33); above the list
/// back, forward, up, reload, the path (absolute; it can be typed), a search and a filter; the
/// list of every file with Name / Date Modified / Size (`ListDir`, X-32), sorted by a click on a
/// column, folders first; the picture of the patch under the cursor (`ReadPatch`, X-31); the
/// file name, Cancel and Open / Save. `accepted_path()` is the result: an absolute path (or one
/// relative to the engine's folder with an engine that does not tell its folder).
class FileDialog : public QDialog
{
    Q_OBJECT
public:
    FileDialog(client::Session &session, bool saving, QWidget *parent = nullptr);
    /// Processes what the session has received: listings, places, patch texts.
    void refresh();
    void go_to(const QString &dir);
    QString directory() const { return dir_; }
    QTreeWidget *files() noexcept { return files_; }
    QListWidget *bookmarks_list() noexcept { return bookmarks_list_; }
    QListWidget *system_list() noexcept { return system_; }
    QListWidget *volumes_list() noexcept { return volumes_; }
    QListWidget *recent_list() noexcept { return recent_; }
    QLineEdit *path_edit() noexcept { return path_; }
    QLineEdit *search() noexcept { return search_; }
    QLineEdit *name_edit() noexcept { return name_; }
    QComboBox *filter() noexcept { return filter_; }
    /// The button that makes a folder in the open one (saving, choosing a folder) and the field
    /// for its name; make_dir() is what Enter in the field does.
    QToolButton *new_dir_button() noexcept { return new_dir_button_; }
    QLineEdit *new_dir_edit() noexcept { return new_dir_; }
    void make_dir(const QString &name);
    PatchPreview *preview() noexcept { return preview_; }
    QLabel *caption() noexcept { return caption_; }
    void set_look(const editor::Look &look);
    /// The bookmarked folders and the recent ones (kept by the caller in the settings).
    void set_bookmarks(std::vector<std::string> b);
    const std::vector<std::string> &bookmarks() const noexcept { return bookmarks_; }
    void set_recent(std::vector<std::string> r, std::vector<std::string> local = {});
    /// Opens where the last file was taken from or put: the first recent folder of the side it
    /// is on (the other side's first one waits for the switch); nothing when there is none.
    void start_at_last();
    /// The folder that was open on Accept, absolute (empty when unknown).
    QString accepted_folder() const { return absolute(dir_); }
    /// Opens in this folder (an absolute path) instead of the engine's working folder.
    void start_in(const QString &dir);
    void add_bookmark();
    QString accepted_path() const { return path_out_; }
    /// The folder of the accepted file (for Recent).
    QString accepted_dir() const { return dir_; }
    /// What a double click or Enter on an entry does: a folder opens, a file is taken.
    void activate(QTreeWidgetItem *item);
    /// The name field (or the selected file) is taken.
    void accept_name();
    /// The absolute path on the engine's machine of a folder under the root.
    QString absolute(const QString &dir) const;
    /// A folder is chosen instead of a patch (the engine's library folders, its venv): files are
    /// shown but not taken, a double click goes into a folder, the button takes the selected
    /// folder or else the one that is open; `accepted_path()` is its absolute path.
    void choose_folder(const QString &title);
    bool choosing_folder() const noexcept { return folder_mode_; }
    QPushButton *ok_button() noexcept { return ok_; }
    /// The files it opens or saves: `label` in the filter ("CSV (*.csv)"), `ext` (".csv") is
    /// what it takes and what a name without one gets. Patches (".hyp") by default, the only
    /// kind with a picture.
    void set_kind(const QString &label, const QString &ext);
    void set_title(const QString &title);
    /// A switch between the engine's machine and this one (X-48): `start_local` opens on this
    /// one. Without it the dialog shows the engine's files only.
    void allow_local(bool start_local);
    /// The files of this machine (true) or of the engine's (false).
    void set_local(bool local);
    bool local() const noexcept { return local_; }
    /// Whether `accepted_path()` is a path of this machine.
    bool accepted_local() const noexcept { return local_; }
    QPushButton *engine_tab() noexcept { return engine_tab_; }
    QPushButton *local_tab() noexcept { return local_tab_; }

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    QListWidget *section(QVBoxLayout *into, const QString &title, QWidget *extra = nullptr);
    void fill_files();
    void fill_bookmarks();
    void fill_places();
    void fill_recent();
    void visit(const QString &dir, bool record);
    void show_preview(QTreeWidgetItem *item);
    void update_preview();
    void type_path();
    void made_dir(const QString &path);
    bool wanted(const QString &name) const;
    /// The entries of a folder of this machine, as `ListDir` gives them for the engine's.
    std::vector<protocol::res::DirEntry> list_local(const QString &dir) const;

    client::Session *s_;
    QString ext_ = QStringLiteral(".hyp");
    bool local_ = false;
    QString engine_dir_, local_dir_; // where each side was left
    std::map<std::string, std::vector<protocol::res::DirEntry>> local_dirs_;
    QPushButton *engine_tab_ = nullptr, *local_tab_ = nullptr;
    bool saving_;
    QString dir_;
    QString path_out_;
    std::vector<QString> back_, forward_;
    std::vector<std::string> bookmarks_, recent_dirs_, recent_local_dirs_;
    bool places_shown_ = false;
    bool started_elsewhere_ = false; // start_in: the working folder is not where it opens
    QColor dim_{128, 128, 128};      // the files that are not patches
    QColor ink_{200, 200, 200};      // the icons
    QPushButton *add_bookmark_button_ = nullptr;
    QAction *search_action_ = nullptr;
    QLabel *title_;
    QToolButton *back_button_, *forward_button_, *up_button_, *reload_button_;
    QToolButton *new_dir_button_;
    QLineEdit *new_dir_;
    QString making_dir_; // asked of the engine, the answer not yet here
    QLineEdit *path_, *search_;
    QListWidget *bookmarks_list_, *system_, *volumes_, *recent_;
    QTreeWidget *files_;
    QLineEdit *name_;
    QComboBox *filter_;
    PatchPreview *preview_;
    QLabel *caption_;
    QString preview_shown_, preview_name_;
    std::vector<protocol::res::DirEntry> shown_; // what the list shows now
    QString shown_dir_, shown_search_;
    int shown_filter_ = -1;
    QPoint drag_from_;
    bool dragging_ = false;
    bool folder_mode_ = false;
    QPushButton *ok_ = nullptr;
    QWidget *preview_box_ = nullptr;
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

/// File → Settings…: the editor's own settings (kept in editor.json on this machine) and the
/// engine's (X-35: kept by `hyd` on its machine, asked for when the dialog opens). OK takes the
/// editor's; the engine's go to the engine with OK or with their own button, when this client
/// holds the edit lock.
class SettingsDialog : public QDialog
{
    Q_OBJECT
public:
    /// `session`: null when not connected (the engine's page says so). `lsp_server`: what the
    /// editor completes with now, for its page.
    SettingsDialog(const editor::Settings &settings, client::Session *session,
                   const QString &lsp_server, QWidget *parent = nullptr);
    /// The editor's settings as edited (the others as they were given).
    editor::Settings settings() const;
    /// The engine's answer may have arrived: shows it (call while the dialog is open).
    void refresh();
    /// Sends the engine's settings as edited (when they changed and this client may).
    void send_engine();
    /// Whether the engine's fields differ from what it said.
    bool engine_dirty() const;
    /// How a folder of the engine's machine is chosen (the server's file dialog, set by the main
    /// window): `title`, where it starts (empty: the engine's working folder); "" when cancelled.
    using BrowseFolder = std::function<QString(const QString &title, const QString &start)>;
    void set_browse_folder(BrowseFolder f);
    /// The library folders as edited.
    QStringList lib_dirs() const;

    // for the tests
    QLineEdit *name_edit() noexcept { return name_; }
    QComboBox *theme_box() noexcept { return theme_; }
    QComboBox *scale_box() noexcept { return scale_; }
    QLineEdit *venv_edit() noexcept { return venv_; }
    QSpinBox *timeout_box() noexcept { return timeout_; }
    QLineEdit *engine_lsp_edit() noexcept { return engine_lsp_; }
    QPushButton *engine_button() noexcept { return engine_apply_; }
    QListWidget *libs_list() noexcept { return libs_; }
    QPushButton *lib_add_button() noexcept { return lib_add_; }
    QPushButton *lib_remove_button() noexcept { return lib_remove_; }
    QPushButton *venv_browse_button() noexcept { return venv_browse_; }
    QString engine_info() const { return engine_info_->text(); }

private:
    void fill_engine(const protocol::res::EngineSettings &s);
    void update_engine_state();

    editor::Settings settings_;
    client::Session *session_;
    QLineEdit *name_, *venv_, *engine_lsp_;
    QComboBox *theme_, *scale_;
    QSpinBox *timeout_;
    QLabel *engine_info_, *engine_state_;
    QPushButton *engine_apply_;
    QListWidget *libs_ = nullptr;
    QPushButton *lib_add_ = nullptr, *lib_remove_ = nullptr, *venv_browse_ = nullptr;
    BrowseFolder browse_;
    protocol::EngineSettings edited() const;
    std::optional<protocol::res::EngineSettings> shown_; // the engine's answer in the fields
    std::optional<std::string> error_shown_;
    bool sent_ = false;
};

} // namespace hy::editor_widgets

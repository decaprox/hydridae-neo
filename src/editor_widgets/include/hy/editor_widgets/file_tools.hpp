// The editor's file tools (X-48): a file of the engine's machine or of this one, chosen in the
// file dialog; reading and writing the engine's files through the session; copying between the
// two machines; the `csv.read` node's file and a chart's data on either side.
#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <QDialog>
#include <QString>

#include "hy/client/session.hpp"
#include "hy/editor_core/look.hpp"

class QLabel;
class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;
class QPushButton;
class QTimer;

namespace hy::editor_widgets {

/// A file of one of the two machines.
struct FilePlace
{
    bool local = false; // this machine; else the engine's
    QString path;       // absolute (on the engine's machine one relative to its root may come)
};

/// What the file dialog is asked for.
struct FileQuestion
{
    bool saving = false;
    QString title;
    QString kind = QStringLiteral("CSV (*.csv)");
    QString ext = QStringLiteral(".csv");
    bool start_local = false;
    QString name;             // the name offered when saving
    bool engine_only = false; // only the engine's machine (a file the engine writes)
};

class FileDialog;

/// The folders every file dialog shares (kept by the main window in editor.json): the recent
/// ones of each machine, newest first, and the bookmarks; `changed` after an update.
struct FileHistory
{
    std::vector<std::string> *recent = nullptr;       // the engine's machine
    std::vector<std::string> *recent_local = nullptr; // this computer
    std::vector<std::string> *bookmarks = nullptr;
    std::function<void()> changed;
};
/// The history the dialogs use from now on (nullptr: none).
void set_file_history(const FileHistory *h);
const FileHistory *file_history();
/// A dialog before exec(): the bookmarks, the recent folders, and it opens in the last one.
void prepare_dialog(FileDialog &dlg);
/// After exec(): the bookmarks are kept whatever the answer; an accepted folder goes first
/// among the recent ones of its side.
void remember_dialog(const FileDialog &dlg, bool accepted);

/// The file dialog with the switch between the engine's machine and this one; nullopt: Cancel.
std::optional<FilePlace> choose_file(QWidget *parent, client::Session &s, const editor::Look &look,
                                     const FileQuestion &q);

/// Waits (with the events of the window going on) for the bytes of a file of the engine's
/// machine; the error says why not.
std::expected<std::vector<std::uint8_t>, QString> read_engine_file(client::Session &s,
                                                                   const QString &path);
/// Writes a file there; "exists: …" when it is there and `overwrite` is false.
std::expected<void, QString> write_engine_file(client::Session &s, const QString &path,
                                               std::vector<std::uint8_t> data, bool overwrite);
/// Writes, asking first whether to replace a file that is there; false: not written (the user
/// said no, or an error the user has been shown).
bool write_engine_file_asking(QWidget *parent, client::Session &s, const QString &path,
                              std::vector<std::uint8_t> data);

std::expected<std::vector<std::uint8_t>, QString> read_local_file(const QString &path);
std::expected<void, QString> write_local_file(const QString &path,
                                              const std::vector<std::uint8_t> &data);

/// The folder of the engine's machine a file from this one goes to by default: that of the open
/// patch, else the engine's root (absolute when the engine has said where it is).
QString engine_upload_dir(const client::Session &s);

/// The `csv.read` node's file (the inspector's … beside the path): chosen on either machine; a file
/// of this one is copied to the engine's first (beside the patch). The node reads it at once and
/// its box keeps the path. The `csv.read` node reads the file of the engine's machine at `path` and
/// its box keeps it.
void set_csv_file(client::Session &s, const protocol::NodeView &n, const QString &path);
void choose_csv_file(QWidget *parent, client::Session &s, const editor::Look &look,
                     const protocol::NodeView &n);
/// The `csv.write` node's file: a name on the engine's machine (it writes there; a file that is
/// there is appended to, not replaced).
void choose_csv_write_file(QWidget *parent, client::Session &s, const editor::Look &look,
                           const protocol::NodeView &n);

/// Copying files between this machine and the engine's: this one on the left, the engine's on
/// the right, each a folder with its files; the arrows copy the selected files into the folder
/// of the other side (asking before replacing one).
class FileCopyDialog : public QDialog
{
    Q_OBJECT
public:
    FileCopyDialog(client::Session &s, const editor::Look &look, QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    void go_local(const QString &dir);
    void go_engine(const QString &dir);
    QString local_dir() const { return local_dir_; }
    QString engine_dir() const { return engine_dir_; }
    QTreeWidget *local_list() noexcept { return local_; }
    QTreeWidget *engine_list() noexcept { return engine_; }
    QPushButton *to_engine_button() noexcept { return to_engine_; }
    QPushButton *to_local_button() noexcept { return to_local_; }
    QLabel *status() noexcept { return status_; }
    /// Copies the selected files of one side to the folder of the other; the number copied.
    int copy_to_engine();
    int copy_to_local();
    /// Processes what the session has received (listings).
    void refresh();

private:
    void fill(QTreeWidget *list, const std::vector<protocol::res::DirEntry> &entries);
    std::vector<QString> selected(QTreeWidget *list) const;

    client::Session *s_;
    QString local_dir_, engine_dir_;
    std::vector<protocol::res::DirEntry> engine_shown_;
    bool engine_filled_ = false;
    QLineEdit *local_path_, *engine_path_;
    QTreeWidget *local_, *engine_;
    QPushButton *to_engine_, *to_local_;
    QLabel *status_;
    QTimer *pump_;
};

} // namespace hy::editor_widgets

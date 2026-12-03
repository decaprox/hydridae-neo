// The Devices window and the file dialog over the engine's files (06-editor §2, §10).
#pragma once

#include "hy/editor_core/look.hpp"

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

/// Files of the engine's machine (not of this one): directories first, `..` to go up, a name field
/// for "Save as" (`.hyp` added when no extension is given). The patch under the cursor is
/// pictured on the right with its description (`ReadPatch`, X-31). The dialog asks the session for
/// listings (`ListFiles`) and shows the answers; `accepted_path()` is the result.
class FileDialog : public QDialog
{
    Q_OBJECT
public:
    FileDialog(client::Session &session, bool saving, QWidget *parent = nullptr);
    /// Processes the listing the session has received, if any.
    void refresh();
    void go_to(const QString &dir);
    QString directory() const { return dir_; }
    QListWidget *list() noexcept { return list_; }
    QLineEdit *name_edit() noexcept { return name_; }
    PatchPreview *preview() noexcept { return preview_; }
    QLabel *caption() noexcept { return caption_; }
    void set_look(const editor::Look &look);
    QString accepted_path() const { return path_; }
    /// What a double click or Enter on the current entry / the name field does.
    void activate(QListWidgetItem *item);
    void accept_name();

private:
    client::Session *s_;
    bool saving_;
    QString dir_;
    QString path_;
    void show_preview(QListWidgetItem *item);
    void update_preview();
    QListWidget *list_;
    QLineEdit *name_;
    QLabel *where_;
    PatchPreview *preview_;
    QLabel *caption_;
    QString preview_shown_, preview_name_;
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

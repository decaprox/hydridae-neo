// A patch open for reference (06-editor §2, owner 2026-12-12): a window of its own with the patch
// view of a file the engine does not run, to look at and copy from (File → Open for reference…).
// Its session talks to a ReferenceTransport, not to an engine: nothing runs, edits are refused.
// Copy puts the fragment on the system clipboard, where Paste in the main window (or in another
// editor) takes it.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include <QTimer>
#include <QWidget>

#include "hy/client/reference.hpp"
#include "hy/editor_core/editor.hpp"
#include "hy/editor_core/look.hpp"

namespace hy::editor_widgets {

class PatchView;

/// The text on the system clipboard when it is a patch (a fragment Copy put there), else nullopt.
std::optional<std::string> system_clipboard_patch();
/// Puts the fragment the session copied last on the system clipboard, once (`seen` is the
/// `clipboard_serial` already put there).
void put_on_system_clipboard(const client::Session &s, std::uint64_t &seen);

class ReferenceWindow : public QWidget
{
    Q_OBJECT
public:
    ReferenceWindow(Patch patch, const QString &path, std::vector<NodeDoc> types,
                    client::NodeHints hints, editor::Theme theme, QWidget *parent = nullptr);
    ~ReferenceWindow() override;

    void set_theme(editor::Theme t);
    PatchView *view() const noexcept { return view_; }
    client::Session &session() noexcept { return *session_; }
    editor::Editor &editor() noexcept { return *editor_; }
    /// Takes what the transport answered and repaints (the timer calls it; the tests too).
    void poll();

private:
    std::unique_ptr<client::ReferenceTransport> transport_;
    std::unique_ptr<client::Session> session_;
    std::unique_ptr<editor::Editor> editor_;
    PatchView *view_ = nullptr;
    QTimer timer_;
    std::uint64_t seen_revision_ = 0;
    std::uint64_t seen_clipboard_ = 0;
};

} // namespace hy::editor_widgets

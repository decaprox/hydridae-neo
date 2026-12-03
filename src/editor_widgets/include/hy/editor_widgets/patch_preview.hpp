// A small picture of a patch file for the file dialogs: its boxes and widgets where they stand,
// the wires between them, fitted into the widget; its description and size under it. Drawn from
// the patch text (`Patch::from_json_str`): nothing runs.
#pragma once

#include <optional>

#include <QWidget>

#include "hy/core/patch.hpp"
#include "hy/editor_core/look.hpp"

namespace hy::editor_widgets {

class PatchPreview : public QWidget
{
    Q_OBJECT
public:
    explicit PatchPreview(QWidget *parent = nullptr);
    void set_look(const editor::Look &look);
    /// The patch to show (its text), or nothing (an empty text); a text that does not parse shows
    /// why.
    void set_patch(const QString &name, const std::string &json);
    void clear();
    /// What is shown under the picture: "description · N objects".
    QString caption() const { return caption_; }
    bool has_patch() const noexcept { return patch_.has_value(); }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    editor::Look look_ = editor::Look::dark();
    std::optional<Patch> patch_;
    QString name_, caption_, problem_;
};

} // namespace hy::editor_widgets

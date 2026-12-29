#include "hy/editor_widgets/node_help.hpp"

#include <algorithm>

#include <QFile>

#include "hy/core/text.hpp"

namespace hy::editor_widgets {

namespace {

std::optional<Patch> built_in(const QString &dir, const std::string &type)
{
    QFile f(QStringLiteral(":/hydridae/%1/%2.hyp")
                .arg(dir, QString::fromStdString(node_file_name(type))));
    if (!f.open(QIODevice::ReadOnly))
        return std::nullopt;
    auto patch = Patch::from_json_str(f.readAll().toStdString());
    if (!patch)
        return std::nullopt;
    return std::move(*patch);
}

} // namespace

std::optional<Patch> node_help(const NodeDoc &doc)
{
    if (auto written = built_in(QStringLiteral("nodes"), doc.name))
        return written;
    auto patch = built_in(QStringLiteral("help"), doc.name);
    if (!patch) {
        patch.emplace();
        NodeDef node(doc.name, {});
        node.pos = {40.0f, 110.0f};
        patch->graph.add_node(std::move(node));
    }
    std::string text = "### " + doc.name + "\n";
    if (!doc.args.empty())
        text += "`" + doc.name + " " + doc.args + "`\n\n";
    text += doc.description;
    const auto lines = 4 + text.size() / 58;
    NodeDef note("note", {});
    note.attrs.insert_or_assign("text", Value::string(text));
    note.attrs.insert_or_assign(
        "size", Value::list({Value::from(std::int64_t{480}),
                             Value::from(static_cast<std::int64_t>(24 + 18 * lines))}));
    note.pos = {40.0f, 260.0f};
    patch->graph.add_node(std::move(note));
    return patch;
}

} // namespace hy::editor_widgets

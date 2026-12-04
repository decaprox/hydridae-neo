// Palette search ranks (06 §8) and the menu model (06 §12).
#include <algorithm>

#include "catch_amalgamated.hpp"
#include "hy/editor_core/menu.hpp"
#include "hy/editor_core/palette.hpp"

using namespace hy;
using namespace hy::editor;

namespace {

std::vector<NodeDoc> types()
{
    return {NodeDoc("metro", "time", "Sends bang at a steady interval").alias("m"),
            NodeDoc("print", "io", "Prints values to the console"),
            NodeDoc("counter", "flow", "Counts bangs"),
            NodeDoc("float", "store", "Stores a number").alias("f"),
            NodeDoc("array.len", "array", "Length of an array"),
            NodeDoc("slider", "ui", "A slider widget"),
            NodeDoc("metro.tick", "time", "A metro that ticks"),
            NodeDoc("midiin", "midi", "MIDI input")};
}

std::vector<std::string> names(const std::vector<const NodeDoc *> &v)
{
    std::vector<std::string> out;
    for (const auto *d : v)
        out.push_back(d->name);
    return out;
}

} // namespace

TEST_CASE("the rank of a word", "[palette]")
{
    const NodeDoc d = NodeDoc("metro", "time", "Sends bang at a steady interval").alias("clock");
    REQUIRE(word_rank(d, "metro") == 0);
    REQUIRE(word_rank(d, "METRO") == 0); // case does not matter
    REQUIRE(word_rank(d, "met") == 1);
    REQUIRE(word_rank(d, "clo") == 2);
    REQUIRE(word_rank(d, "etr") == 3);
    REQUIRE(word_rank(d, "loc") == 4);
    REQUIRE(word_rank(d, "tim") == 5);
    REQUIRE(word_rank(d, "steady") == 6);
    REQUIRE_FALSE(word_rank(d, "zzz").has_value());
}

TEST_CASE("search needs every word and sorts by rank, then name", "[palette]")
{
    const auto t = types();
    REQUIRE(names(search(t, "metro")) == std::vector<std::string>{"metro", "metro.tick"});
    REQUIRE(names(search(t, "m")).front() == "metro"); // an alias "m" has rank 2... the name 1 wins
    REQUIRE(names(search(t, "f")).front() == "float");
    // every word must match: "bang" is in two descriptions, "metro" in the name of one of them
    REQUIRE(names(search(t, "bang metro")) == std::vector<std::string>{"metro"});
    REQUIRE(search(t, "nothing here").empty());
    // an empty query lists everything by name
    const auto all = names(search(t, ""));
    REQUIRE(all.size() == t.size());
    REQUIRE(all.front() == "array.len");
    REQUIRE(all.back() == "slider");
    // descriptions only match when nothing better does
    REQUIRE(names(search(t, "console")) == std::vector<std::string>{"print"});
}

TEST_CASE("categories: the known ones first", "[palette]")
{
    const auto order = category_order(types());
    REQUIRE(order ==
            std::vector<std::string>{"ui", "flow", "time", "store", "array", "io", "midi"});
}

TEST_CASE("sections: widgets in icon order, unknown ones last", "[palette]")
{
    std::vector<NodeDoc> t = types();
    t.emplace_back("knob", "ui", "A knob");
    t.emplace_back("zzz", "ui", "Unknown widget");
    t.emplace_back("button", "ui", "A button");
    REQUIRE(widget_rank("button") == 0);
    REQUIRE(widget_rank("video") == widget_order().size() - 2);
    REQUIRE(widget_rank("note") == widget_order().size() - 1);
    REQUIRE(widget_rank("mystery") == widget_order().size());
    const auto secs = palette_sections(t, search(t, ""), true);
    REQUIRE(secs.front().category == "ui");
    std::vector<std::string> ui;
    for (const NodeDoc *d : secs.front().items)
        ui.push_back(d->name);
    REQUIRE(ui == std::vector<std::string>{"button", "slider", "knob", "zzz"});
    REQUIRE(secs[1].category == "flow");
    // a query keeps the order of the hits and drops the empty categories
    const auto hit = palette_sections(t, search(t, "metro"), false);
    REQUIRE(hit.size() == 1);
    REQUIRE(hit[0].category == "time");
    REQUIRE(hit[0].items.front()->name == "metro");
}

TEST_CASE("the box editor completes names and aliases, then hints the attributes", "[palette]")
{
    std::vector<NodeDoc> t = types();
    t.emplace_back(
        NodeDoc("knob", "ui", "Rotary knob (default 0..1). @min @max @int").with_args("[initial]"));
    t.emplace_back(NodeDoc("kb", "ui", "Other"));
    // a prefix: shorter names first; aliases lead to their node
    const BoxHint h = box_hint(t, "m");
    REQUIRE(h.items.size() == 4); // m (alias of metro), metro, midiin, metro.tick
    REQUIRE(h.items[0].insert == "m");
    REQUIRE(h.items[0].label == "m → metro");
    REQUIRE(h.items[1].insert == "metro");
    REQUIRE(box_hint(t, "M").items.size() == 4); // case does not matter
    REQUIRE(box_hint(t, "").items.empty());
    REQUIRE(box_hint(t, "zzz").items.empty());
    // an exact name: the signature of the node
    const BoxHint e = box_hint(t, "knob");
    REQUIRE(e.signature == "knob [initial]");
    // after a space: the signature with the attributes, and `@` completes them
    const BoxHint a = box_hint(t, "knob 0.5 @m");
    REQUIRE(a.signature == "knob [initial] @min @max @int");
    REQUIRE(a.head == "knob 0.5 ");
    REQUIRE(a.items.size() == 2);
    REQUIRE(a.items[0].insert == "@min");
    REQUIRE(box_hint(t, "knob 0.5 @min").items.empty()); // already complete
    REQUIRE(box_hint(t, "knob 0.5 x").items.empty());
    REQUIRE(box_hint(t, "nosuch 1").signature.empty());
    // attributes declared in the syntax complete too, with what the doc says of them
    t.emplace_back(NodeDoc("serial", "device", "Serial port. @eol appended to text lines.")
                       .with_args("<path> [@framing line|slip|cobs|raw]"));
    const BoxHint f = box_hint(t, "serial /dev/x @");
    REQUIRE(f.items.size() == 2);
    REQUIRE(f.items[0].insert == "@framing");
    REQUIRE(f.items[0].description == "line|slip|cobs|raw");
    REQUIRE(f.items[1].insert == "@eol");
    REQUIRE(f.items[1].description == "appended to text lines");
    REQUIRE(f.signature == "serial <path> [@framing line|slip|cobs|raw] @eol");
    // no more than eight
    std::vector<NodeDoc> many;
    for (int i = 0; i < 20; ++i)
        many.emplace_back("n" + std::to_string(i), "x", "d");
    REQUIRE(box_hint(many, "n").items.size() == max_suggestions);
    REQUIRE(doc_attributes(NodeDoc("w", "ui", "Say a@b @x @y @x")) ==
            std::vector<std::string>{"@x", "@y"});
}

TEST_CASE("added objects step diagonally and wrap after eight", "[palette]")
{
    REQUIRE(add_shift(0).dx == 0);
    REQUIRE(add_shift(1).dx == 18);
    REQUIRE(add_shift(1).dy == 26);
    REQUIRE(add_shift(7).dy == 182);
    REQUIRE(add_shift(8).dx == 0);
}

namespace {

const MenuItem &find(const std::vector<MenuItem> &items, std::string_view id)
{
    for (const auto &i : items)
        if (i.id == id)
            return i;
    FAIL("no menu item " << id);
    return items.front();
}

} // namespace

TEST_CASE("a viewer can only look and copy", "[menu]")
{
    MenuState s; // no lock
    s.selected = 2;
    const auto edit = menu_items(Menu::Edit, s);
    REQUIRE_FALSE(find(edit, "edit.undo").enabled);
    REQUIRE_FALSE(find(edit, "edit.cut").enabled);
    REQUIRE(find(edit, "edit.copy").enabled);
    REQUIRE_FALSE(find(edit, "edit.paste").enabled);
    REQUIRE(find(edit, "edit.select_all").enabled);
    const auto file = menu_items(Menu::File, s);
    REQUIRE_FALSE(find(file, "file.save").enabled);
    REQUIRE(find(file, "file.quit").enabled);
}

TEST_CASE("an editor: what depends on the selection and the history", "[menu]")
{
    MenuState s;
    s.can_edit = true;
    auto edit = menu_items(Menu::Edit, s);
    REQUIRE_FALSE(find(edit, "edit.undo").enabled);
    REQUIRE(find(edit, "edit.paste").enabled);
    REQUIRE_FALSE(find(edit, "edit.duplicate").enabled); // nothing selected
    REQUIRE_FALSE(find(edit, "edit.delete").enabled);
    REQUIRE_FALSE(find(edit, "edit.edit_text").enabled);
    s.can_undo = true;
    s.selected = 1;
    s.selected_is_subpatch = true;
    edit = menu_items(Menu::Edit, s);
    REQUIRE(find(edit, "edit.undo").enabled);
    REQUIRE_FALSE(find(edit, "edit.redo").enabled);
    REQUIRE(find(edit, "edit.edit_text").enabled); // exactly one
    REQUIRE(find(edit, "edit.open_sub").enabled);
    REQUIRE_FALSE(find(edit, "edit.close_sub").enabled);
    s.selected = 3;
    s.in_subpatch = true;
    edit = menu_items(Menu::Edit, s);
    REQUIRE_FALSE(find(edit, "edit.edit_text").enabled); // more than one
    REQUIRE(find(edit, "edit.close_sub").enabled);
    // a selected connection can be deleted
    s.selected = 0;
    s.connection_selected = true;
    REQUIRE(find(menu_items(Menu::Edit, s), "edit.delete").enabled);
}

TEST_CASE("run mode locks the canvas but not copying or navigating", "[menu]")
{
    MenuState s;
    s.can_edit = true;
    s.locked = true;
    s.selected = 1;
    const auto edit = menu_items(Menu::Edit, s);
    REQUIRE_FALSE(find(edit, "edit.cut").enabled);
    REQUIRE_FALSE(find(edit, "edit.paste").enabled);
    REQUIRE(
        std::ranges::none_of(edit, [](const auto &it) { return it.id.starts_with("edit.new_"); }));
    REQUIRE_FALSE(find(edit, "edit.select_all").enabled);
    REQUIRE_FALSE(find(edit, "edit.copy").enabled);
    const auto view = menu_items(Menu::View, s);
    REQUIRE(find(view, "view.run_mode").checkable);
    REQUIRE(find(view, "view.run_mode").checked);
    REQUIRE(find(view, "view.run_mode").shortcut == "Ctrl+E");
    REQUIRE_FALSE(shortcut_list().empty());
}

TEST_CASE("View offers the log watermark and the log window as checkable items", "[menu]")
{
    MenuState s;
    auto view = menu_items(Menu::View, s);
    REQUIRE(find(view, "view.log").checkable);
    REQUIRE(find(view, "view.log").checked); // the watermark is shown by default
    REQUIRE(find(view, "view.log_window").checkable);
    REQUIRE_FALSE(find(view, "view.log_window").checked); // the full log is hidden by default
    s.log_shown = false;
    s.log_window_open = true;
    view = menu_items(Menu::View, s);
    REQUIRE_FALSE(find(view, "view.log").checked);
    REQUIRE(find(view, "view.log_window").checked);
    // both work without the edit lock: they only change what is shown
    REQUIRE(find(view, "view.log").enabled);
    REQUIRE(find(view, "view.log_window").enabled);
}

TEST_CASE("View → Detach panel is a check item with F2 and works for everyone", "[menu]")
{
    MenuState s;
    auto view = menu_items(Menu::View, s);
    REQUIRE(find(view, "view.detach_panel").checkable);
    REQUIRE_FALSE(find(view, "view.detach_panel").checked);
    REQUIRE(find(view, "view.detach_panel").shortcut == "F2");
    REQUIRE(find(view, "view.detach_panel").enabled); // a viewer can look at the panel too
    s.panel_detached = true;
    view = menu_items(Menu::View, s);
    REQUIRE(find(view, "view.detach_panel").checked);
    // the old "Panel window" item is gone: the panel is a mode of the window
    for (const auto &it : view)
        REQUIRE(it.id != "view.panel");
}

TEST_CASE("View → Snap to guides is a check item, on by default", "[menu]")
{
    MenuState s;
    auto view = menu_items(Menu::View, s);
    REQUIRE(find(view, "view.snap").checkable);
    REQUIRE(find(view, "view.snap").checked);
    s.snap_on = false;
    view = menu_items(Menu::View, s);
    REQUIRE_FALSE(find(view, "view.snap").checked);
}

TEST_CASE("the keyboard shortcuts window knows the panel keys of M12", "[menu]")
{
    const auto list = shortcut_list();
    const auto has = [&](const std::string &keys) {
        return std::ranges::any_of(list, [&](const auto &e) { return e.first == keys; });
    };
    REQUIRE(has("F2")); // Detach panel: the same key as the menu item
    REQUIRE(has("F11"));
    REQUIRE(has("Esc"));
    REQUIRE(has("Shift+click (panel)"));
    REQUIRE(has("wheel (panel)"));
    REQUIRE(has("double click (panel, arrange)"));
    // every key of the View menu items is in the window
    for (const MenuItem &it : menu_items(Menu::View, MenuState{}))
        if (!it.shortcut.empty() && it.shortcut != "Ctrl+E")
            REQUIRE(has(it.shortcut));
    // no key twice
    for (std::size_t i = 0; i < list.size(); ++i)
        for (std::size_t j = i + 1; j < list.size(); ++j)
            REQUIRE(list[i].first != list[j].first);
}

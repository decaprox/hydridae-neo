// `csv.read` (owner, 2026-12-08; named `csv` until 2026-12-12): reads a CSV file
// into a list of rows, arrays of the columns, a dict of the columns or a list of records. The
// separator (, ; tab) and the header are guessed unless given; quotes as in RFC 4180; a number with
// a decimal comma (1,5 in a `;` file) is a number. `csv.write` (owner, 2026-12-12): appends rows to
// a CSV file, from a row, a record or a whole table in the forms `csv.read` gives; it never empties
// a file unless told to (`clear`).
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <ranges>
#include <sstream>

#include "common.hpp"
#include "hy/core/number_format.hpp"
#include "hy/nodes_std/nodes_std.hpp"

namespace hy::nodes_std {

namespace {

using Grid = std::vector<std::vector<std::string>>;

/// The separator of a text: the most frequent of `,` `;` tab in its first line (`,` if none).
char guess_separator(std::string_view text)
{
    const std::string_view line = text.substr(0, text.find('\n'));
    char best = ',';
    std::ptrdiff_t most = 0;
    for (const char c : {',', ';', '\t'})
        if (const auto n = std::ranges::count(line, c); n > most)
            best = c, most = n;
    return best;
}

/// The cells of every line; quoted cells may hold the separator, `""` and line breaks.
Grid parse_csv(std::string_view text, char sep)
{
    Grid rows;
    std::vector<std::string> row;
    std::string cell;
    bool quoted = false, any = false;
    const auto end_row = [&] {
        row.push_back(std::move(cell));
        cell.clear();
        if (!(row.size() == 1 && row[0].empty() && !any)) // a blank line is no row
            rows.push_back(std::move(row));
        row.clear();
        any = false;
    };
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            if (c == '"' && i + 1 < text.size() && text[i + 1] == '"')
                cell += '"', ++i;
            else if (c == '"')
                quoted = false;
            else
                cell += c;
        } else if (c == '"') {
            quoted = any = true;
        } else if (c == sep) {
            row.push_back(std::move(cell));
            cell.clear();
            any = true;
        } else if (c == '\n') {
            end_row();
        } else if (c != '\r' || (i + 1 < text.size() && text[i + 1] != '\n')) {
            cell += c;
        }
    }
    if (!cell.empty() || !row.empty() || any)
        end_row();
    return rows;
}

std::string_view trim(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
        s.remove_suffix(1);
    return s;
}

/// A cell as a number: `1.5`, `-2e3`, `1,5` (a decimal comma); nullopt for anything else.
std::optional<double> number_of(std::string_view cell)
{
    std::string s(trim(cell));
    if (s.empty())
        return std::nullopt;
    if (s.front() == '+')
        s.erase(0, 1);
    if (std::ranges::count(s, ',') == 1 && !s.contains('.'))
        std::ranges::replace(s, ',', '.');
    double v = 0;
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || p != s.data() + s.size())
        return std::nullopt;
    return v;
}

/// A cell as a value: an integer, a float, or the text as a string ("" for an empty cell).
Value cell_value(std::string_view cell)
{
    if (const auto v = number_of(cell)) {
        std::int64_t i = 0;
        const std::string_view t = trim(cell);
        const auto [p, ec] = std::from_chars(t.data(), t.data() + t.size(), i);
        if (ec == std::errc{} && p == t.data() + t.size())
            return Value::from(i);
        return Value::from(*v);
    }
    return Value::string(cell);
}

enum class As { Rows, Array, Dict, Records };

/// The header: the first row when it has a cell that is not a number and is not empty, and
/// some later row has a number (a table of text alone has none).
bool guess_header(const Grid &rows)
{
    if (rows.size() < 2)
        return false;
    const auto text = [](const std::string &c) { return !trim(c).empty() && !number_of(c); };
    if (!std::ranges::any_of(rows[0], text))
        return false;
    return std::ranges::any_of(rows | std::views::drop(1), [](const auto &r) {
        return std::ranges::any_of(r,
                                   [](const std::string &c) { return number_of(c).has_value(); });
    });
}

/// A column: an array when every cell is a number or empty (NaN), else a list of values.
Value column(const Grid &rows, std::size_t from, std::size_t c)
{
    std::vector<double> nums;
    bool numeric = true;
    for (std::size_t r = from; r < rows.size() && numeric; ++r) {
        const std::string cell = c < rows[r].size() ? rows[r][c] : std::string();
        if (const auto v = number_of(cell))
            nums.push_back(*v);
        else if (trim(cell).empty())
            nums.push_back(std::numeric_limits<double>::quiet_NaN());
        else
            numeric = false;
    }
    if (numeric)
        return Value::array(Array::f64(std::move(nums)));
    std::vector<Value> out;
    for (std::size_t r = from; r < rows.size(); ++r)
        out.push_back(c < rows[r].size() ? cell_value(rows[r][c]) : Value::string(""));
    return Value::list(std::move(out));
}

struct Table
{
    Value value;
    std::size_t rows = 0, cols = 0;
};

Table convert(const Grid &rows, As as, std::optional<bool> header_given)
{
    const bool header = header_given.value_or(guess_header(rows));
    const std::size_t from = header && !rows.empty() ? 1 : 0;
    std::size_t cols = 0;
    for (const auto &r : rows)
        cols = std::max(cols, r.size());
    std::vector<std::string> names;
    for (std::size_t c = 0; c < cols; ++c) {
        std::string n = header && c < rows[0].size() ? std::string(trim(rows[0][c])) : "";
        names.push_back(n.empty() ? std::to_string(c) : n);
    }
    Table t;
    t.rows = rows.size() - std::min(rows.size(), from);
    t.cols = cols;
    switch (as) {
    case As::Rows: {
        std::vector<Value> out;
        for (std::size_t r = from; r < rows.size(); ++r) {
            std::vector<Value> row;
            for (const auto &c : rows[r])
                row.push_back(cell_value(c));
            out.push_back(Value::list(std::move(row)));
        }
        t.value = Value::list(std::move(out));
        break;
    }
    case As::Array: {
        if (cols == 1) {
            t.value = column(rows, from, 0);
            break;
        }
        std::vector<Value> out;
        for (std::size_t c = 0; c < cols; ++c)
            out.push_back(column(rows, from, c));
        t.value = Value::list(std::move(out));
        break;
    }
    case As::Dict: {
        std::map<Symbol, Value> out;
        for (std::size_t c = 0; c < cols; ++c)
            out.insert_or_assign(Symbol::intern(names[c]), column(rows, from, c));
        t.value = Value::dict(std::move(out));
        break;
    }
    case As::Records: {
        std::vector<Value> out;
        for (std::size_t r = from; r < rows.size(); ++r) {
            std::map<Symbol, Value> rec;
            for (std::size_t c = 0; c < cols; ++c)
                rec.insert_or_assign(Symbol::intern(names[c]), c < rows[r].size()
                                                                   ? cell_value(rows[r][c])
                                                                   : Value::string(""));
            out.push_back(Value::dict(std::move(rec)));
        }
        t.value = Value::list(std::move(out));
        break;
    }
    }
    return t;
}

std::optional<As> parse_as(std::string_view s)
{
    if (s == "rows" || s == "list")
        return As::Rows;
    if (s == "array" || s == "columns")
        return As::Array;
    if (s == "dict")
        return As::Dict;
    if (s == "records")
        return As::Records;
    return std::nullopt;
}

std::string text_of(const Value &v)
{
    if (const StringPtr *s = v.get_if<StringPtr>(); s && *s)
        return **s;
    return to_string(v);
}

class Csv final : public Node
{
public:
    Csv(std::string path, As as, std::optional<char> sep, std::optional<bool> header)
        : path_(std::move(path))
        , as_(as)
        , sep_(sep)
        , header_(header)
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        std::vector<Value> xs;
        if (const ListPtr *l = value.get_if<ListPtr>(); l && *l)
            xs = **l;
        else
            xs = {value};
        const Symbol *verb = xs.empty() ? nullptr : xs[0].get_if<Symbol>();
        const std::string_view v = verb ? verb->view() : std::string_view{};
        if (value == Value::bang() || (v == "load" && xs.size() == 1)) {
            load(ctx);
        } else if ((v == "open" || v == "load") && xs.size() == 2) {
            path_ = text_of(xs[1]);
            load(ctx);
        } else if (v == "as" && xs.size() == 2) {
            const auto as = parse_as(text_of(xs[1]));
            if (!as) {
                ctx.error("as: expected rows, array, dict or records, got " + quoted(xs[1]));
                return;
            }
            as_ = *as;
            if (rows_)
                send(ctx);
        } else if (xs.size() == 1 && (value.get_if<StringPtr>() || verb)) {
            path_ = text_of(value); // a path alone: that file
            load(ctx);
        } else {
            ctx.error("expected bang, a path, `open path`, `load` or `as rows|array|dict|records`, "
                      "got " +
                      quoted(value));
        }
    }

private:
    void load(Ctx &ctx)
    {
        if (path_.empty()) {
            ctx.error("no file: give a path (`csv.read data.csv`, or `open data.csv`)");
            return;
        }
        std::ifstream in(path_, std::ios::binary);
        if (!in) {
            ctx.error(path_ + ": cannot open");
            return;
        }
        std::stringstream ss;
        ss << in.rdbuf();
        std::string text = std::move(ss).str();
        if (text.starts_with("\xEF\xBB\xBF")) // a UTF-8 byte order mark (Excel)
            text.erase(0, 3);
        rows_ = parse_csv(text, sep_.value_or(guess_separator(text)));
        send(ctx);
    }
    void send(Ctx &ctx)
    {
        Table t = convert(*rows_, as_, header_);
        ctx.clear_error();
        ctx.set_status(std::to_string(t.rows) + " × " + std::to_string(t.cols));
        ctx.emit(0, std::move(t.value));
    }

    std::string path_;
    As as_;
    std::optional<char> sep_;
    std::optional<bool> header_;
    std::optional<Grid> rows_;
};

// ---------------------------------------------------------------- csv.write

/// The text of one cell: numbers plainly (no exponent, integers without `.0`), a bool as 1 or 0,
/// text as it is; a list or anything else as `print` shows it.
std::string cell_text(const Value &v)
{
    if (const auto *i = v.get_if<std::int64_t>())
        return std::to_string(*i);
    if (const auto *d = v.get_if<double>())
        return fmt_display(*d);
    if (const auto *q = v.get_if<Quantity>())
        return fmt_display(q->value);
    if (const auto *b = v.get_if<bool>())
        return *b ? "1" : "0";
    if (const auto *sym = v.get_if<Symbol>())
        return std::string(sym->view());
    if (const StringPtr *str = v.get_if<StringPtr>(); str && *str)
        return **str;
    if (v == Value::bang())
        return "";
    return to_string(v);
}

/// A cell as RFC 4180 writes it: in quotes (with `""` for a quote) when it holds the separator,
/// a quote, a line break, or spaces at an end.
std::string quote_cell(std::string text, char sep)
{
    const bool needs = text.find_first_of(std::string{sep, '"', '\n', '\r'}) != std::string::npos ||
                       (!text.empty() && (text.front() == ' ' || text.back() == ' '));
    if (!needs)
        return text;
    std::string out = "\"";
    for (const char c : text)
        out += c == '"' ? std::string("\"\"") : std::string(1, c);
    return out + '"';
}

/// The cells of a row: the items of a list, the values of an array (an array or a list inside a
/// list gives its items too), one value alone.
void row_cells(const Value &v, std::vector<std::string> &out, bool top = true)
{
    if (const ListPtr *l = v.get_if<ListPtr>(); l && *l && top) {
        for (const Value &x : **l)
            row_cells(x, out, false);
    } else if (const auto *a = v.get_if<Array>()) {
        for (std::size_t i = 0; i < a->size(); ++i)
            out.push_back(fmt_display(a->get_f64(i).value_or(0)));
    } else {
        out.push_back(cell_text(v));
    }
}

const std::map<Symbol, Value> *dict_of(const Value &v)
{
    const DictPtr *d = v.get_if<DictPtr>();
    return d && *d ? d->get() : nullptr;
}

const std::vector<Value> *list_of(const Value &v)
{
    const ListPtr *l = v.get_if<ListPtr>();
    return l && *l ? l->get() : nullptr;
}

/// The length of a column of a dict of columns: an array, a list, or one value.
std::size_t column_length(const Value &v)
{
    if (const auto *a = v.get_if<Array>())
        return a->size();
    if (const auto *l = list_of(v))
        return l->size();
    return 1;
}

Value column_cell(const Value &v, std::size_t i)
{
    if (const auto *a = v.get_if<Array>())
        return i < a->size() ? Value::from(a->get_f64(i).value_or(0)) : Value::string("");
    if (const auto *l = list_of(v))
        return i < l->size() ? (*l)[i] : Value::string("");
    return i == 0 ? v : Value::string("");
}

class CsvWrite final : public Node
{
public:
    CsvWrite(std::string path, char sep, std::vector<std::string> header)
        : path_(std::move(path))
        , sep_(sep)
        , header_(std::move(header))
    {}
    void on_input(Ctx &ctx, std::size_t, Value value) override
    {
        const auto *xs = list_of(value);
        const Symbol *verb =
            xs && !xs->empty() ? (*xs)[0].get_if<Symbol>() : value.get_if<Symbol>();
        const std::string_view v = verb ? verb->view() : std::string_view{};
        const std::size_t n = xs ? xs->size() : 1;
        if (value == Value::bang()) {
            return; // every write is on the disk already
        } else if (v == "open" && n == 2) {
            out_.reset();
            path_ = text_of((*xs)[1]);
            columns_.clear();
            rows_ = 0;
            ctx.clear_error();
            ctx.set_status(std::filesystem::path(path_).filename().string());
            return;
        } else if (v == "clear" && n == 1) {
            if (!open(ctx, true))
                return;
            columns_.clear();
            rows_ = 0;
            ctx.clear_error();
            ctx.set_status("empty → " + std::filesystem::path(path_).filename().string());
            return;
        } else if (v == "close" && n == 1) {
            out_.reset();
            return;
        }
        std::vector<std::vector<std::string>> rows;
        if (const auto *d = dict_of(value)) {
            const bool columns = std::ranges::any_of(*d, [](const auto &kv) {
                return kv.second.template get_if<Array>() || list_of(kv.second);
            });
            if (columns) { // a dict of columns (`csv.read @as dict`): as many rows as the longest
                std::size_t len = 0;
                for (const auto &[k, col] : *d)
                    len = std::max(len, column_length(col));
                take_columns(*d);
                for (std::size_t i = 0; i < len; ++i)
                    rows.push_back(record_row(*d, i, true));
            } else {
                take_columns(*d);
                rows.push_back(record_row(*d, 0, false));
            }
        } else if (xs && !xs->empty() && std::ranges::all_of(*xs, [](const Value &x) {
                       return list_of(x) != nullptr;
                   })) { // rows (`csv.read @as rows`)
            for (const Value &r : *xs) {
                rows.emplace_back();
                row_cells(r, rows.back());
            }
        } else if (xs && !xs->empty() && std::ranges::all_of(*xs, [](const Value &x) {
                       return dict_of(x) != nullptr;
                   })) { // records (`csv.read @as records`)
            take_columns(*dict_of((*xs)[0]));
            for (const Value &r : *xs)
                rows.push_back(record_row(*dict_of(r), 0, false));
        } else if (xs && xs->empty()) {
            return;
        } else { // one row
            rows.emplace_back();
            row_cells(value, rows.back());
        }
        write(ctx, rows);
    }
    void on_stop() override { out_.reset(); }

private:
    /// The columns of a record or a table of columns: @header when given, else its keys, the
    /// first time; later ones are written in the same columns (keys not among them are left out).
    void take_columns(const std::map<Symbol, Value> &d)
    {
        if (!columns_.empty())
            return;
        if (!header_.empty())
            columns_ = header_;
        else
            for (const auto &[k, val] : d)
                columns_.emplace_back(k.view());
    }
    std::vector<std::string> record_row(const std::map<Symbol, Value> &d, std::size_t i,
                                        bool columns) const
    {
        std::vector<std::string> row;
        for (const std::string &c : columns_) {
            const auto it = d.find(Symbol::intern(c));
            if (it == d.end())
                row.emplace_back();
            else
                row.push_back(cell_text(columns ? column_cell(it->second, i) : it->second));
        }
        return row;
    }
    /// Opens the file to append to it (`truncate`: emptied); its folder is made when missing.
    bool open(Ctx &ctx, bool truncate)
    {
        if (path_.empty()) {
            ctx.error("no file: give a path (`csv.write data.csv`, or `open data.csv`)");
            return false;
        }
        out_.reset();
        std::error_code ec;
        const std::filesystem::path p(path_);
        if (p.has_parent_path())
            std::filesystem::create_directories(p.parent_path(), ec);
        empty_ =
            truncate || !std::filesystem::exists(p, ec) || std::filesystem::file_size(p, ec) == 0;
        out_.emplace(path_, std::ios::binary | (truncate ? std::ios::trunc : std::ios::app));
        if (!*out_) {
            out_.reset();
            ctx.error(path_ + ": cannot write");
            return false;
        }
        return true;
    }
    std::string line(const std::vector<std::string> &cells) const
    {
        std::string out;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (i > 0)
                out += sep_;
            out += quote_cell(cells[i], sep_);
        }
        return out + '\n';
    }
    void write(Ctx &ctx, const std::vector<std::vector<std::string>> &rows)
    {
        if (!out_ && !open(ctx, false))
            return;
        std::string text;
        if (empty_) { // a new file gets the header first: @header, or the columns of the records
            const auto &h = header_.empty() ? columns_ : header_;
            if (!h.empty())
                text += line(h);
            if (columns_.empty())
                columns_ = header_;
        }
        for (const auto &r : rows)
            text += line(r);
        if (text.empty())
            return;
        *out_ << text;
        out_->flush(); // on the disk at once: a crash or a power cut loses nothing written
        if (!*out_) {
            out_.reset();
            ctx.error(path_ + ": cannot write");
            return;
        }
        empty_ = false;
        rows_ += rows.size();
        ctx.clear_error();
        ctx.set_status(std::to_string(rows_) + " rows → " +
                       std::filesystem::path(path_).filename().string());
    }

    std::string path_;
    char sep_;
    std::vector<std::string> header_;
    std::vector<std::string> columns_;
    std::optional<std::ofstream> out_;
    bool empty_ = false;
    std::size_t rows_ = 0;
};

std::expected<char, std::string> parse_sep(const Attrs &attrs)
{
    const auto it = attrs.find("sep");
    if (it == attrs.end())
        return ',';
    const std::string s = text_of(it->second);
    if (s == "tab" || s == "\\t" || s == "\t")
        return '\t';
    if (s.size() == 1)
        return s[0];
    return std::unexpected("@sep: one character or tab, got `" + s + "`");
}

} // namespace

void register_csv(Registry &r)
{
    r.add(NodeDoc("csv.read", "io",
                  "Reads a CSV file. @as rows (default): a list of rows, each a list of cells "
                  "(numbers as numbers); array: an array per column (a list of them, or one "
                  "array for one column; a column with text is a list); dict: column name -> "
                  "its array; records: a list of dicts, one per row. Bang (or `load`) reads "
                  "the file again; a path or `open path` reads another; `as …` changes the "
                  "form. @sep , ; or tab (guessed); @header 1/0 (guessed: a first row of "
                  "text over numbers). A relative path is from the engine's folder. In the "
                  "editor, the inspector's … beside the path picks one on either machine.")
              .with_args("[path] [@as rows|array|dict|records] [@sep ,] [@header 1]"),
          [](std::span<const Value> args,
             const Attrs &attrs) -> std::expected<Instance, std::string> {
              As as = As::Rows;
              if (const auto it = attrs.find("as"); it != attrs.end()) {
                  const auto a = parse_as(text_of(it->second));
                  if (!a)
                      return std::unexpected("@as: expected rows, array, dict or records");
                  as = *a;
              }
              std::optional<char> sep;
              if (const auto it = attrs.find("sep"); it != attrs.end()) {
                  const std::string s = text_of(it->second);
                  if (s == "tab" || s == "\\t" || s == "\t")
                      sep = '\t';
                  else if (s.size() == 1)
                      sep = s[0];
                  else
                      return std::unexpected("@sep: one character or tab, got `" + s + "`");
              }
              std::optional<bool> header;
              if (const auto it = attrs.find("header"); it != attrs.end())
                  header = it->second.is_truthy();
              return Instance::make<Csv>(
                  Ports()
                      .hot("in", PortType::Any,
                           "bang or load: read; a path or open path; as rows|array|dict|records")
                      .outlet("data", PortType::Any, "the table in the form of @as"),
                  args.empty() ? std::string() : text_of(args[0]), as, sep, header);
          });

    r.add(
        NodeDoc("csv.write", "io",
                "Appends rows to a CSV file. A list is a row (an array in it gives its "
                "values); a dict is a row in the columns of @header (else of the first dict's "
                "keys); a list of lists, a list of dicts or a dict of columns (what csv.read gives "
                "@as rows, records or dict) is many rows. A new or empty file gets the header "
                "first. Each message is on the disk at once. `open path` writes to another "
                "file, `clear` empties it, `close` lets it go. Nothing already in a file is "
                "lost unless `clear`. @sep , ; or tab; @header names, comma-separated. A "
                "relative path is from the engine's folder.")
            .with_args("[path] [@sep ,] [@header a,b,c]"),
        [](std::span<const Value> args,
           const Attrs &attrs) -> std::expected<Instance, std::string> {
            const auto sep = parse_sep(attrs);
            if (!sep)
                return std::unexpected(sep.error());
            std::vector<std::string> header;
            if (const auto it = attrs.find("header"); it != attrs.end()) {
                std::vector<Value> parts;
                if (const auto *l = list_of(it->second))
                    parts = *l;
                else
                    parts = {it->second};
                for (const Value &p : parts)
                    for (auto name : std::views::split(text_of(p), ','))
                        if (const auto t = trim(std::string_view(name)); !t.empty())
                            header.emplace_back(t);
            }
            return Instance::make<CsvWrite>(
                Ports().hot("in", PortType::Any,
                            "a row, a record or a table; open path, clear or close"),
                args.empty() ? std::string() : text_of(args[0]), *sep, std::move(header));
        });
}

} // namespace hy::nodes_std

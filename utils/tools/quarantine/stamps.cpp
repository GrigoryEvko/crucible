// The stamps of a build: the files that `loop stamps` writes for the plugin.
// The head comment of utils/assay/loop/stamps.py gives each file and the rows
// that it holds.
//
// Inputs of a compile
//     A compiler cache keeps the object of a unit with the command of the unit
//     and with the files of its dependency file.  So each file that can change
//     a finding must be in one of the two.  With the argument stamps, the
//     plugin reads only these files of the tree, other than the files that the
//     front end reads:
//         the rule table        the argument rules names it.  In a build it is
//                               the file table.txt, whose hash is in the
//                               argument stamp of the command
//         files/PATH            a dependency of each unit that reads PATH
//         local.txt             a dependency of each unit that reads it
//         modes/PATH            a dependency of each unit with a finding in
//                               PATH that a mode can change
//         enforce.txt           a dependency of each unit with such a finding
//                               in a file with no mode stamp
//     Without the argument stamps, as in most compiles of the plants, the
//     rule table holds each row, and the ledgers under the root hold the count
//     rows.
//
// Local rows
//     The front end reads each token of a unit before it parses the first one.
//     The plugin reads the fact file of a file when the preprocessor enters
//     that file.  So each local row that a file of the unit can use is in the
//     table before the first declaration.
//     A fact file is current when its hash is the hash of the source file.
//     For a file of the tree with no current fact file, the plugin reads
//     local.txt, which holds each local row.
//     A generated file of the build directory has no fact file.  Most of these
//     files hold only directives, so the plugin reads local.txt only when such
//     a file declares a name of the base (load_local_rows_of).
//
// Names that no file spells
//     A macro can paste the name of a declaration, or the command line can give
//     it.  No file of the unit then has to spell the name, and no fact file has
//     to hold its rows.  load_local_rows_of() finds such a name at the first
//     question about the declaration, and it reads local.txt before the answer.

#include "plugin.h"

#include "md5.h"

#include "rows.h"

// libcpp exports deps_add_dep, and mkdeps.h, which declares it, is not one of
// the plugin headers.
void deps_add_dep(class mkdeps*, const char*);

namespace crucible_plugin {

namespace {

// The words of LINE, which one space divides.  Complexity: linear in LINE.
std::vector<std::string> words_of(const std::string& line) {
    std::vector<std::string> words;
    std::size_t start = 0;
    while (start < line.size()) {
        std::size_t end = std::min(line.find(' ', start), line.size());
        words.push_back(line.substr(start, end - start));
        start = end + 1;
    }
    return words;
}

// Calls READER with each line of TEXT from the byte START, with no line break.
template <typename Reader>
void for_each_line(const std::string& text, std::size_t start, Reader&& reader) {
    while (start < text.size()) {
        std::size_t end = std::min(text.find('\n', start), text.size());
        reader(text.substr(start, end - start));
        start = end + 1;
    }
}

// The error of a file of the stamps that is not there, or that has a line of
// no known form.
void refuse_stamps(const std::string& path, const char* problem) {
    error("quarantine: the file %s %s; %<python3 utils/bin/loop stamps%> writes it at the configure, so configure the "
          "build directory again",
          path.c_str(), problem);
}

// The index of the layer row NAME, or -1.
int layer_index(const std::string& name) {
    for (std::size_t index = 0; index < state.table.layers.size(); ++index) {
        if (state.table.layers[index].name == name) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

// The layer of a file with a path of its own in a layer row or in a language
// row, or -1.
struct LocalLayers {
    int layer = -1;
    int language = -1;
};

// The rows of this unit that stand outside the rule table.
struct StampRows {
    std::unordered_set<std::string> lines;  // each local row that the plugin read
    std::unordered_map<std::string, LocalLayers> layers;  // by the path of the file
    bool has_each_local_row = false;
    bool has_file_without_rows = false;  // the unit reads a file of the build directory
    // The kinds of each count row above zero, as RULE:KIND, by the directory or
    // the file of the row.
    std::unordered_map<std::string, std::unordered_set<std::string>> counted_kinds;
};

StampRows stamp_rows;

// Adds the local row LINE to the table.  A row that the table holds stays as
// it is.  Returns false when the line is no local row.  Complexity: O(layer
// rows).
bool add_local_row(const std::string& line) {
    if (!stamp_rows.lines.insert(line).second) {
        return true;
    }
    std::vector<std::string> words = words_of(line);
    if (words.size() >= 3 && words[0] == "home") {
        HomeRow home;
        bool is_class = false;
        for (HomeClass home_class : kHomeClasses) {
            if (words[1] == home_class_name(home_class)) {
                home.home_class = home_class;
                is_class = true;
            }
        }
        home.entity = words[2];
        home.paths.assign(words.begin() + 3, words.end());
        state.table.homes.emplace(words[2], std::move(home));
        return is_class;
    }
    if (words.size() == 2 && words[0] == "witness") {
        state.table.witnesses.insert(words[1]);
        return true;
    }
    if (words.size() == 3 && (words[0] == "layer" || words[0] == "language")) {
        int layer = layer_index(words[1]);
        LocalLayers& layers = stamp_rows.layers[words[2]];
        (words[0] == "layer" ? layers.layer : layers.language) = layer;
        return layer >= 0;
    }
    return false;
}

// Adds each local row of TEXT, the bytes of the file PATH, from the byte START.
void add_local_rows(const std::string& path, const std::string& text, std::size_t start) {
    for_each_line(text, start, [&path](const std::string& line) {
        if (!add_local_row(line)) {
            refuse_stamps(path, "holds a line that is no local row");
        }
    });
}

// The MD5 hash of TEXT in hexadecimal digits.
std::string md5_text(const std::string& text) {
    unsigned char digest[16];
    md5_buffer(text.data(), text.size(), digest);
    std::string digits;
    for (unsigned char byte : digest) {
        digits += "0123456789abcdef"[byte >> 4];
        digits += "0123456789abcdef"[byte & 0xF];
    }
    return digits;
}

// Reads the fact file of the file RELATIVE of the tree, whose real path is
// REAL.  Returns false when the file has no current fact file (the local
// rows).  Complexity: linear in the bytes of the two files.
bool load_fact_file(const std::string& relative, const std::string& real) {
    std::string path = state.stamps_dir + "/files/" + relative;
    std::string facts;
    std::string source;
    if (!read_file(path, facts) || !read_file(real, source)) {
        return false;
    }
    std::string head = "source " + md5_text(source) + "\n";
    if (!has_prefix(facts, head)) {
        return false;
    }
    add_dependency(path);
    add_local_rows(path, facts, head.size());
    return true;
}

// Reads local.txt, one time.
void load_each_local_row() {
    if (stamp_rows.has_each_local_row) {
        return;
    }
    stamp_rows.has_each_local_row = true;
    std::string path = state.stamps_dir + "/local.txt";
    std::string text;
    if (!read_file(path, text)) {
        refuse_stamps(path, "cannot be read");
        return;
    }
    add_dependency(path);
    add_local_rows(path, text, 0);
}

// True when BYTE is a byte of a name.
bool is_name_byte(char byte) {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9') || byte == '_';
}

// True when the fact file of ENTRY holds the rows of NAME: the file has its
// local rows, and its text holds the name.  Complexity: linear in the bytes
// of the file.
bool has_rows_of_name(const FileEntry& entry, const std::string& name) {
    if (!entry.has_local_rows || entry.relative.empty()) {
        return false;
    }
    static std::unordered_map<const FileEntry*, std::string> texts;
    auto [found, is_new] = texts.try_emplace(&entry);
    std::string& text = found->second;
    if (is_new && !read_file(entry.real, text)) {
        return false;
    }
    for (std::size_t at = text.find(name); at != std::string::npos; at = text.find(name, at + 1)) {
        std::size_t end = at + name.size();
        if ((at == 0 || !is_name_byte(text[at - 1])) && (end == text.size() || !is_name_byte(text[end]))) {
            return true;
        }
    }
    return false;
}

// True when a local row can name DECL: its top namespace is one of
// LOCAL_NAMESPACES of utils/assay/loop/stamps.py.
bool is_in_local_namespace(tree decl) {
    tree top = top_namespace(decl);
    if (top == NULL_TREE || top == global_namespace) {
        return false;
    }
    std::string name = identifier_text(DECL_NAME(top));
    return name == "foundation" || name == "fixy" || name == "crucible";
}

// Reads the enforce rows and the count rows of enforce.txt in place of those
// of the rule table, one time.
void load_enforce_rows() {
    static bool is_loaded = false;
    if (is_loaded) {
        return;
    }
    is_loaded = true;
    std::string path = state.stamps_dir + "/enforce.txt";
    std::string text;
    if (!read_file(path, text)) {
        refuse_stamps(path, "cannot be read");
        return;
    }
    state.table.enforces.clear();
    stamp_rows.counted_kinds.clear();
    for_each_line(text, 0, [&path](const std::string& line) {
        std::vector<std::string> words = words_of(line);
        if (words.size() >= 3 && words[0] == "enforce") {
            state.table.enforces.push_back(EnforceRow{words[1], words[2] == "error", words.size() == 4});
        } else if (words.size() >= 3 && words[0] == "count") {
            stamp_rows.counted_kinds[words[1]].insert(words.begin() + 2, words.end());
        } else {
            refuse_stamps(path, "holds a line that is no enforce row and no count row");
        }
    });
}

// The mode of the file RELATIVE, from the enforce rows and the count rows of
// the state.  The longest path decides each mode.  For the include kinds, a
// row of the scope include of the same path decides before a row of the scope
// all.  Complexity: O(rows).
FileMode mode_of_rows(const std::string& relative) {
    FileMode mode;
    std::size_t mode_length = 0;
    bool has_mode = false;
    std::size_t include_length = 0;
    bool has_include_mode = false;
    bool is_include_row_decided = false;
    for (const EnforceRow& row : state.table.enforces) {
        if (!row_holds(row.path, relative)) {
            continue;
        }
        if (!row.is_include_scope && (!has_mode || row.path.size() > mode_length)) {
            mode.is_error = row.is_error;
            mode_length = row.path.size();
            has_mode = true;
        }
        bool is_longer = !has_include_mode || row.path.size() > include_length;
        bool is_same_and_narrower =
            has_include_mode && row.path.size() == include_length && row.is_include_scope && !is_include_row_decided;
        if (is_longer || is_same_and_narrower) {
            mode.is_include_error = row.is_error;
            include_length = row.path.size();
            has_include_mode = true;
            is_include_row_decided = row.is_include_scope;
        }
    }
    for (const std::string& key : {directory_of(relative), relative}) {
        auto found = stamp_rows.counted_kinds.find(key);
        if (found != stamp_rows.counted_kinds.end()) {
            mode.counted.insert(found->second.begin(), found->second.end());
        }
    }
    return mode;
}

}  // namespace

bool read_file(const std::string& path, std::string& text) {
    FILE* stream = fopen(path.c_str(), "rb");
    if (stream == nullptr) {
        return false;
    }
    char chunk[16384];
    for (std::size_t count = 0; (count = fread(chunk, 1, sizeof chunk, stream)) > 0;) {
        text.append(chunk, count);
    }
    bool is_read = ferror(stream) == 0;
    fclose(stream);
    return is_read;
}

namespace {

// The text of one source file and the place of the first byte of each line.
struct SourceText {
    std::string text;
    std::vector<std::size_t> starts;
};

// Reads the source file FILE and finds its lines.  A mark of UTF-8 at the start
// of the file is no part of its first line.  A file that the plugin cannot read
// has no line.  Complexity: linear in the bytes of the file.
SourceText source_text_of(const char* file) {
    SourceText source;
    if (!read_file(file, source.text)) {
        source.text.clear();
        return source;
    }
    constexpr std::string_view kMark = "\xEF\xBB\xBF";
    std::size_t start = source.text.compare(0, kMark.size(), kMark) == 0 ? kMark.size() : 0;
    while (start < source.text.size()) {
        source.starts.push_back(start);
        std::size_t const end = source.text.find('\n', start);
        start = end == std::string::npos ? source.text.size() : end + 1;
    }
    return source;
}

}  // namespace

std::string_view source_line(const char* file, int line) {
    // The line maps give one address for the name of a file, so the last file needs no search.
    static std::unordered_map<std::string, SourceText> sources;
    static const char* last_file = nullptr;
    static SourceText const* last_source = nullptr;
    if (file == nullptr || line <= 0) {
        return {};
    }
    if (file != last_file) {
        auto const [found, is_new] = sources.try_emplace(file);
        if (is_new) {
            found->second = source_text_of(file);
        }
        last_file = file;
        last_source = &found->second;
    }
    std::size_t const index = static_cast<std::size_t>(line) - 1;
    if (index >= last_source->starts.size()) {
        return {};
    }
    std::string_view const text = last_source->text;
    std::size_t const start = last_source->starts[index];
    std::size_t end = index + 1 < last_source->starts.size() ? last_source->starts[index + 1] : text.size();
    if (end > start && text[end - 1] == '\n') {
        --end;
    }
    if (end > start && text[end - 1] == '\r') {
        --end;
    }
    return text.substr(start, end - start);
}

std::string directory_of(const std::string& relative) {
    std::size_t slash = relative.rfind('/');
    return slash == std::string::npos ? std::string("./") : relative.substr(0, slash + 1);
}

void add_dependency(const std::string& path) {
    if (class mkdeps* dependencies = cpp_get_deps(parse_in)) {
        deps_add_dep(dependencies, path.c_str());
    }
}

void load_local_rows(FileEntry& entry) {
    if (state.stamps_dir.empty() || stamp_rows.has_each_local_row) {
        entry.has_local_rows = true;
        return;
    }
    if (has_prefix(entry.relative, kBuildPrefix)) {
        stamp_rows.has_file_without_rows = true;
        return;
    }
    if (!load_fact_file(entry.relative, entry.real)) {
        load_each_local_row();
    }
    entry.has_local_rows = true;
}

void set_local_layers(FileEntry& entry) {
    auto found = stamp_rows.layers.find(entry.relative);
    if (found == stamp_rows.layers.end()) {
        return;
    }
    if (found->second.layer >= 0) {
        entry.file_class = FileClass::base;
        entry.layer = found->second.layer;
    }
    if (found->second.language >= 0 && entry.file_class == FileClass::base) {
        entry.language_layer = found->second.language;
    }
}

void add_counted_kind(const std::string& path, const std::string& kind) { stamp_rows.counted_kinds[path].insert(kind); }

void load_local_rows_of(tree decl) {
    if (stamp_rows.has_each_local_row || state.stamps_dir.empty() || decl == NULL_TREE || !DECL_P(decl)) {
        return;
    }
    location_t place = get_pure_location(DECL_SOURCE_LOCATION(decl));
    bool is_in_macro = linemap_location_from_macro_expansion_p(line_table, place);
    if ((!is_in_macro && !stamp_rows.has_file_without_rows) || place <= BUILTINS_LOCATION) {
        return;
    }
    // One virtual location stands for one token, so its declaration has one name.
    static std::unordered_set<location_t> judged;
    if (!judged.insert(place).second || !is_in_local_namespace(decl)) {
        return;
    }
    // No row can name a closure, an unnamed class or an operator, so no row of
    // such a declaration can be missing.
    std::string name = simple_name(decl);
    if (!std::all_of(name.begin(), name.end(), is_name_byte)) {
        return;
    }
    for (enum location_resolution_kind kind : {LRK_SPELLING_LOCATION, LRK_MACRO_EXPANSION_POINT}) {
        const line_map_ordinary* map = nullptr;
        linemap_resolve_location(line_table, place, kind, &map);
        if (map == nullptr) {
            continue;
        }
        const FileEntry& entry = classify_file(ORDINARY_MAP_FILE_NAME(map));
        // A place outside a macro is the place of the name in its file.
        if (is_in_macro ? has_rows_of_name(entry, name) : entry.has_local_rows) {
            return;
        }
    }
    load_each_local_row();
}

const FileMode& mode_of(const FileEntry& entry) {
    static std::unordered_map<const FileEntry*, FileMode> modes;
    auto [found, is_new] = modes.try_emplace(&entry);
    FileMode& mode = found->second;
    if (!is_new) {
        return mode;
    }
    std::string text;
    if (!state.stamps_dir.empty() && read_file(mode_stamp_of(entry), text)) {
        std::vector<std::string> words = words_of(text.substr(0, text.find('\n')));
        if (words.size() < 2) {
            refuse_stamps(mode_stamp_of(entry), "holds no two modes");
            return mode;
        }
        mode.is_error = words[0] == "error";
        mode.is_include_error = words[1] == "error";
        mode.counted.insert(words.begin() + 2, words.end());
        return mode;
    }
    if (!state.stamps_dir.empty()) {
        load_enforce_rows();
    }
    mode = mode_of_rows(entry.relative);
    return mode;
}

std::string mode_stamp_of(const FileEntry& entry) { return state.stamps_dir + "/modes/" + entry.relative; }

}  // namespace crucible_plugin

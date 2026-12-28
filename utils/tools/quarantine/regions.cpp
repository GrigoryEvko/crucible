// The opt-out regions.
//
// CRUCIBLE_I_KNOW_WHAT_IM_DOING("CLASS[tag]: reason") of
// foundation/Quarantine.h opens a region, and
// CRUCIBLE_END_I_KNOW_WHAT_IM_DOING closes it.  The macros expand to #pragma
// quarantine I_KNOW_WHAT_IM_DOING("CLASS[tag]: reason") and #pragma
// quarantine END_I_KNOW_WHAT_IM_DOING.  The plugin refuses such a pragma of a
// file under the root that the macros do not make, a use of a macro inside
// another macro, a reason that is not one plain string literal in the call,
// and a reason that does not start with its class, its tag and a word.  It
// also refuses a macro with other code on its line, because a region holds
// each line from the line of its begin macro to the line of its end macro.  A
// file of the language holds no region, because each finding there is an
// error in each build.  A region row of the rule table gives the places of a
// class, and the plugin refuses a region of the class in each other file (the
// places).  A finding inside a region that covers its kind is reported as
// opted-out and is not an error.  The report gives each region of the unit a
// line of the kind region, with the key of the region as its entity, and the
// ledger of the rule quarantine counts the regions of each directory and key.
// A unit that writes no report and no section gives each region a note at the
// use of its begin macro, so that a census of the notes gives each opted-out
// finding the key of its region.
//
// The named kinds.  A region says that its lines need a raw type or a raw call.
// It says nothing about the life of a borrow in them.  A region covers each kind
// with the cover by_region of kinds.def.  The text of a region can name kinds with
// the cover by_name after the tag:
//
//     CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[spent-handle](moved-use): reason")
//
// Then the region covers the named kinds.  A finding of each other kind with the
// cover by_name counts as a finding outside of each region: an error for a kind that
// is an error in each mode, and for enum-cast an error or a count, as the mode of
// the file says.  A region whose text names no kind covers each kind with the cover
// by_name too, and the ledger counts each such kind in a row of its own, so a new
// kind in a region is a finding of the rule quarantine.  No region covers a kind
// with the cover never, such as a function with a fast-math option.
//
// Two names have a comma and a space between them, and the reason says why the
// named kinds are right there.  For a borrow, it says who holds the storage and
// until when.  A name that is no such kind is an error with the list of the
// names, and so is a reason that starts with a parenthesis, because names after
// the colon name nothing.  Only a region of the class PROBE covers or names a kind
// of the forge route (is_forge_kind), so a region of a different class, such as an
// ABI region of product code, cannot hide a forged specialization.  The key of the
// region is CLASS[tag], with the names in the order of their texts after it.  The
// module of the rule quarantine refuses a name that covers no finding
// (assay.guard.engines.plugin.quarantine, the named kinds).
//
// The tags.  The tag of a region is words of lowercase letters and digits,
// joined by single hyphens, in at most kMostTagBytes bytes.  It names the
// region in the ledger, so a change of the words of the reason keeps the row
// of the region.  The rule quarantine refuses two regions of one directory
// with one key (assay.guard.engines.plugin.quarantine).

#include "plugin.h"

#include <algorithm>

namespace crucible_plugin {

namespace {

constexpr char kBeginPragma[] = "I_KNOW_WHAT_IM_DOING";
constexpr char kEndPragma[] = "END_I_KNOW_WHAT_IM_DOING";
// The class of a region that a test of a forge opens.
constexpr char kProbeClass[] = "PROBE:";
// The most bytes of the tag of a region (the tags).
constexpr std::size_t kMostTagBytes = 32;

// The class of a reason with its colon, such as "PROBE:", the key of its region
// with no names, such as "PROBE[fixture-forges-a-mint]", the key with its names,
// the kinds that the reason names in the order of their texts, the first name that
// is no such kind, and the count of the bytes before the colon of the reason
// (parts_of_reason()).
struct ReasonParts {
    std::string reason_class;
    std::string tag_key;
    std::string key;
    std::vector<Kind> names;
    std::string wrong_name;
    std::size_t size = 0;
};

// The expansion point of the macro named macro that made the pragma at location,
// or UNKNOWN_LOCATION when no such macro made it, or when a quarantined file
// defines the macro.  The front end gives each token of a _Pragma the location
// of the _Pragma operator, so the maps of the macro expansion lead to the
// macro.  Complexity: O(depth of the macro expansion).
location_t region_macro_expansion(location_t location, const char* macro) {
    location_t current = location;
    for (int depth = 0; depth < kMacroDepth && linemap_location_from_macro_expansion_p(line_table, current); ++depth) {
        const line_map* map = linemap_lookup(line_table, current);
        const line_map_macro* macro_map = linemap_check_macro(map);
        cpp_hashnode* node = MACRO_MAP_MACRO(macro_map);
        if (node != nullptr && cpp_user_macro_p(node)
            && std::strcmp(reinterpret_cast<const char*>(NODE_NAME(node)), macro) == 0) {
            expanded_location definition = expand_location(cpp_macro_definition_location(node));
            if (definition.file == nullptr) {
                return UNKNOWN_LOCATION;
            }
            FileClass file_class = classify_file(definition.file).file_class;
            bool is_trusted = file_class != FileClass::quarantined && file_class != FileClass::unclassified;
            return is_trusted ? macro_map->get_expansion_point_location() : UNKNOWN_LOCATION;
        }
        current = linemap_unwind_toward_expansion(line_table, current, &map);
    }
    return UNKNOWN_LOCATION;
}

// The place of a region pragma at location: the place where the file uses
// macro.  A pragma of a file outside the source root gives no place and no
// error.  A pragma of a file under the root that macro does not make is an
// error, which the function reports.  A use of macro inside another macro is
// an error too: the place of the region would then be the definition of that
// macro, and the ledger would count the region in that file.  expansion gets
// the expansion point of macro.  Returns a place with no file when the pragma
// opens or closes nothing.
Place region_place(location_t location, const char* macro, const char* pragma, location_t& expansion) {
    Place place = place_of(location, Scope::tree);
    if (place.file == nullptr) {
        return place;
    }
    expansion = region_macro_expansion(location, macro);
    if (expansion == UNKNOWN_LOCATION) {
        error_at(location,
                 "%<#pragma quarantine %s%> comes only from the macro %qs of %<foundation/Quarantine.h%>; use the "
                 "macro, which the plugin knows, and not the pragma",
                 pragma, macro);
        return Place{};
    }
    if (linemap_location_from_macro_expansion_p(line_table, expansion)) {
        error_at(expansion,
                 "the macro %qs is used inside another macro.  Write it directly in the file, so that the ledger "
                 "counts the region and its end in the file that uses them",
                 macro);
        return Place{};
    }
    return place_of(expansion, Scope::tree);
}

// The line of the source that holds expansion, and the index of the column of
// expansion in it.  Returns false when the plugin cannot read the line, or
// when the column is past the end of the line that the file cache gives: the
// file cache reads the line from the disk, and a #line directive, a line
// marker or an edit of the file during the compile moves the line.  The
// callers then refuse the region.
bool region_line_at(location_t expansion, std::string& text, std::size_t& at) {
    expanded_location where = expand_location(expansion);
    if (where.file == nullptr || where.line <= 0 || where.column <= 0) {
        return false;
    }
    diagnostics::char_span line = global_dc->get_file_cache().get_source_line(where.file, where.line);
    if (!line) {
        return false;
    }
    text.assign(line.get_buffer(), line.length());
    at = static_cast<std::size_t>(where.column - 1);
    return at <= text.size();
}

bool is_blank(char byte) { return byte == ' ' || byte == '\t' || byte == '\r'; }

// True when the source spells the call of the begin macro at expansion as
// CRUCIBLE_I_KNOW_WHAT_IM_DOING("reason") on one line, with only spaces and
// tabs between the tokens.  A search of the source finds a region by its tag
// or its reason only in this form.
// Complexity: O(length of the line).
bool is_plain_region_call(location_t expansion, const std::string& reason) {
    std::string text;
    std::size_t at = 0;
    if (!region_line_at(expansion, text, at)) {
        return false;
    }
    auto take = [&text, &at](const std::string& word) {
        while (at < text.size() && is_blank(text[at])) {
            ++at;
        }
        if (text.compare(at, word.size(), word) != 0) {
            return false;
        }
        at += word.size();
        return true;
    };
    return take(kBeginMacro) && take("(") && take("\"" + reason + "\"") && take(")");
}

// True when the line of expansion holds only the call text that starts at
// expansion, with blanks before and after it.  A region holds each line from
// the line of its begin macro to the line of its end macro, so code on the
// line of a macro would be inside the region.  Complexity: O(length of the
// line).
bool is_alone_on_line(location_t expansion, const std::string& call) {
    std::string text;
    std::size_t at = 0;
    if (!region_line_at(expansion, text, at) || text.compare(at, call.size(), call) != 0) {
        return false;
    }
    for (std::size_t index = 0; index < at; ++index) {
        if (!is_blank(text[index])) {
            return false;
        }
    }
    for (std::size_t index = at + call.size(); index < text.size(); ++index) {
        if (!is_blank(text[index])) {
            return false;
        }
    }
    return true;
}

// True when tag is words of lowercase letters and digits, joined by single
// hyphens, in at most kMostTagBytes bytes (the tags).
bool is_tag(const std::string& tag) {
    if (tag.empty() || tag.size() > kMostTagBytes || tag.front() == '-' || tag.back() == '-') {
        return false;
    }
    for (std::size_t index = 0; index < tag.size(); ++index) {
        char byte = tag[index];
        bool is_word_byte = (byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9');
        bool is_joint = byte == '-' && tag[index - 1] != '-';
        if (!is_word_byte && !is_joint) {
            return false;
        }
    }
    return true;
}

// True when kind is a kind of the forge route: a specialization of a template
// of the base outside its home, a declaration in a namespace of the base, or a
// brand that a caller can name.  Only a region of the class PROBE: names such a
// kind (can_name).
bool is_forge_kind(Kind kind) {
    switch (kind) {
        case Kind::specialization_outside_home:
        case Kind::specialization_forward_declaration:
        case Kind::base_namespace_declaration:
        case Kind::base_namespace_using_directive:
        case Kind::fresh_deduced_brand:
        case Kind::fresh_named_brand:
            return true;
        default:
            return false;
    }
}

// True when a region of the class reason_class can name kind (the named kinds).
bool can_name(const std::string& reason_class, Kind kind) {
    return is_named_cover_kind(kind) && (!is_forge_kind(kind) || reason_class == kProbeClass);
}

// The texts of the kinds that a region of the class reason_class can name, with a
// comma between two texts, for the error of a wrong name.  Complexity: O(kinds).
std::string name_list_of(const std::string& reason_class) {
    std::string list;
    for (Kind kind : kKinds) {
        if (can_name(reason_class, kind)) {
            list += (list.empty() ? "" : ", ") + std::string(kind_name(kind));
        }
    }
    return list;
}

// Reads the names text, such as "moved-use, two-names", into parts, with the names
// in the order of their texts after the key.  A text that is no kind that the
// region can name, and a second use of one name, go to wrong_name.  Complexity:
// O(names * kinds).
void read_names(const std::string& text, ReasonParts& parts) {
    for (std::size_t start = 0; start <= text.size();) {
        std::size_t const comma = std::min(text.find(", ", start), text.size());
        std::string const name = text.substr(start, comma - start);
        auto const* const found = std::find_if(std::begin(kKinds), std::end(kKinds), [&](Kind kind) {
            return name == kind_name(kind) && can_name(parts.reason_class, kind);
        });
        bool const is_kind = found != std::end(kKinds);
        if (!is_kind || std::find(parts.names.begin(), parts.names.end(), *found) != parts.names.end()) {
            parts.wrong_name = parts.wrong_name.empty() ? "\"" + name + "\"" : parts.wrong_name;
        } else {
            parts.names.push_back(*found);
        }
        start = comma + 2;
    }
    std::sort(parts.names.begin(), parts.names.end(),
              [](Kind left, Kind right) { return std::strcmp(kind_name(left), kind_name(right)) < 0; });
    std::string joined;
    for (Kind kind : parts.names) {
        joined += (joined.empty() ? "" : ", ") + std::string(kind_name(kind));
    }
    if (!joined.empty()) {
        parts.key += "(" + joined + ")";
    }
}

// The parts of a reason "CLASS[tag]: text" or "CLASS[tag](names): text": the class
// with its colon, such as "PROBE:", the key "PROBE[tag]" with the names, and the
// kinds that it names.  Empty parts when the reason does not start with a class of
// kRegionClasses, a valid tag in brackets, the names if it has some, a colon and a
// space (the tags, the named kinds).
ReasonParts parts_of_reason(const std::string& reason) {
    for (const char* reason_class : kRegionClasses) {
        std::string name(reason_class, std::strlen(reason_class) - 1);
        if (!has_prefix(reason, name + "[")) {
            continue;
        }
        std::size_t const close = reason.find(']', name.size() + 1);
        if (close == std::string::npos) {
            return ReasonParts{};
        }
        std::string tag = reason.substr(name.size() + 1, close - name.size() - 1);
        if (!is_tag(tag)) {
            return ReasonParts{};
        }
        ReasonParts parts;
        parts.reason_class = reason_class;
        parts.tag_key = name + "[" + tag + "]";
        parts.key = parts.tag_key;
        parts.size = close + 1;
        if (parts.size < reason.size() && reason[parts.size] == '(') {
            std::size_t const end = reason.find(')', parts.size);
            if (end == std::string::npos) {
                return ReasonParts{};
            }
            read_names(reason.substr(parts.size + 1, end - parts.size - 1), parts);
            parts.size = end + 1;
        }
        return reason.compare(parts.size, 2, ": ") == 0 ? parts : ReasonParts{};
    }
    return ReasonParts{};
}

// The class of reason with its colon, such as "PROBE:", or an empty text
// (parts_of_reason()).
std::string class_of_reason(const std::string& reason) { return parts_of_reason(reason).reason_class; }

// True when reason starts with its class and its tag, and holds a letter or a
// digit after them.  A class and a tag with no word after them give no reason.
bool is_classed_reason(const std::string& reason) {
    ReasonParts parts = parts_of_reason(reason);
    if (parts.key.empty()) {
        return false;
    }
    for (std::size_t index = parts.size + 2; index < reason.size(); ++index) {
        char byte = reason[index];
        if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9')) {
            return true;
        }
    }
    return false;
}

// The region row of the class of reason, or null when the rule table has no
// row of the class.  Complexity: O(region rows).
const RegionPlaceRow* place_row_of(const std::string& reason) {
    std::string reason_class = class_of_reason(reason);
    for (const RegionPlaceRow& row : state.table.region_places) {
        if (row.region_class == reason_class) {
            return &row;
        }
    }
    return nullptr;
}

// True when the region row of the class of reason holds the file relative, or
// the table has no row of the class (the places).  Complexity: O(paths of the
// row).
bool is_permitted_place(const std::string& reason, const std::string& relative) {
    const RegionPlaceRow* row = place_row_of(reason);
    if (row == nullptr) {
        return true;
    }
    for (const std::string& row_path : row->paths) {
        if (row_holds(row_path, relative)) {
            return true;
        }
    }
    return false;
}

// The paths of the region row of the class of reason, with a space between
// two paths, for the error of a region outside its places.
std::string place_list_of(const std::string& reason) {
    std::string list;
    if (const RegionPlaceRow* row = place_row_of(reason); row != nullptr) {
        for (const std::string& row_path : row->paths) {
            list += (list.empty() ? "" : " ") + row_path;
        }
    }
    return list;
}

void handle_begin_pragma(cpp_reader*) {
    tree value = NULL_TREE;
    location_t open_location = UNKNOWN_LOCATION;
    location_t token_location = UNKNOWN_LOCATION;
    bool has_reason = false;
    std::string reason;
    if (pragma_lex(&value, &open_location) == CPP_OPEN_PAREN) {
        cpp_ttype token = pragma_lex(&value, &token_location);
        if (token == CPP_STRING && value != NULL_TREE && TREE_CODE(value) == STRING_CST
            && TREE_STRING_LENGTH(value) > 1) {
            reason.assign(TREE_STRING_POINTER(value), static_cast<std::size_t>(TREE_STRING_LENGTH(value) - 1));
            has_reason = pragma_lex(&value, &token_location) == CPP_CLOSE_PAREN
                      && pragma_lex(&value, &token_location) == CPP_EOF;
        }
    }
    location_t location = open_location != UNKNOWN_LOCATION ? open_location : input_location;
    if (!has_reason) {
        error_at(location,
                 "%qs takes one string that gives the reason: write "
                 "%<CRUCIBLE_I_KNOW_WHAT_IM_DOING(\"CLASS[tag]: reason\")%>",
                 kBeginMacro);
        return;
    }
    // A pragma of a file outside the source root and the build directory
    // opens no region.  A pragma of a generated file opens one, because the
    // contract rule applies there.
    location_t expansion = UNKNOWN_LOCATION;
    Place place = region_place(location, kBeginMacro, kBeginPragma, expansion);
    if (place.file == nullptr) {
        return;
    }
    if (!is_plain_region_call(expansion, reason)) {
        error_at(expansion,
                 "write the reason of a region as one plain string literal in the call: "
                 "%<CRUCIBLE_I_KNOW_WHAT_IM_DOING(\"CLASS[tag]: reason\")%>.  A search of the source finds a region "
                 "by this reason, and the reason is %qs",
                 reason.c_str());
        return;
    }
    if (!is_classed_reason(reason)) {
        error_at(location,
                 "the reason of a region starts with its class and its tag, such as %<PROBE[moved-handle-use]: %>, "
                 "and words after them give the reason.  The names of kinds stand between the tag and the colon "
                 "with no space, such as %<PROBE[moved-handle-use](moved-use): %>.  The class is ABI, C-HEADER, "
                 "PROBE, ORACLE or MEASURE.  The tag is words of lowercase letters and digits joined by hyphens, "
                 "in at most 32 bytes, and it names the region in the ledger, as misc/GUIDE.md section XXII "
                 "says.  The reason is %qs",
                 reason.c_str());
        return;
    }
    // Three errors that keep the region, so that its end macro closes it.
    ReasonParts parts = parts_of_reason(reason);
    if (!parts.wrong_name.empty()) {
        std::string const names = name_list_of(parts.reason_class);
        error_at(expansion,
                 "the region names %s, and each name in the parentheses is a kind that a region covers only by name, "
                 "one time.  A region covers a raw type and a raw call with no name.  The names for this class are: %s",
                 parts.wrong_name.c_str(), names.c_str());
    }
    if (reason[parts.size + 2] == '(') {
        error_at(expansion,
                 "the reason of the region %qs starts with a parenthesis, and names after the colon name no kind.  "
                 "Write the names between the tag and the colon with no space, such as "
                 "%<PROBE[moved-handle-use](moved-use): %>, and start the reason with a word",
                 parts.key.c_str());
    }
    if (!is_alone_on_line(expansion, std::string(kBeginMacro) + "(\"" + reason + "\")")) {
        error_at(expansion,
                 "write %qs alone on its line: the region holds each line from its begin to its end, so code on the "
                 "line of the macro is inside the region",
                 kBeginMacro);
    }
    if (place.file->language_layer >= 0) {
        error_at(expansion,
                 "a file of the language holds no %qs region: each finding there is an error in each build, and no "
                 "region opts it out (misc/GUIDE.md section XXII)",
                 kBeginMacro);
        return;
    }
    if (!is_permitted_place(reason, place.file->relative)) {
        std::string reason_class = class_of_reason(reason);
        std::string places = place_list_of(reason);
        error_at(expansion,
                 "a %qs region stands only in the places of its region row of the rule table: %s.  Correct the code "
                 "that the finding names in place of a region: a forged specialization, a declaration in a namespace "
                 "of the base or a cast in a region is no fix (misc/GUIDE.md section XXII)",
                 reason_class.c_str(), places.c_str());
        return;
    }
    if (!state.regions.empty() && state.regions.back().end_line == 0) {
        error_at(location, "a %qs region is open at line %d; close it with %qs before you open a new region",
                 kBeginMacro, state.regions.back().begin_line, kEndMacro);
        return;
    }
    Region region;
    region.file = place.file;
    region.begin_line = place.line;
    region.begin = location;
    region.use = expansion;
    region.tag_key = std::move(parts.tag_key);
    region.key = std::move(parts.key);
    region.names = std::move(parts.names);
    region.reason = std::move(reason);
    state.regions.push_back(std::move(region));
}

void handle_end_pragma(cpp_reader*) {
    tree value = NULL_TREE;
    location_t location = UNKNOWN_LOCATION;
    cpp_ttype token = pragma_lex(&value, &location);
    if (location == UNKNOWN_LOCATION) {
        location = input_location;
    }
    if (token != CPP_EOF) {
        error_at(location, "%qs takes no argument", kEndMacro);
        return;
    }
    // A pragma of a file outside the source root closes nothing, as the begin
    // pragma of such a file opens nothing.
    location_t expansion = UNKNOWN_LOCATION;
    Place place = region_place(location, kEndMacro, kEndPragma, expansion);
    if (place.file == nullptr) {
        return;
    }
    // An error that keeps the end, so that it closes its region.
    if (!is_alone_on_line(expansion, kEndMacro)) {
        error_at(expansion,
                 "write %qs alone on its line: the region holds each line from its begin to its end, so code on the "
                 "line of the macro is inside the region",
                 kEndMacro);
    }
    // The begin macro of a file of the language gave the error, and it opened
    // no region.
    if (place.file->language_layer >= 0) {
        return;
    }
    if (state.regions.empty() || state.regions.back().end_line != 0) {
        error_at(location,
                 "%qs has no open region; open one with %<CRUCIBLE_I_KNOW_WHAT_IM_DOING(\"CLASS[tag]: reason\")%>",
                 kEndMacro);
        return;
    }
    Region& region = state.regions.back();
    if (place.file != region.file) {
        error_at(location, "%qs closes a region that another file opened; close each region in the file that opens it",
                 kEndMacro);
        return;
    }
    region.end_line = place.line;
}

void register_pragmas(void*, void*) {
    c_register_pragma("quarantine", kBeginPragma, handle_begin_pragma);
    c_register_pragma("quarantine", kEndPragma, handle_end_pragma);
}

}  // namespace

// The region that holds the line of finding, or null.  Regions do not nest, so
// the first region that holds the line is the one.  Complexity: O(regions).
static const Region* region_of(const Finding& finding) {
    for (const Region& region : state.regions) {
        if (region.file == finding.file && region.begin_line <= finding.line
            && (region.end_line == 0 || finding.line <= region.end_line)) {
            return &region;
        }
    }
    return nullptr;
}

// True when a region covers finding: a region holds the line, the kind has a cover
// other than never, and the region covers the kind by itself, names it, or names no
// kind and can name this one (the named kinds).  Complexity: O(regions).
bool is_opted_out(const Finding& finding) {
    const Region* const region = region_of(finding);
    if (region == nullptr || kind_row(finding.kind).cover == KindCover::never) {
        return false;
    }
    if (!is_named_cover_kind(finding.kind)) {
        return true;
    }
    if (region->names.empty()) {
        return can_name(class_of_reason(region->reason), finding.kind);
    }
    return std::find(region->names.begin(), region->names.end(), finding.kind) != region->names.end();
}

// A note after the error of a finding that stands in a region which can name its
// kind and does not.  It says how a region names a kind, and when a name is right.
void explain_unnamed_cover(const Finding& finding) {
    const Region* const region = region_of(finding);
    if (region == nullptr || !can_name(class_of_reason(region->reason), finding.kind)) {
        return;
    }
    inform(region->use,
           "the region %qs covers raw types and raw calls, and it does not name the kind %qs.  Correct the code "
           "first.  Name the kind after the tag, as in %<CLASS[tag](%s): reason%>, only when the reason can say why "
           "the code is right: for a borrow, who holds the storage and until when",
           region->key.c_str(), kind_name(finding.kind), kind_name(finding.kind));
}

// An error for each region that the unit does not close.
void report_open_regions() {
    for (const Region& region : state.regions) {
        if (region.end_line == 0) {
            error_at(region.begin, "this %qs region has no %qs", kBeginMacro, kEndMacro);
        }
    }
}

// Registers the two pragmas of a region.
void register_regions(const char* plugin_name) {
    register_callback(plugin_name, PLUGIN_PRAGMAS, register_pragmas, nullptr);
}

}  // namespace crucible_plugin

// The reader of the rule table, and of the list of the headers that cannot
// compile alone (the sentinel in plugin.h).  rows.h reads the rows grammar of
// utils/assay/core/rows.py, and this file reads the schema of the rule table
// on those rows, as utils/assay/core/ruletable.py does.  The plant and the
// control directories of the rule quarantine in utils/plants/quarantine/ give
// the two readers the same tables, and each reader must give the same verdict
// at the same line.
//
// Schema
//     The first word of a row is its kind, and the head comment of the table
//     gives the words of each kind.  A row has at most one cell, such as the
//     reason of an admit row or of a home row.  Only a witness row has two
//     cells: its type and its expression.  The rows grammar divides the words
//     only at a space and a tab, and a word or a cell that holds a different
//     white-space character is an error, because a reader that divides at each
//     white-space character would read different words.
//
// Checks of kinds.def
//     The static_assert lines of this file check the rows of kinds.def at
//     compile time.  They stand in this unit and not in plugin.h, so one
//     build of the plugin checks the rows one time and not in each unit: the
//     check of the kind texts compares each pair of rows.

#include "plugin.h"

#include "rows.h"

namespace crucible_plugin {

namespace {

// True when the two texts are the same.  Complexity: O(n) for n characters.
constexpr bool is_same_text(const char* left, const char* right) {
    while (*left != '\0' && *left == *right) {
        ++left;
        ++right;
    }
    return *left == *right;
}

// True when each record of kinds.def has a family rule.  Only report_family
// of plugin.cpp writes a line with no finding, and it gets only the lines of
// the family kinds.  Complexity: O(n) for n rows.
constexpr bool has_family_rule_for_each_record() {
    for (const KindRow& row : kKindRows) {
        bool is_record = row.mode == KindMode::record || row.mode == KindMode::join_record;
        if (is_record && !is_family_rule(row.rule)) {
            return false;
        }
    }
    return true;
}

// True when each row of kinds.def of a family rule that is no error in each
// mode has the key entity.  The ledger of a family rule keys each line on its
// entity.  Complexity: O(n) for n rows.
constexpr bool has_entity_key_for_each_family_kind() {
    for (const KindRow& row : kKindRows) {
        if (row.mode != KindMode::each_mode && is_family_rule(row.rule) && row.key != KindKey::entity) {
            return false;
        }
    }
    return true;
}

// True when no two kind rows of kinds.def have one text.  A line of the report
// names its kind by the rule and the text, and the census of a fixture names
// it by the text alone (assay.loop.fixture.store, the census), so a text of
// two rules counts as a line of one of them.  Complexity: O(n * n) for n
// rows, in the compiler only.
constexpr bool has_one_row_for_each_kind_text() {
    for (const KindRow& row : kKindRows) {
        for (const KindRow& other : kKindRows) {
            if (&row != &other && is_same_text(row.text, other.text)) {
                return false;
            }
        }
    }
    return true;
}

// True when each kind row of kinds.def with the mode by_include has a rule
// that is no family rule.  The module of a family rule judges each line
// against its ledger, so no enforce row changes it.  Complexity: O(n) for n
// rows.
constexpr bool has_plain_rule_for_each_include_kind() {
    for (const KindRow& row : kKindRows) {
        if (row.mode == KindMode::by_include && is_family_rule(row.rule)) {
            return false;
        }
    }
    return true;
}

// True when each kind row of kinds.def with the ledger file has the mode
// by_rule and a counted rule.  Only a counted line reads the count row of its
// key at the compile (counted_key_of of plugin.cpp).  Complexity: O(n) for n
// rows.
constexpr bool has_counted_rule_for_each_file_ledger() {
    for (const KindRow& row : kKindRows) {
        if (row.ledger == KindLedger::file && (row.mode != KindMode::by_rule || !is_counted_line_rule(row.rule))) {
            return false;
        }
    }
    return true;
}

// True when each kind row of kinds.def with an owner value has the mode
// by_rule and a family rule.  The module of the rule judges each use outside
// the sites of an owner row against the ledger of the rule.  Complexity: O(n)
// for n rows.
constexpr bool has_family_rule_for_each_owner_kind() {
    for (const KindRow& row : kKindRows) {
        if (row.owner != KindOwner::no_owner && (row.mode != KindMode::by_rule || !is_family_rule(row.rule))) {
            return false;
        }
    }
    return true;
}

// True when each rule row of kinds.def with the lines counted has the way
// family.  Only report_family of plugin.cpp refuses a counted line at the
// compile, and it gets only the lines of the family kinds.  Complexity: O(n)
// for n rules.
constexpr bool has_family_way_for_each_counted_rule() {
    for (const RuleRow& row : kRuleRows) {
        if (row.lines == RuleLines::counted && row.way != RuleWay::family) {
            return false;
        }
    }
    return true;
}

// True when no two rule rows of kinds.def have one text.  A line of the
// report, the registry and a ledger name a rule by its text.  Complexity:
// O(n * n) for n rules, in the compiler only.
constexpr bool has_one_rule_row_for_each_text() {
    for (const RuleRow& row : kRuleRows) {
        for (const RuleRow& other : kRuleRows) {
            if (&row != &other && is_same_text(row.text, other.text)) {
                return false;
            }
        }
    }
    return true;
}

static_assert(has_family_rule_for_each_record(),
              "a row of kinds.def has the mode record or join_record and a rule that is no family rule: give the "
              "kind a family rule, or give its rule row the way family");
static_assert(has_entity_key_for_each_family_kind(),
              "a row of kinds.def of a family rule has the key place: the ledger of a family rule keys each line on "
              "its entity, so give the row the key entity");
static_assert(has_one_row_for_each_kind_text(),
              "two kind rows of kinds.def have one text: the census of a fixture names a kind by its text alone, so "
              "give one of the rows a different text");
static_assert(has_family_way_for_each_counted_rule(),
              "a rule row of kinds.def has the lines counted and the way plain: only the module of a family rule "
              "judges a counted line, so give the rule the way family or the lines uncounted");
static_assert(has_one_rule_row_for_each_text(),
              "two rule rows of kinds.def have one text: a line of the report names its rule by the text, so give "
              "one of the rules a different text");
static_assert(has_plain_rule_for_each_include_kind(),
              "a kind row of kinds.def has the mode by_include and a family rule: no enforce row changes a line of "
              "a family rule, so give the kind the mode by_rule or a plain rule");
static_assert(has_counted_rule_for_each_file_ledger(),
              "a kind row of kinds.def has the ledger file, and it is no kind of the mode by_rule of a counted rule: "
              "only a counted line reads the count row of its file, so give the kind the ledger directory");
static_assert(has_family_rule_for_each_owner_kind(),
              "a kind row of kinds.def has an owner value, and it is no kind of the mode by_rule of a family rule: "
              "the ledger of the rule judges each use outside the sites of an owner row, so give the kind the owner "
              "value no_owner");

// The code point of the first white-space character of text that is not a
// space or a tab, or -1 when text holds no such character.  The characters are
// the characters of Python str.isspace(): the ASCII control characters 0x0B to
// 0x0D and 0x1C to 0x1F, and the UTF-8 encodings of U+0085, U+00A0, U+1680,
// U+2000 to U+200A, U+2028, U+2029, U+202F, U+205F and U+3000.  A lead byte of
// UTF-8 is never a continuation byte, so a byte sequence below names its code
// point only.  Complexity: linear in the length of text.
long white_space_code(const std::string& text) {
    auto byte_at = [&text](std::size_t index) -> unsigned {
        return index < text.size() ? static_cast<unsigned char>(text[index]) : 0U;
    };
    for (std::size_t index = 0; index < text.size(); ++index) {
        unsigned lead = byte_at(index);
        unsigned second = byte_at(index + 1);
        unsigned third = byte_at(index + 2);
        if ((lead >= 0x0BU && lead <= 0x0DU) || (lead >= 0x1CU && lead <= 0x1FU)) {
            return static_cast<long>(lead);
        }
        if (lead == 0xC2U && (second == 0x85U || second == 0xA0U)) {
            return static_cast<long>(second);
        }
        if (lead == 0xE1U && second == 0x9AU && third == 0x80U) {
            return 0x1680L;
        }
        bool is_general_space =
            (third >= 0x80U && third <= 0x8AU) || third == 0xA8U || third == 0xA9U || third == 0xAFU;
        if (lead == 0xE2U && second == 0x80U && is_general_space) {
            return 0x2000L + static_cast<long>(third - 0x80U);
        }
        if (lead == 0xE2U && second == 0x81U && third == 0x9FU) {
            return 0x205FL;
        }
        if (lead == 0xE3U && second == 0x80U && third == 0x80U) {
            return 0x3000L;
        }
    }
    return -1;
}

// The error of a row that holds the white-space character code.
// ruletable.white_space_message() gives the same text.
std::string white_space_message(long code) {
    std::string hex;  // at least four upper-case digits, as the format U+%04X gives
    for (long rest = code; rest > 0 || hex.size() < 4; rest >>= 4) {
        hex.insert(hex.begin(), "0123456789ABCDEF"[rest & 0xF]);
    }
    return "the row holds the white-space character U+" + hex + ".  Only a space and a tab divide the words of a row";
}

// The first white-space character of the words and the cell of ROW that is not
// a space or a tab, or -1.  The words and the cells are in the order of the
// line, so the answer is the first such character of the line.
long white_space_code_of(const crucible_rows::Row& row) {
    for (const std::string& word : row.words) {
        if (long code = white_space_code(word); code >= 0) {
            return code;
        }
    }
    for (const std::string& cell : row.cells) {
        if (long code = white_space_code(cell); code >= 0) {
            return code;
        }
    }
    return -1;
}

bool is_plain_path(const std::string& path) {
    if (path.empty() || path.front() == '/') {
        return false;
    }
    std::size_t start = 0;
    std::size_t length = path.back() == '/' ? path.size() - 1 : path.size();
    while (start <= length) {
        std::size_t end = path.find('/', start);
        if (end == std::string::npos || end > length) {
            end = length;
        }
        std::string part = path.substr(start, end - start);
        if (part.empty() || part == "." || part == "..") {
            return false;
        }
        start = end + 1;
    }
    return true;
}

bool is_header(const std::string& text) { return text.size() >= 3 && text.front() == '<' && text.back() == '>'; }

bool is_digits(const std::string& text) {
    if (text.empty()) {
        return false;
    }
    for (char character : text) {
        if (character < '0' || character > '9') {
            return false;
        }
    }
    return true;
}

// The largest number of a rank, an arity or a position.  ruletable.MAX_NUMBER
// gives the same value.
constexpr int kMaxNumber = INT_MAX;

// Reads the number text, a run of digits (is_digits), into value.  Returns
// false when the value is more than kMaxNumber.  crucible_rows::number checks
// each step before it adds a digit, so no step overflows.
bool number_value(const std::string& text, int& value) {
    std::uint64_t read = 0;
    if (!crucible_rows::number(text, static_cast<std::uint64_t>(kMaxNumber), read)) {
        return false;
    }
    value = static_cast<int>(read);
    return true;
}

// The error of a number that is more than kMaxNumber.  ruletable.number_value()
// gives the same text.
std::string number_message(const std::string& text) {
    return "the number " + text + " is more than " + std::to_string(kMaxNumber)
         + ", the largest number of a rank, an arity or a position";
}

// The errors of an allow row and of an enforce row that do not obey the
// format of their words.  ruletable.ALLOW_FORMAT and ruletable.ENFORCE_FORMAT
// give the same texts.
constexpr const char* kAllowFormat =
    "an allow row is 'allow LAYER HEADER [until FAMILY]', with a HEADER in angle brackets";
constexpr const char* kEnforceFormat =
    "an enforce row is 'enforce PATH MODE [include]', and MODE is report or error.  The word include limits the mode "
    "to the include kinds";

// The errors of a host row and of a kernel row that do not obey the format of
// their words.  ruletable.HOST_FORMAT and ruletable.KERNEL_FORMAT give the
// same texts.
constexpr const char* kHostFormat =
    "a host row is 'host PATH... | REASON', with each PATH of a host build tool that links a foreign API, and the "
    "reason is necessary";
constexpr const char* kKernelFormat =
    "a kernel row is 'kernel PATH... | REASON', with each PATH of kernel C that a different compiler compiles, and "
    "the reason is necessary";

// The error of a region row that does not obey the format of its words.
// ruletable.REGION_FORMAT gives the same text.
constexpr const char* kRegionFormat =
    "a region row is 'region CLASS PATH... | REASON', with a CLASS of an opt-out region (ABI:, C-HEADER:, PROBE:, "
    "ORACLE: or MEASURE:) and each PATH relative to the source root, and the reason is necessary";

// True when word is a class of an opt-out region, with its colon.
bool is_region_class(const std::string& word) {
    for (const char* region_class : kRegionClasses) {
        if (word == region_class) {
            return true;
        }
    }
    return false;
}

// The error of an admit row that does not obey the format of its words.
constexpr const char* kAdmitFormat =
    "an admit row is 'admit ENTRY [RESTRICTION...] | REASON'.  The restrictions are 'until FAMILY', 'arity N', "
    "'parameters', 'plain-result' and 'consteval-only' of a name, 'concepts' of a header, 'unless MACRO' and "
    "'in PATH...', each one time, and the reason is necessary";

bool is_identifier(const std::string& text) {
    if (text.empty() || (text[0] >= '0' && text[0] <= '9')) {
        return false;
    }
    for (char character : text) {
        bool is_word = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
                    || (character >= '0' && character <= '9') || character == '_';
        if (!is_word) {
            return false;
        }
    }
    return true;
}

// The words of one admit row after the row kind: entry, then each restriction
// one time at most, in any order, and `in PATH...` last.  Returns the error of
// the row when a restriction is unknown, repeated, malformed or does not fit
// the entry, and an empty text when the row obeys the format.
std::string parse_admit(const std::vector<std::string>& args, AdmitRow& row) {
    row.entry = args[0];
    row.is_header = is_header(args[0]);
    if (row.is_header) {
        row.entry = args[0].substr(1, args[0].size() - 2);
    } else if (!args[0].empty() && args[0][0] == '<') {
        return kAdmitFormat;
    }
    std::vector<std::string> seen;
    std::size_t index = 1;
    while (index < args.size()) {
        const std::string& word = args[index];
        for (const std::string& known : seen) {
            if (known == word) {
                return kAdmitFormat;
            }
        }
        seen.push_back(word);
        std::string value = index + 1 < args.size() ? args[index + 1] : std::string{};
        if (word == "until" && !value.empty()) {
            row.until = value;
            index += 2;
        } else if (word == "plain-result" && !row.is_header) {
            row.is_plain_result = true;
            index += 1;
        } else if (word == "consteval-only" && !row.is_header) {
            row.is_consteval_only = true;
            index += 1;
        } else if (word == "arity" && is_digits(value) && !row.is_header) {
            if (!number_value(value, row.arity)) {
                return number_message(value);
            }
            index += 2;
        } else if (word == "concepts" && row.is_header) {
            row.is_concepts_only = true;
            index += 1;
        } else if (word == "parameters" && !row.is_header) {
            row.is_parameters_only = true;
            index += 1;
        } else if (word == "unless" && is_identifier(value)) {
            row.unless_macro = value;
            index += 2;
        } else if (word == "in" && !value.empty()) {
            for (std::size_t path = index + 1; path < args.size(); ++path) {
                if (!is_plain_path(args[path])) {
                    return kAdmitFormat;
                }
                row.in_paths.push_back(args[path]);
            }
            index = args.size();
        } else {
            return kAdmitFormat;
        }
    }
    if (!row.until.empty()) {
        row.pending_kind = std::string(kPendingKindPrefix) + args[0];
    }
    return {};
}

// True when text is a qualified name: identifiers that "::" divides, with no
// leading "::".
bool is_qualified_name(const std::string& text) {
    std::size_t start = 0;
    while (true) {
        std::size_t end = text.find("::", start);
        if (!is_identifier(text.substr(start, end == std::string::npos ? std::string::npos : end - start))) {
            return false;
        }
        if (end == std::string::npos) {
            return true;
        }
        start = end + 2;
    }
}

// True when text is the path of one file of the source root, not of the build
// directory.
bool is_file_path(const std::string& text) {
    return is_plain_path(text) && text.back() != '/' && !has_prefix(text, kBuildPrefix);
}

// The full name of the class type: the text with each template argument list
// removed.  Returns an empty text when the angle brackets of type do not pair,
// or when the remaining text is not identifiers with "::" between them.
// ruletable.witness_name() gives the same answer.  Complexity: linear in the
// length of type.
std::string witness_name(const std::string& type) {
    std::string kept;
    int depth = 0;
    for (char character : type) {
        if (character == '<') {
            ++depth;
        } else if (character == '>') {
            if (--depth < 0) {
                return {};
            }
        } else if (depth == 0) {
            kept.push_back(character);
        }
    }
    return depth == 0 && is_qualified_name(kept) ? kept : std::string{};
}

// The error of a cite row, a grant row and a witness row that do not obey the
// format of their words.  ruletable.py gives the same texts.
constexpr const char* kCiteFormat =
    "a cite row is 'cite PREDICATE PROCEDURE...', with the qualified name of a predicate class and the name of each "
    "decide procedure that tests it";
constexpr const char* kGrantFormat =
    "a grant row is 'grant FILE ALIAS ENUMERATION [DOOR...]', with the grant file, the qualified names of its alias "
    "and of the enumeration of the system calls, and each door file";
constexpr const char* kWitnessFormat =
    "a witness row is 'witness HEADER REFUSAL | TYPE | EXPRESSION', with the HEADER of the type in angle brackets, a "
    "REFUSAL of private, deleted or no-match, the class TYPE with its template arguments, and the expression of a "
    "forger";

// The error of a home row that does not obey the format of its words.
// ruletable.HOME_FORMAT gives the same text.
constexpr const char* kHomeFormat =
    "a home row is 'home CLASS ENTITY [PATH...] | REASON', and a home-args row is 'home-args CLASS ENTITY [PATH...] "
    "| REASON'.  CLASS is a class of the rule home, ENTITY is a qualified name or one name, and the reason is "
    "necessary";

// The words of one home row or home-args row after the row kind: class, entity
// and the paths.  Returns the error of the row, or an empty text when the row
// obeys the format.
std::string parse_home(const std::vector<std::string>& args, bool is_args, HomeRow& row) {
    if (args.size() < 2) {
        return kHomeFormat;
    }
    bool is_class = false;
    for (HomeClass home_class : kHomeClasses) {
        if (args[0] == home_class_name(home_class)) {
            row.home_class = home_class;
            is_class = true;
        }
    }
    if (!is_class) {
        return "the class " + args[0]
             + " is no class of the rule home; the classes are federation, owner, combine, split and trait";
    }
    row.entity = args[1];
    row.is_args = is_args;
    if (!is_qualified_name(row.entity)) {
        return "the entity " + row.entity + " is not a qualified name: each part is an identifier";
    }
    row.is_one_name = row.entity.find("::") == std::string::npos;
    if (row.is_one_name && is_args) {
        return "a home-args row names a template by its qualified name, and " + row.entity + " is one name";
    }
    for (std::size_t index = 2; index < args.size(); ++index) {
        if (!is_plain_path(args[index]) || has_prefix(args[index], kBuildPrefix)) {
            return "a path of a home row must be relative to the source root, with no '.', '..' or empty "
                   "component, and not in the build directory";
        }
        row.paths.push_back(args[index]);
    }
    return {};
}

// The errors of an owner row and of a syscall row that do not obey the format
// of their words.  ruletable.OWNER_FORMAT and ruletable.SYSCALL_FORMAT give the
// same texts.
constexpr const char* kOwnerFormat =
    "an owner row is 'owner RULE KIND ENTITY [PATH...] [by=FUNCTION] | REASON'.  RULE is a rule of the family owner, "
    "KIND is its kind of a use outside the sites, ENTITY and FUNCTION are qualified names, and the reason is "
    "necessary";
constexpr const char* kSyscallFormat =
    "a syscall row is 'syscall NAME... | REASON', with the name of each function of the C library that issues one "
    "system call, and the reason is necessary";
// The errors of a primitive row and of a deny row.  ruletable.PRIMITIVE_FORMAT
// and ruletable.DENY_FORMAT give the same texts.
constexpr const char* kPrimitiveFormat =
    "a primitive row is 'primitive FUNCTION | REASON', with the qualified name of a raw system call primitive of the "
    "base, and the reason is necessary";
constexpr const char* kDenyFormat =
    "a deny row is 'deny NAME... | REASON', with the name of each system call that the base does not issue raw, and "
    "the reason is necessary";
// The error of a linear-door row.  ruletable.LINEAR_DOOR_FORMAT gives the same
// text.  The text holds no bar, so a cell of a plant manifest can hold it.
constexpr const char* kLinearDoorFormat =
    "a linear-door row has one word after its kind, the qualified name of a function that ends each linear value of "
    "its frame, and a reason";
// The error of a size-door row.  ruletable.SIZE_DOOR_FORMAT gives the same
// text.  The text holds no bar, so a cell of a plant manifest can hold it.
constexpr const char* kSizeDoorFormat =
    "a size-door row has two words after its kind, the qualified name of a function and the POSITION of its size or "
    "index argument in digits, and a reason";

// The kind of a use outside the sites of an owner row of rule, as the row
// spells it, or false when rule has no such kind.  An owner row can name each
// kind with an owner value of kinds.def (is_owner_kind of plugin.h).
// Complexity: O(n) for n kinds.
bool owner_kind_of(Rule rule, const std::string& text, Kind& kind) {
    for (Kind known : kKinds) {
        if (is_owner_kind(known) && rule_of(known) == rule && text == kind_name(known)) {
            kind = known;
            return true;
        }
    }
    return false;
}

// The rules of the family owner as one text, such as "owners and syscalls":
// each rule with an owner kind (is_owner_rule), in the order of its first owner
// kind in the kind rows of kinds.def.  KindTable.owner_rules_text of
// utils/assay/core/kinds.py gives the same text.  Complexity: O(n * r) for n
// kinds and r owner rules.
std::string owner_rules_text() {
    std::vector<Rule> rules;
    for (Kind kind : kKinds) {
        bool is_first = is_owner_kind(kind);
        for (Rule rule : rules) {
            is_first = is_first && rule != rule_of(kind);
        }
        if (is_first) {
            rules.push_back(rule_of(kind));
        }
    }
    std::string text;
    for (std::size_t index = 0; index < rules.size(); ++index) {
        if (index > 0) {
            text += index + 1 == rules.size() ? " and " : ", ";
        }
        text += rule_name(rules[index]);
    }
    return text;
}

// The words of one owner row after the row kind: rule, kind, entity, the paths
// and the field by=function.  Returns the error of the row, or an empty text
// when the row obeys the format.
std::string parse_owner(const std::vector<std::string>& args, OwnerRow& row) {
    if (args.size() < 3) {
        return kOwnerFormat;
    }
    bool is_rule = false;
    for (Rule rule : kRules) {
        if (is_owner_rule(rule) && args[0] == rule_name(rule)) {
            row.rule = rule;
            is_rule = true;
        }
    }
    if (!is_rule) {
        return "the rule " + args[0] + " is no rule of the family owner; the rules are " + owner_rules_text();
    }
    if (!owner_kind_of(row.rule, args[1], row.kind)) {
        return "the kind " + args[1] + " is no kind of a use outside the sites of an owner row of the rule " + args[0];
    }
    row.entity = args[2];
    if (!is_qualified_name(row.entity)) {
        return "the entity " + row.entity + " is not a qualified name: each part is an identifier";
    }
    for (std::size_t index = 3; index < args.size(); ++index) {
        const std::string& word = args[index];
        if (has_prefix(word, "by=")) {
            if (!row.function.empty() || !is_qualified_name(word.substr(3))) {
                return kOwnerFormat;
            }
            row.function = word.substr(3);
            continue;
        }
        if (!is_plain_path(word) || has_prefix(word, kBuildPrefix)) {
            return "a path of an owner row must be relative to the source root, with no '.', '..' or empty "
                   "component, and not in the build directory";
        }
        row.paths.push_back(word);
    }
    return {};
}

// The namespace of a sealed prefix: its path after include/, one name for each
// directory.  Returns an empty list when prefix is no directory under include/
// or a part is no identifier.  ruletable.seal_namespace() gives the same
// answer.
std::vector<std::string> seal_namespace(const std::string& prefix) {
    const std::string include = "include/";
    if (!has_prefix(prefix, include) || prefix.back() != '/' || prefix.size() <= include.size()) {
        return {};
    }
    std::vector<std::string> names;
    std::size_t start = include.size();
    while (start < prefix.size()) {
        std::size_t end = prefix.find('/', start);
        std::string part = prefix.substr(start, end - start);
        if (!is_identifier(part)) {
            return {};
        }
        names.push_back(part);
        start = end + 1;
    }
    return names;
}

// The error of a seal row that does not obey the format of its words.
constexpr const char* kSealFormat =
    "a seal row is 'seal ROOT PREFIX...', with one ROOT file of the source root and each PREFIX a directory under "
    "include/ whose parts are identifiers";

// The bytes of the file at path, or false after an error.  what names the file
// in the error, such as "the rule table".
bool read_bytes(const std::string& path, const char* what, std::string& text) {
    FILE* stream = fopen(path.c_str(), "rb");
    if (stream == nullptr) {
        error("quarantine: cannot read %s %s: %m", what, path.c_str());
        return false;
    }
    char chunk[4096];
    for (std::size_t count = 0; (count = fread(chunk, 1, sizeof chunk, stream)) > 0;) {
        text.append(chunk, count);
    }
    bool is_read = ferror(stream) == 0;
    fclose(stream);
    if (!is_read) {
        error("quarantine: cannot read %s %s", what, path.c_str());
    }
    return is_read;
}

// The error of a row of the list of the headers that cannot compile alone that
// does not obey its format.
constexpr const char* kNotStandaloneFormat =
    "a row of the list of the headers that cannot compile alone is 'HEADER | REASON', with one HEADER relative to "
    "include/ and a reason";

}  // namespace

// Reads the rule table at path into state.table.  The schema and each check
// are those of utils/assay/core/ruletable.py.  Returns false after an error.
// Complexity: O(rows * rows of the same kind), for the checks of a second row.
bool load_rule_table(const std::string& path) {
    std::string text;
    if (!read_bytes(path, "the rule table", text)) {
        return false;
    }
    crucible_rows::Rows rows = crucible_rows::parse(text);
    if (!rows.is_valid()) {
        error("quarantine: %s:%d: %s", path.c_str(), rows.problem_line, rows.problem.c_str());
        return false;
    }
    RuleTable table;
    std::vector<std::pair<std::string, std::string>> class_paths;  // a path of a layer or quarantine row, and its row
    std::vector<std::pair<std::string, int>> allow_layers;  // the layer name of each allow row, and its line
    std::vector<AllowRow> allow_rows;  // each allow row, with no layer index until the layers are known
    std::vector<std::pair<std::string, int>> in_path_lines;  // each path after `in`, and its line
    std::vector<std::pair<std::string, int>> language_layers;  // the layer name of each language row, and its line
    std::vector<std::pair<std::string, int>> language_path_lines;  // each path of a language row, and its line
    std::vector<std::pair<std::string, int>> exempt_path_lines;  // each path of a host or a kernel row, and its line
    // The entry of each admit row as the table spells it, the root of each
    // seal row and the header of each heavy and light row, and the line of each.
    crucible_rows::KeyLines admit_lines;
    crucible_rows::KeyLines seal_lines;
    crucible_rows::KeyLines cost_lines;
    crucible_rows::KeyLines cite_lines;
    crucible_rows::KeyLines grant_lines;
    // The entity of each home row and home-args row, and its line.
    crucible_rows::KeyLines home_lines;
    crucible_rows::KeyLines witness_lines;  // the class name of each witness row, and its line
    crucible_rows::KeyLines owner_lines;  // the rule and the entity of each owner row, and its line
    crucible_rows::KeyLines syscall_lines;  // each name of a syscall row, and its line
    crucible_rows::KeyLines primitive_lines;  // the function of each primitive row, and its line
    crucible_rows::KeyLines deny_lines;  // each name of a deny row, and its line
    crucible_rows::KeyLines linear_door_lines;  // the function of each linear-door row, and its line
    crucible_rows::KeyLines size_door_lines;  // the function of each size-door row, and its line
    crucible_rows::KeyLines region_lines;  // the class of each region row, and its line
    bool is_valid = true;
    int line_number = 0;
    auto refuse = [&](const std::string& message) {
        error("quarantine: %s:%d: %s", path.c_str(), line_number, message.c_str());
        is_valid = false;
    };
    auto add_class_path = [&](const std::string& class_path, const std::string& row) {
        for (const auto& [known, known_row] : class_paths) {
            if (known == class_path) {
                error("quarantine: %s:%d: the path %s is also in %s", path.c_str(), line_number, class_path.c_str(),
                      known_row.c_str());
                is_valid = false;
                return;
            }
        }
        class_paths.emplace_back(class_path, row);
    };
    for (const crucible_rows::Row& row : rows.rows) {
        line_number = row.line;
        long white_space = white_space_code_of(row);
        if (white_space >= 0) {
            refuse(white_space_message(white_space));
            continue;
        }
        if (row.cells.size() > 1 && row.words[0] != "witness") {
            refuse("a row has at most one cell: the reason of an admit row, a home row, an owner row or a syscall row, "
                   "or the measure of a heavy or a light row.  Only a witness row has two cells");
            continue;
        }
        const std::string& kind = row.words[0];
        std::vector<std::string> args(row.words.begin() + 1, row.words.end());
        std::string reason = row.cells.empty() ? std::string{} : row.cells[0];
        if (kind == "layer") {
            if (args.size() < 3 || !is_digits(args[1])) {
                refuse("a layer row is 'layer NAME RANK PATH...', with a RANK of digits");
                continue;
            }
            LayerRow layer;
            layer.name = args[0];
            if (!number_value(args[1], layer.rank)) {
                refuse(number_message(args[1]));
                continue;
            }
            for (const LayerRow& known : table.layers) {
                if (known.name == layer.name) {
                    refuse("the layer has a second row");
                } else if (known.rank == layer.rank) {
                    refuse("the rank belongs to a second layer");
                }
            }
            for (std::size_t index = 2; index < args.size(); ++index) {
                if (!is_plain_path(args[index])) {
                    refuse("a path must be relative to the source root, with no '.', '..' or empty component");
                    continue;
                }
                if (has_prefix(args[index], kBuildPrefix)) {
                    refuse("a layer row holds no path of the build directory, because the build writes no base file");
                    continue;
                }
                add_class_path(args[index], "the layer " + layer.name);
                layer.paths.push_back(args[index]);
            }
            table.layers.push_back(std::move(layer));
        } else if (kind == "allow") {
            bool has_until = args.size() == 4 && args[2] == "until";
            if ((args.size() != 2 && !has_until) || !is_header(args[1])) {
                refuse(kAllowFormat);
                continue;
            }
            allow_layers.emplace_back(args[0], line_number);
            AllowRow allow;
            allow.header = args[1].substr(1, args[1].size() - 2);
            if (has_until) {
                allow.pending.entry = allow.header;
                allow.pending.is_header = true;
                allow.pending.until = args[3];
                allow.pending.pending_kind = std::string(kPendingKindPrefix) + args[1];
            }
            allow_rows.push_back(std::move(allow));
        } else if (kind == "door") {
            if (args.size() != 2 || !is_header(args[0]) || !is_plain_path(args[1]) || args[1].back() == '/'
                || has_prefix(args[1], kBuildPrefix)) {
                refuse("a door row is 'door HEADER OWNER', with a HEADER in angle brackets and one OWNER file of the "
                       "source root");
                continue;
            }
            DoorRow door{args[0].substr(1, args[0].size() - 2), args[1]};
            for (const DoorRow& known : table.doors) {
                if (known.header == door.header) {
                    refuse("the header has a second door");
                }
            }
            table.doors.push_back(std::move(door));
        } else if (kind == "admit") {
            AdmitRow admit;
            std::string problem = args.empty() || reason.empty() ? std::string(kAdmitFormat) : parse_admit(args, admit);
            if (!problem.empty()) {
                refuse(problem);
                continue;
            }
            // The plugin keeps the first row of an entry (plugin_init), so a
            // second row would make the order of the rows decide the findings.
            if (int first_line = admit_lines.add(args[0], line_number); first_line > 0) {
                refuse("the entry " + args[0] + " has a second admit row, and its first admit row is on line "
                       + std::to_string(first_line));
                continue;
            }
            for (const std::string& in_path : admit.in_paths) {
                in_path_lines.emplace_back(in_path, line_number);
            }
            table.admits.push_back(std::move(admit));
        } else if (kind == "quarantine") {
            if (args.size() != 1 || !is_plain_path(args[0])) {
                refuse("a quarantine row is 'quarantine PATH', with a PATH relative to the source root");
                continue;
            }
            add_class_path(args[0], "a quarantine row");
            table.quarantines.push_back(args[0]);
        } else if (kind == "host" || kind == "kernel") {
            bool is_valid_row = !args.empty() && !reason.empty();
            for (const std::string& exempt_path : args) {
                is_valid_row = is_valid_row && is_plain_path(exempt_path) && !has_prefix(exempt_path, kBuildPrefix);
            }
            if (!is_valid_row) {
                refuse(kind == "host" ? kHostFormat : kKernelFormat);
                continue;
            }
            ExemptRow exempt{kind, {}};
            for (const std::string& exempt_path : args) {
                add_class_path(exempt_path, "a " + kind + " row");
                exempt_path_lines.emplace_back(exempt_path, line_number);
                exempt.paths.push_back(exempt_path);
            }
            table.exempts.push_back(std::move(exempt));
        } else if (kind == "enforce") {
            bool has_scope = args.size() == 3 && args[2] == "include";
            if ((args.size() != 2 && !has_scope) || (args[1] != "report" && args[1] != "error")
                || !is_plain_path(args[0])) {
                refuse(kEnforceFormat);
                continue;
            }
            for (const EnforceRow& known : table.enforces) {
                if (known.path == args[0] && known.is_include_scope == has_scope) {
                    refuse("the path has a second enforce row of the same scope");
                }
            }
            table.enforces.push_back(EnforceRow{args[0], args[1] == "error", has_scope});
        } else if (kind == "language") {
            if (args.size() < 2) {
                refuse("a language row is 'language LAYER PATH...'");
                continue;
            }
            LanguageRow language;
            for (std::size_t index = 1; index < args.size(); ++index) {
                if (!is_plain_path(args[index])) {
                    refuse("a path must be relative to the source root, with no '.', '..' or empty component");
                    continue;
                }
                for (const auto& [known, known_line] : language_path_lines) {
                    if (known == args[index]) {
                        refuse("the path has a second language row");
                    }
                }
                language_path_lines.emplace_back(args[index], line_number);
                language.paths.push_back(args[index]);
            }
            language_layers.emplace_back(args[0], line_number);
            table.languages.push_back(std::move(language));
        } else if (kind == "seal") {
            if (args.size() < 2 || !is_plain_path(args[0]) || args[0].back() == '/' || has_prefix(args[0], kBuildPrefix)
                || !reason.empty()) {
                refuse(kSealFormat);
                continue;
            }
            SealRow seal;
            seal.root = args[0];
            bool is_valid_row = true;
            for (std::size_t index = 1; index < args.size() && is_valid_row; ++index) {
                std::vector<std::string> names = is_plain_path(args[index]) ? seal_namespace(args[index])
                                                                            : std::vector<std::string>{};
                is_valid_row = !names.empty();
                seal.prefixes.push_back(args[index]);
                seal.namespaces.push_back(std::move(names));
            }
            if (!is_valid_row) {
                refuse(kSealFormat);
                continue;
            }
            if (int first_line = seal_lines.add(seal.root, line_number); first_line > 0) {
                refuse("the root " + seal.root + " has a second seal row, and its first seal row is on line "
                       + std::to_string(first_line));
                continue;
            }
            table.seals.push_back(std::move(seal));
        } else if (kind == "heavy" || kind == "light") {
            if (args.size() != 1 || !is_header(args[0])) {
                refuse("a " + kind + " row is '" + kind + " HEADER [| MEASURE]', with a HEADER in angle brackets");
                continue;
            }
            if (int first_line = cost_lines.add(args[0], line_number); first_line > 0) {
                refuse("the header " + args[0] + " has a second heavy or light row, and its first row is on line "
                       + std::to_string(first_line));
                continue;
            }
            table.header_costs.emplace(args[0].substr(1, args[0].size() - 2),
                                       kind == "heavy" ? HeaderCost::heavy : HeaderCost::light);
        } else if (kind == "cite") {
            bool is_valid_row = args.size() >= 2 && reason.empty() && is_qualified_name(args[0]);
            for (std::size_t index = 1; index < args.size() && is_valid_row; ++index) {
                is_valid_row = is_identifier(args[index]);
            }
            if (!is_valid_row) {
                refuse(kCiteFormat);
                continue;
            }
            if (int first_line = cite_lines.add(args[0], line_number); first_line > 0) {
                refuse("the predicate " + args[0] + " has a second cite row, and its first cite row is on line "
                       + std::to_string(first_line));
                continue;
            }
            table.cites.push_back(CiteRow{args[0], std::vector<std::string>(args.begin() + 1, args.end())});
        } else if (kind == "grant") {
            bool is_valid_row = args.size() >= 3 && reason.empty() && is_file_path(args[0])
                             && is_qualified_name(args[1]) && is_qualified_name(args[2]);
            for (std::size_t index = 3; index < args.size() && is_valid_row; ++index) {
                is_valid_row = is_file_path(args[index]);
            }
            if (!is_valid_row) {
                refuse(kGrantFormat);
                continue;
            }
            if (int first_line = grant_lines.add(args[0], line_number); first_line > 0) {
                refuse("the file " + args[0] + " has a second grant row, and its first grant row is on line "
                       + std::to_string(first_line));
                continue;
            }
            table.grants.push_back(
                GrantRow{args[0], args[1], args[2], std::vector<std::string>(args.begin() + 3, args.end())});
        } else if (kind == "witness") {
            std::string name = row.cells.size() == 2 ? witness_name(row.cells[0]) : std::string{};
            bool is_valid_row = args.size() == 2 && is_header(args[0])
                             && is_file_path(args[0].substr(1, args[0].size() - 2))
                             && (args[1] == "private" || args[1] == "deleted" || args[1] == "no-match") && !name.empty()
                             && !row.cells[1].empty();
            if (!is_valid_row) {
                refuse(kWitnessFormat);
                continue;
            }
            if (int first_line = witness_lines.add(name, line_number); first_line > 0) {
                refuse("the class " + name + " has a second witness row, and its first witness row is on line "
                       + std::to_string(first_line));
                continue;
            }
            table.witnesses.push_back(
                WitnessRow{args[0].substr(1, args[0].size() - 2), args[1], row.cells[0], std::move(name)});
        } else if (kind == "home" || kind == "home-args") {
            HomeRow home;
            std::string problem = reason.empty() ? std::string(kHomeFormat) : parse_home(args, kind == "home-args", home);
            if (!problem.empty()) {
                refuse(problem);
                continue;
            }
            // One row gives the home of an entity.  With a second row, the
            // sequence of the rows can change the findings.
            if (int first_line = home_lines.add(home.entity, line_number); first_line > 0) {
                refuse("the entity " + home.entity + " has a second home row, and its first home row is on line "
                       + std::to_string(first_line));
                continue;
            }
            home.line = line_number;
            table.homes.push_back(std::move(home));
        } else if (kind == "owner") {
            OwnerRow owner;
            std::string problem = reason.empty() ? std::string(kOwnerFormat) : parse_owner(args, owner);
            if (!problem.empty()) {
                refuse(problem);
                continue;
            }
            // One row gives the sites of an entity in a rule.  With a second
            // row, the sequence of the rows can change the findings.
            std::string key = args[0] + " " + owner.entity;
            if (int first_line = owner_lines.add(key, line_number); first_line > 0) {
                refuse("the entity " + owner.entity + " has a second owner row of the rule " + args[0]
                       + ", and its first owner row is on line " + std::to_string(first_line));
                continue;
            }
            owner.line = line_number;
            table.owners.push_back(std::move(owner));
        } else if (kind == "syscall") {
            bool is_valid_row = !args.empty() && !reason.empty();
            for (const std::string& name : args) {
                is_valid_row = is_valid_row && is_identifier(name);
            }
            if (!is_valid_row) {
                refuse(kSyscallFormat);
                continue;
            }
            for (const std::string& name : args) {
                if (int first_line = syscall_lines.add(name, line_number); first_line > 0) {
                    refuse("the system call " + name + " has a second syscall row, and its first syscall row is on line "
                           + std::to_string(first_line));
                    is_valid_row = false;
                    break;
                }
            }
            if (is_valid_row) {
                table.syscalls.insert(table.syscalls.end(), args.begin(), args.end());
            }
        } else if (kind == "primitive") {
            if (args.size() != 1 || reason.empty() || !is_qualified_name(args[0])) {
                refuse(kPrimitiveFormat);
                continue;
            }
            if (int first_line = primitive_lines.add(args[0], line_number); first_line > 0) {
                refuse("the function " + args[0] + " has a second primitive row, and its first primitive row is on line "
                       + std::to_string(first_line));
                continue;
            }
            table.primitives.push_back(args[0]);
        } else if (kind == "deny") {
            bool is_valid_row = !args.empty() && !reason.empty();
            for (const std::string& name : args) {
                is_valid_row = is_valid_row && is_identifier(name);
            }
            if (!is_valid_row) {
                refuse(kDenyFormat);
                continue;
            }
            for (const std::string& name : args) {
                if (int first_line = deny_lines.add(name, line_number); first_line > 0) {
                    refuse("the system call " + name + " has a second deny row, and its first deny row is on line "
                           + std::to_string(first_line));
                    is_valid_row = false;
                    break;
                }
            }
            if (is_valid_row) {
                table.denied_syscalls.insert(table.denied_syscalls.end(), args.begin(), args.end());
            }
        } else if (kind == "linear-door") {
            if (args.size() != 1 || reason.empty() || !is_qualified_name(args[0])) {
                refuse(kLinearDoorFormat);
                continue;
            }
            // One row names a door.  A second row would name it again.
            if (int first_line = linear_door_lines.add(args[0], line_number); first_line > 0) {
                refuse("the function " + args[0] + " has a second linear-door row, and its first linear-door row is on "
                       "line " + std::to_string(first_line));
                continue;
            }
            table.linear_doors.push_back(LinearDoorRow{args[0], line_number});
        } else if (kind == "size-door") {
            if (args.size() != 2 || reason.empty() || !is_qualified_name(args[0]) || !is_digits(args[1])) {
                refuse(kSizeDoorFormat);
                continue;
            }
            SizeDoorRow row{args[0], 0, line_number};
            if (!number_value(args[1], row.position)) {
                refuse(number_message(args[1]));
                continue;
            }
            // One row names a door.  A second row would give it a second
            // position.
            if (int first_line = size_door_lines.add(args[0], line_number); first_line > 0) {
                refuse("the function " + args[0]
                       + " has a second size-door row, and its first size-door row is on line "
                       + std::to_string(first_line));
                continue;
            }
            table.size_doors.push_back(std::move(row));
        } else if (kind == "region") {
            bool is_valid_row = args.size() >= 2 && !reason.empty() && is_region_class(args[0]);
            for (std::size_t index = 1; index < args.size(); ++index) {
                is_valid_row = is_valid_row && is_plain_path(args[index]);
            }
            if (!is_valid_row) {
                refuse(kRegionFormat);
                continue;
            }
            // One row gives the places of a class.  A second row would make
            // the order of the rows decide the places.
            if (int first_line = region_lines.add(args[0], line_number); first_line > 0) {
                refuse("the class " + args[0] + " has a second region row, and its first region row is on line "
                       + std::to_string(first_line));
                continue;
            }
            table.region_places.push_back(RegionPlaceRow{args[0], {args.begin() + 1, args.end()}});
        } else {
            refuse(
                "the row kind is unknown; the kinds are layer, allow, door, admit, quarantine, host, kernel, enforce, "
                "language, seal, heavy, light, cite, grant, home, home-args, witness, owner, syscall, primitive, "
                "deny, linear-door, size-door and region");
        }
    }
    for (std::size_t index = 0; index < allow_layers.size(); ++index) {
        int layer = -1;
        for (std::size_t known = 0; known < table.layers.size(); ++known) {
            if (table.layers[known].name == allow_layers[index].first) {
                layer = static_cast<int>(known);
            }
        }
        if (layer < 0) {
            error("quarantine: %s:%d: the allow row names the layer %s, and no layer row gives it", path.c_str(),
                  allow_layers[index].second, allow_layers[index].first.c_str());
            is_valid = false;
            continue;
        }
        AllowRow allow = allow_rows[index];
        allow.layer = layer;
        table.allows.push_back(std::move(allow));
    }
    for (std::size_t index = 0; index < language_layers.size(); ++index) {
        for (std::size_t known = 0; known < table.layers.size(); ++known) {
            if (table.layers[known].name == language_layers[index].first) {
                table.languages[index].layer = static_cast<int>(known);
            }
        }
        if (table.languages[index].layer < 0) {
            error("quarantine: %s:%d: the language row names the layer %s, and no layer row gives it", path.c_str(),
                  language_layers[index].second, language_layers[index].first.c_str());
            is_valid = false;
        }
    }
    // A row with `in` admits only in a base file of the language, and a
    // language row holds base files only.
    auto refuse_outside_base = [&](const std::vector<std::pair<std::string, int>>& paths, const char* what) {
        for (const auto& [row_path, row_line] : paths) {
            bool is_base = false;
            for (const LayerRow& layer : table.layers) {
                for (const std::string& layer_path : layer.paths) {
                    is_base = is_base || row_holds(layer_path, row_path);
                }
            }
            if (!is_base) {
                error("quarantine: %s:%d: the path %s of %s is in no layer; it must be a path of the base",
                      path.c_str(), row_line, row_path.c_str(), what);
                is_valid = false;
            }
        }
    };
    refuse_outside_base(in_path_lines, "an in restriction");
    refuse_outside_base(language_path_lines, "a language row");
    // A host row and a kernel row hold no file of the base, and no layer path
    // is under one of their paths.
    for (const auto& [exempt_path, exempt_line] : exempt_path_lines) {
        bool is_base = false;
        for (const LayerRow& layer : table.layers) {
            for (const std::string& layer_path : layer.paths) {
                is_base = is_base || row_holds(layer_path, exempt_path) || row_holds(exempt_path, layer_path);
            }
        }
        if (is_base) {
            error("quarantine: %s:%d: the path %s of an exempt row holds a file of the base, and the base is never "
                  "exempt",
                  path.c_str(), exempt_line, exempt_path.c_str());
            is_valid = false;
        }
    }
    if (!is_valid) {
        return false;
    }
    state.table = std::move(table);
    return true;
}

// Reads the list of the headers that cannot compile alone at path into
// state.not_standalone_headers (the sentinel in plugin.h).  test/layer/
// CMakeLists.txt checks that each header exists and has one row, so this
// reader takes the words of each row.  Returns false after an error.
// Complexity: linear in the bytes of the list.
bool load_not_standalone(const std::string& path) {
    std::string text;
    if (!read_bytes(path, "the list of the headers that cannot compile alone", text)) {
        return false;
    }
    crucible_rows::Rows rows = crucible_rows::parse(text);
    if (!rows.is_valid()) {
        error("quarantine: %s:%d: %s", path.c_str(), rows.problem_line, rows.problem.c_str());
        return false;
    }
    for (const crucible_rows::Row& row : rows.rows) {
        if (row.words.size() != 1 || row.cells.size() != 1 || row.cells[0].empty() || !is_file_path(row.words[0])) {
            error("quarantine: %s:%d: %s", path.c_str(), row.line, kNotStandaloneFormat);
            return false;
        }
        state.not_standalone_headers.insert("include/" + row.words[0]);
    }
    return true;
}

// Reads the count rows of the ledger utils/ledgers/RULE.txt of each counted
// rule (is_counted_line_rule) under the source root, in the order of the rule
// rows of kinds.def (the counted lines in plugin.cpp).
// A row `PATH | KIND | COUNT | ENTITY | REASON` above zero gives the key
// "RULE KIND PATH".  The rows `format`, `rule` and `reason` have more than one
// word before their cells, so the reader skips them.  A tree with no such
// ledger, such as the tree of a plant, has no row.  Returns false after an
// error.  Complexity: linear in the bytes of the ledgers.
bool load_counted_rows() {
    for (Rule rule : kRules) {
        if (!is_counted_line_rule(rule)) {
            continue;
        }
        std::string path = state.root + "/utils/ledgers/" + rule_name(rule) + ".txt";
        struct stat status;
        if (::stat(path.c_str(), &status) != 0) {
            continue;
        }
        std::string text;
        if (!read_bytes(path, "the ledger of a rule with counted lines", text)) {
            return false;
        }
        crucible_rows::Rows rows = crucible_rows::parse(text);
        if (!rows.is_valid()) {
            error("quarantine: %s:%d: %s", path.c_str(), rows.problem_line, rows.problem.c_str());
            return false;
        }
        for (const crucible_rows::Row& row : rows.rows) {
            if (row.words.size() != 1 || row.cells.size() < 2) {
                continue;
            }
            std::uint64_t count = 0;
            if (!crucible_rows::number(row.cells[1], UINT32_MAX, count)) {
                error("quarantine: %s:%d: the count of a row is %qs, which is no count; write the ledger with "
                      "%<python3 utils/bin/guard write --rule %s%>",
                      path.c_str(), row.line, row.cells[1].c_str(), rule_name(rule));
                return false;
            }
            if (count > 0) {
                state.counted_rows.insert(std::string(rule_name(rule)) + " " + row.cells[0] + " " + row.words[0]);
            }
        }
    }
    return true;
}

}  // namespace crucible_plugin

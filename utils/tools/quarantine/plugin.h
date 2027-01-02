// The shared part of the quarantine plugin of GCC: the files of the source
// root, the places, the findings, the rule table and the state of one unit.
// Each source of the plugin includes this header first.
//
// Sources
//     Quarantine.cmake builds crucible_quarantine.so from these sources.  Each
//     rule family of the plugin has one source:
//         plugin.cpp       the arguments, the hooks of the unit and the report
//         rule_table.cpp   the reader of the rule table and of the list of
//                          the headers that cannot compile alone, on rows.h
//         stamps.cpp       the files that the build writes for the plugin: the
//                          local rows of each file, and its mode
//         regions.cpp      the opt-out regions and their two pragmas
//         library.cpp      the library entities and the admitted list
//         owner.cpp        the family owner: each named reference of the code,
//                          the names that the front end folds (the folded
//                          names), the rule owners and the claims of the
//                          rule syscalls
//         declaration.cpp  the family declaration property: the walk of the
//                          namespaces, the classes and the templates
//         expression.cpp   the family expression shape: the walk of a body
//         include.cpp      the family include closure: the include rules, the
//                          door units, the seals, the heavy headers, the names
//                          of a higher root and the provenance of each place
//         unit.cpp         the family unit fact: the contract semantic of the
//                          unit and the optimize options of each function
//         home.cpp         the family home: where a definition or a
//                          specialization of an entity stands
//         specialization.cpp
//                          the family specialization home: the home of each
//                          template of the tree
//         namespace.cpp    the family base namespace: each declaration of a
//                          namespace of the base outside the base
//         body.cpp        the family library code: the code of a library in
//                          each function that the unit compiles, from an RTL
//                          pass
//         linear.cpp       the family linear: the paths of a body and the
//                          linear values on them, for the rule must-consume,
//                          and the shapes of the linear and the branded
//                          types, for the six rules of the shapes
//         gate.cpp         the family door gate: each public function
//                          template of the base that calls a body of its
//                          caller, for the kind ungated-body of the rule
//                          must-consume
//         contract.cpp     the contract rule
//         fresh_brand.cpp  the family fresh brand: the template parameters of a
//                          mint whose default is a closure, for the rule
//                          fresh-brand
//         carry.cpp        the carriers of a stored borrow: the proof that a body
//                          brings no borrow of one parameter into the object of
//                          another one, for the kind stale-borrow of live.cpp
//         keep.cpp         the static stores: the bodies that put an address out
//                          of a parameter into static storage, for the kinds
//                          unmarked-store and stored-borrow
//         initializer.cpp  the family open field: each field and each local that
//                          can keep a byte with no value, for the rule
//                          open-field
//         binding.cpp      the family binding hook: each call of the hook
//                          of a structured binding, for the rule
//                          binding-hook
//         borrow.cpp       the family borrow match: the routes that the arm
//                          gate does not see (a loop, a static receiver, a
//                          door around the gate), for the rule borrow-match
//         route.cpp        the family borrow route: how a borrow of one type
//                          reaches an object of another type
//         live.cpp         the family live borrow: each use of a borrow after
//                          an event that can end its object, for the kind
//                          stale-borrow of the rule view-escape
//         narrowing.cpp    the family narrowing cast: each explicit cast of a
//                          number whose implicit form the conversion
//                          warnings refuse, for the rule narrowing-cast
//         abi_boundary.cpp the family abi boundary: each statement of an
//                          opt-out region of the class ABI that names no
//                          foreign entity, for the rule abi-boundary
//
// Rule table
//     utils/rule-table.txt gives the layers of the base, the headers that
//     each layer can include, the door of each system header, the admitted
//     entities of the standard library, the quarantined directories, the
//     enforce mode of each path and the files of the language.  Its head
//     comment gives the rows, and utils/assay/core/ruletable.py reads the
//     same rows in Python.  The plugin takes the table as rules=PATH.
//
// Files
//     Each file has one class, from its real path:
//         base          a file that a layer row of the table holds
//         quarantined   a file that a quarantine row of the table holds
//         unclassified  a file under the source root or in the build
//                       directory that no row holds
//         exempt        a file that a host row or a kernel row holds: a host
//                       build tool that links a foreign API, or kernel C
//                       that a different compiler compiles.  The quarantine
//                       rule does not apply to it, and its row gives the
//                       reason
//         outside       a system header, a file outside the source root, or
//                       a scratch buffer
//     The longest path of a layer row, a quarantine row, a host row or a
//     kernel row decides.  The plugin gives an error for each unclassified
//     file that a unit reads.
//     The contract rule and the opt-out regions apply to each file under the
//     source root and in the build directory.  The quarantine rule applies to
//     a quarantined file only.  Its rule of the library names also applies to
//     a base file of the language, and to each other base file in its
//     sentinel unit (the base kinds).
//     The plugin takes the build directory as build=PATH.  A file that the
//     build writes there, such as a generated header or the embed unit of a
//     BPF object, has the path kBuildPrefix and its path inside the build
//     directory, such as @build/test/layer/walk_headers/walk_headers.h.  So a
//     generated file has the same name in each build directory, also in one
//     outside the source root, and a quarantine row with that prefix holds it.
//     The real path decides the class, and the system flag of a line map
//     does not: a file under the root that -isystem or #pragma GCC
//     system_header marks is not a library file (in_library_file_at).  A file
//     under the root holds no #line directive, no line marker and no #pragma
//     GCC system_header, because each one changes the file, the line or the
//     system flag of the code after it (include.cpp, the provenance).
//
// Rules and kinds
//     Each finding has a rule and a kind.  kinds.def holds one row for each
//     rule: its enumerator, its text, its way and its lines.  It holds one row
//     for each kind: its enumerator, its text, its rule, its mode and its key,
//     with a comment that says what the kind is.  The enumerations Rule and
//     Kind and the tables kRuleRows, kRules and kKindRows below come from
//     those rows, so a rule and a kind stand in one place.
//     The registry utils/registry.txt gives each rule of the engine plugin
//     with its kinds, and the part kinds of the rule registry compares those
//     kinds with the rows that the plugin writes for its argument kinds
//     (write_kinds of plugin.cpp).
//     The mode of a kind is one of four (KindMode).  The way of its rule
//     judges a finding of the mode by_rule.  The module of a family rule
//     judges the finding against the ledger of the rule: it is an error only
//     in the mode error, and no opt-out region covers it (is_family_kind).  A
//     finding of each other rule is an error in a file of the enforce mode
//     error.  A finding of the mode each_mode is an error in each mode
//     (is_each_mode_kind).  A record is no finding (is_record_kind).
//     The report of the rule quarantine has two more kinds, which are no rows:
//     opted-out             a finding of each kind of each rule, inside a region
//                           that CRUCIBLE_I_KNOW_WHAT_IM_DOING("CLASS[tag]: reason")
//                           opens.  Its entity is the kind and the entity of the
//                           finding inside the region
//     region                no finding: each region of a file under the root,
//                           with its key CLASS[tag] as its entity, so that
//                           the ledger of the rule counts the regions of each
//                           directory and key
//
// Sentinel
//     The argument sentinel=PATH names a header of include/, relative to the
//     source root.  Only test/layer/CMakeLists.txt gives it, to the one unit
//     of the target all that is the sentinel of that header.  The walks of
//     the declarations and of the bodies read a base file only in the unit
//     whose sentinel names it, or in the base unit whose main file it is
//     (is_walked_file).  They read it as they read a quarantined file, and
//     each family that they drive reads it there: the declaration property,
//     the expression shape and the owner.  The family home reads the gates of
//     a header of include/ only in that unit too (home.cpp, the gates).  Of
//     the rules of the quarantine, only the rule of the library names records
//     a finding of a declaration or an expression of a base file (the base
//     kinds).  A finding of a family rule in a base file counts only in that
//     unit.  So each base file costs one walk in each build.
//     The argument not-standalone=PATH names the list of the headers that
//     cannot compile alone, test/layer/crucible-not-standalone.txt.  Each row
//     is `HEADER | REASON`, with HEADER relative to include/.  No unit is the
//     sentinel of such a header, so the family home reads it in each unit
//     that includes it (home.cpp, the scope).
//
// Base kinds
//     The rule of the library names reads each base file in its sentinel unit
//     as it reads a file of the language: with the admit rows of the
//     language (language_of).  A row with `in` admits only in a file under
//     one of its paths, and a row with `until` admits only with `in`.  In a
//     base file that is no file of the language, a finding of that rule has
//     the base kind of its kind (language_kind): base-std-entity,
//     base-std-object, base-c-library-object or base-c-library-call.  Such a
//     finding is no error in the mode report, and the ledger of the rule
//     quarantine counts it, so its count can only fall.  The other kinds of
//     the quarantine rule do not apply to a base file, because the base holds
//     the raw pointers, the arrays, the allocations and the builtins of its
//     families.  A base file outside its sentinel unit gets no finding of
//     this rule, so each finding counts in one unit only.
//
// Door admission
//     A door row names the one file of the root that can include a system
//     header (rule R4), and decision D12 of misc/01_10_2026_quarantine.md
//     keeps some calls in the C library, each in its door.  So in a source
//     file that a door row names as its owner, a use of a declaration that
//     came into the file through the include of its own door header gives no
//     finding of the kinds c-library-call and c-library-object, or of their
//     base kinds.  A call of such a function is a record symbol of the
//     library code and not a record call, and its inlined body gives no
//     record (body.cpp, the symbols).  The rule artifact-symbols still reads
//     the symbol.  The include closure of the door header counts, because
//     the C library declares a type of a header in a header of bits/, such as
//     struct sigaction of <signal.h>, and POSIX lets <pthread.h> give the
//     declarations of <sched.h>.  The closure is each file that a directive
//     of the door header names, and each file that a directive of such a
//     file names, as the unit read the directives.  A directive that an
//     include guard stopped counts too.  So the order of the includes does
//     not change the closure: a header of libstdc++ that enters <pthread.h>
//     before the door file, or <stdlib.h> that enters the header of
//     pthread_attr_t first, takes no declaration out of it (include.cpp,
//     door_closure).  The closure follows only the directives of the headers
//     of the C library, so the closure of a door header of libstdc++, such as
//     <contracts> of src/foundation/ContractHandler.cpp, is that header
//     alone.  libstdc++ wraps some headers of the C library, such as
//     <stdlib.h>: the directive enters the wrapper, and the wrapper enters
//     the header of the C library through <cstdlib>.  So the closure also
//     starts at the header of the C library that a door row of the file
//     names, when the unit entered it.  A header that a different door row
//     names is not in
//     the closure, and the closure does not go through it: SIGSTKSZ of
//     <signal.h> calls sysconf of <unistd.h>, and that call stays a
//     finding.  The plugin reads the file of the first declaration of a
//     name.  The same use in each other file stays a finding, and so does a
//     use in the door file of a declaration of a file outside the closure.
//     A header that a door row names as its owner admits nothing, because a
//     door is a source file (the rule door-unit).
//
// Section
//     A unit that writes an object puts its report into the section
//     .crucible.quarantine of the object, in each mode (plugin.cpp).  The
//     first line is "# crucible-guard 2 stamp=TEXT", and each other line is
//     "RULE KIND PATH:LINE:COLUMN ENTITY".  utils/assay/readers/sections.py
//     reads the section.  The entity of an object finding holds no printed
//     type, and one declaration then gives one line in each unit
//     (declaration.cpp, the entity of an object).
//
// Collections
//     GCC collects garbage only in ggc_collect: at the end of each function and
//     each function template at the top level, in c_parse_final_cleanups, and
//     in the middle end.  A nested function, a constant evaluation and a nested
//     instantiation raise function_depth, so they collect nothing.  No callback
//     of the plugin calls an instantiation, a constant evaluation or
//     ggc_collect.  So no collection runs inside a callback or a walk, and a
//     container of one call or one walk holds no freed tree.  A collection
//     frees each tree that no root reaches, and a later tree can take its
//     address.  So each record that lives from one callback to a later one
//     holds a tree only in one of these forms:
//       * a cache, which PLUGIN_GGC_START clears before the sweep.  A clear
//         costs only a second computation, and a finding counts one time for
//         each place
//       * a record that PLUGIN_GGC_MARKING drops when its tree has no mark
//         (definition.cpp, the reads, and the waiting checks below)
//       * a key that no collection reuses: a DECL_UID, a TYPE_UID, a location,
//         a text, a FileEntry, or the file name of a line map, which libcpp
//         keeps to the end of the compile.  The facts of the accessors and the
//         summaries of linear.cpp and the findings that wait for the end of
//         the unit hold only such keys
//       * an identifier, which is a root to the end of the parse
//         (ggc_protect_identifiers of toplev.cc), with each reader in the parse
//       * a tree that a root keeps to the end of the parse, with each reader in
//         the parse: a namespace is in the bindings of its parent, a template
//         and a member are in the bindings of their scope, an explicit
//         specialization and an instance are in the specialization tables of
//         pt.cc, a function body keeps the classes and the lambdas that it
//         declares, and the cgraph keeps each function that the unit defines.
//         The comment of each such record names its root
//       * a tree that a root of the plugin holds (plugin.cpp, the kept bodies,
//         and linear.cpp, the folds of a template)
//       * a tree that the class of a key reaches through complete classes,
//         read only after a lookup of that key (route.cpp, the answers)
//     The walks of the end of the parse are the last readers of such records
//     (plugin.cpp, parse_and_walk).  The middle end frees the bodies that it
//     emits, and each collection after the parse frees each identifier that no
//     tree names.  Only the pass of body.cpp reads trees there, and it reads the
//     instructions and the declarations of the function that it compiles.
//
// Questions to GCC
//     The plugin asks GCC only a question whose answer GCC has already.  It asks
//     none that declares a member, makes an instance or reads a constraint, because
//     GCC keeps what it does then, and a correct program can fail later in the unit.
//     These functions do such a thing:
//       * get_class_binding declares each implicit member with the name.  Use
//         get_class_binding_direct, which reads the members that GCC has
//       * classtype_has_non_deleted_move_ctor declares the move constructor.  Call
//         it only when CLASSTYPE_LAZY_MOVE_CTOR is not set
//       * complete_type, lookup_base with its macro DERIVED_FROM_P, and
//         lookup_member make the instance of a class template.  Call them only for a
//         class with COMPLETE_TYPE_P, or for the class of a member that the code names
//       * constraints_satisfied_p reads a constraint, and more_constrained compares two.
//         Only has_user_copy of linear.cpp and is_eligible of initializer.cpp call the
//         first one.  has_user_copy asks for members whose constraints GCC read before.
//         initializer.cpp asks both after the parse of the unit (state.is_unit_parsed),
//         when no code of the program follows, and it drops each message of the first one
//       * cxx_constant_value evaluates a call and makes each instance that the call
//         needs.  Only the read of the key of a grant below calls it, for an immediate
//         call that GCC evaluates in its next step
//       * is_friend can put the arguments into a member template that is a friend.  Only
//         initializer.cpp and niche.cpp call it, and no program is known where that matters
//       * lazily_declare_fn, instantiate_decl and mark_used declare a member or make an
//         instance.  The plugin calls none of them
//     A use of a class changes some of its flags: CLASSTYPE_LAZY_DEFAULT_CTOR and the other
//     flags CLASSTYPE_LAZY_* say that GCC did not declare the member yet.  So do not read such
//     a flag beside an answer that the plugin made earlier.  Keep the flag with the answer
//
// Each source includes this header before any other header, because the
// headers of GCC rename some functions of the C library: the standard headers
// and the system headers that the plugin uses come first, here.

#pragma once

#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

#include "gcc-plugin.h"
#include "plugin-version.h"
#include "tree.h"
#include "cp/cp-tree.h"
#include "cp/contracts.h"
#include "c-family/c-pragma.h"
#include "diagnostic-core.h"
#include "diagnostic.h"
#include "input.h"
#include "stringpool.h"
#include "attribs.h"
#include "incpath.h"
#include "output.h"
#include "tree-iterator.h"

namespace crucible_plugin {

// ── The files, the places and the findings ──────────────────────────────

// The bound of each walk of a macro expansion, and of each walk of a type or
// of a chain of scopes.  The type walks keep each answer, so they stay linear,
// and the bounds only guard the stack.  The source can nest a type or a macro
// deeper than a small bound, so a bound must not hide a finding.  A type walk
// that reaches its bound fails closed.
inline constexpr int kMacroDepth = 1 << 16;
inline constexpr int kTypeDepth = 4096;

// The number of the parts that the check in progress could not read: an
// incomplete class, or a part behind a bound.  A check that reached one is
// open (the waiting checks).
inline unsigned unread_parts = 0;

// The path of one walk of types, which tells when the answer of a class is
// final.  A walk reads the parts of each class one time.  A type argument can
// name a class of the path, whose answer is open there, so each class of the
// path from that class on waits for it.  The classes that wait for each other
// reach the same classes, so they get one answer, when the walk leaves the
// first of them (the strongly connected components of Tarjan).  An incomplete
// class gets its parts later, so the answer of each class that reaches one
// stays open, and no walk keeps it.  A collection runs inside no walk, so the
// trees of a path stay.  Complexity: linear in the classes and the parts that
// the walk reads.
class TypePath {
public:
    // Puts the class TYPE on the path, and gives true when the walk reads its
    // parts.  The walk reads no part of a class of the path, or of a class that
    // it left with an open answer.  The last class of the path then waits for it.
    bool enter(tree type) {
        auto [place, is_new] = numbers_.emplace(type, next_number_);
        if (!is_new) {
            wait_for(place->second);
            return false;
        }
        frames_.push_back(Frame{type, next_number_, next_number_, waiting_.size()});
        ++next_number_;
        return true;
    }

    // The last class of the path reaches a part that the walk cannot read: an
    // incomplete class, or a part behind a bound.
    void reach_unread_part() {
        ++unread_parts;
        wait_for(kUnread);
    }

    [[nodiscard]] bool has_unread_part() const { return has_unread_part_; }

    // Takes the last class off the path.  Calls SETTLE for each class that has
    // the answer of that class now: the class itself and each class that waited
    // for it.  Calls it for no class while that class waits.
    template <typename Settle>
    void leave(Settle settle) {
        Frame const frame = frames_.back();
        frames_.pop_back();
        waiting_.push_back(frame.type);
        if (frame.low < frame.number) {
            if (frame.low == kUnread) {
                numbers_[frame.type] = kUnread;
            }
            wait_for(frame.low);
            return;
        }
        for (std::size_t at = frame.first_waiting; at < waiting_.size(); ++at) {
            numbers_.erase(waiting_[at]);
            settle(waiting_[at]);
        }
        waiting_.resize(frame.first_waiting);
    }

    // Takes the last class off the path, when its answer is final before the
    // walk read each part.  A class that waited for it can get a question again.
    void drop() {
        Frame const frame = frames_.back();
        frames_.pop_back();
        waiting_.push_back(frame.type);
        for (std::size_t at = frame.first_waiting; at < waiting_.size(); ++at) {
            numbers_.erase(waiting_[at]);
        }
        waiting_.resize(frame.first_waiting);
    }

private:
    static constexpr int kUnread = -1;

    struct Frame {
        tree type = NULL_TREE;
        int number = 0;
        int low = 0;  // the least number that the answer of the class waits for, or kUnread
        std::size_t first_waiting = 0;  // the place in waiting_ of the first class that the walk left after this one
    };

    void wait_for(int number) {
        has_unread_part_ = has_unread_part_ || number == kUnread;
        if (!frames_.empty()) {
            frames_.back().low = std::min(frames_.back().low, number);
        }
    }

    std::vector<Frame> frames_;
    // The classes that the walk left with an open answer, in their order.
    std::vector<tree> waiting_;
    // The number of each class of the path and of waiting_, in the order of the
    // walk, or kUnread for a class of waiting_ that reaches an unread part.
    std::unordered_map<tree, int> numbers_;
    int next_number_ = 0;
    bool has_unread_part_ = false;
};

// The answers of one question of reach for each class, by TYPE_UID, which no
// collection reuses.  A class has the property of such a question when it has
// it by itself, or when a class that it reaches has it: a base, a member or a
// type argument that the question reads.  "The class holds a linear sum" is
// such a question.
using ReachAnswers = std::unordered_map<unsigned, bool>;

// One walk of a question of reach, from one class to each class that it
// reaches.  The walk keeps each "yes" at once, and a "no" only when no class
// that it reads later, and no class that is complete later, can change it
// (TypePath).
class ReachWalk {
public:
    // What the walk does at a class: it gives an answer, or the caller reads
    // the parts of the class and gives the answer to leave().
    enum class Step : std::uint8_t {
        no,
        yes,
        read,
    };

    explicit ReachWalk(ReachAnswers& answers) : answers_(answers) {}

    Step enter(tree type) {
        if (!COMPLETE_TYPE_P(type)) {
            reach_unread_part();
            return Step::no;
        }
        auto found = answers_.find(TYPE_UID(type));
        if (found != answers_.end()) {
            return found->second ? Step::yes : Step::no;
        }
        return path_.enter(type) ? Step::read : Step::no;
    }

    bool leave(tree type, bool has_property) {
        if (has_property) {
            answers_[TYPE_UID(type)] = true;
            path_.drop();
        } else {
            path_.leave([this](tree settled) { answers_.emplace(TYPE_UID(settled), false); });
        }
        return has_property;
    }

    // The walk meets a bound.
    void reach_unread_part() { path_.reach_unread_part(); }

    // True when the "no" of the walk can change, because it read no part of an
    // incomplete class, or of a class behind a bound.
    [[nodiscard]] bool is_open() const { return path_.has_unread_part(); }

private:
    ReachAnswers& answers_;
    TypePath path_;
};

// The class of a file, as the files above gives it.
enum class FileClass : std::uint8_t {
    outside,
    base,
    quarantined,
    unclassified,
    exempt,
};

// The prefix of the path of a file of the build directory.  The rule table
// and each report name such a file by this prefix and its path inside the
// build directory.  Only a quarantine row and an enforce row can hold such a
// path, because the build writes no base file.
inline constexpr const char* kBuildPrefix = "@build/";

struct GrantRow;

struct FileEntry {
    FileClass file_class = FileClass::outside;
    std::string relative;  // empty when the file is outside the root
    std::string real;  // the real path, empty for a scratch buffer
    int layer = -1;  // the index of the layer row of a base file
    // The table holds each local row that the file can use (stamps.cpp, the
    // local rows).
    bool has_local_rows = false;
    // The index of the layer of the language row of a base file of the
    // language, whose allowance caps the outside includes, or -1.
    int language_layer = -1;
    // A base file that the argument sentinel names, or the base main file of
    // the unit (the sentinel).
    bool is_sentinel = false;
    // A header of include/ that the list of the argument not-standalone names.
    // It cannot compile alone, so no unit is its sentinel (the sentinel).
    bool cannot_compile_alone = false;
    // The grant row whose grant file this file is, or null, and the grant row
    // whose door file this file is, or null (expression.cpp, the grants).
    const GrantRow* grant = nullptr;
    const GrantRow* grant_door = nullptr;
};

// The mode of a file: the enforce mode of its kinds and of its include kinds,
// and the kinds that the ledgers count for it (mode_of).
struct FileMode {
    bool is_error = false;
    bool is_include_error = false;
    // Each kind with a count row above zero of the file or of its directory in
    // the ledger of a counted rule, as RULE:KIND (the counted lines of
    // plugin.cpp).
    std::unordered_set<std::string> counted;
};

// The files that can own a place.
enum class Scope : std::uint8_t {
    quarantine,  // a base or a quarantined file: the place of a finding of the quarantine rule
    tree,  // each file under the root: the place of a pragma of an opt-out region
};

inline bool owns_place(FileClass file_class, Scope scope) {
    switch (file_class) {
        case FileClass::base:
        case FileClass::quarantined:
            return true;
        case FileClass::unclassified:
        case FileClass::exempt:
            return scope == Scope::tree;
        case FileClass::outside:
            return false;
    }
    return false;
}

// ── The rule table ──────────────────────────────────────────────────────

struct LayerRow {
    std::string name;
    int rank = 0;
    std::vector<std::string> paths;
};

struct DoorRow {
    std::string header;  // the name inside the angle brackets
    std::string owner;
};

// One enforce row.  A row of the scope include sets the mode of the three
// include kinds only (is_include_kind).  A row of the scope all sets the mode
// of each kind.  The longest path decides, and for one path the row of the
// scope include decides the include kinds.
struct EnforceRow {
    std::string path;
    bool is_error = false;
    bool is_include_scope = false;
};

struct LanguageRow {
    int layer = -1;  // the index of the layer whose allowance caps the outside includes
    std::vector<std::string> paths;
};

// One host row or kernel row: the paths of an exempt class (the files).
struct ExemptRow {
    std::string kind;  // host or kernel
    std::vector<std::string> paths;
};

// The classes of the reason of an opt-out region (misc/GUIDE.md section XXII,
// R7), each with its colon.  The reason of a region starts with a class and a
// space (regions.cpp), and a region row names a class (rule_table.cpp).
inline constexpr const char* kRegionClasses[] = {"ABI:", "C-HEADER:", "PROBE:", "ORACLE:", "MEASURE:"};

// One region row: the class of an opt-out region, with its colon, and the
// paths where a region of the class stands (regions.cpp, the places).
struct RegionPlaceRow {
    std::string region_class;  // such as "PROBE:"
    std::vector<std::string> paths;
};

// The kind of a use that a row with `until FAMILY` admits starts with this
// text, and the entry of the row as the table spells it follows.
inline constexpr const char* kPendingKindPrefix = "replace-pending:";

// One admit row and its restrictions, as the head comment of the table gives
// them.  A row with `until FAMILY` admits each use of its entry with a finding
// of its own kind, so the ratchet holds the count of the uses of each such
// entry in each file.
struct AdmitRow {
    std::string entry;  // a qualified name, or the name inside the angle brackets of a header
    bool is_header = false;
    std::string until;  // the family that replaces the entry, or empty
    std::string pending_kind;  // kPendingKindPrefix and the spelled entry, for a row with `until`
    int arity = -1;  // the parameter count of each admitted function, or -1
    bool is_concepts_only = false;
    bool is_parameters_only = false;
    bool is_plain_result = false;  // the result type of the function holds no bool and no enumeration
    bool is_consteval_only = false;  // the entity is a consteval-only class or a member of one
    std::string unless_macro;
    std::vector<std::string> in_paths;
};

// One allow row: a header outside the root that a layer, and each higher
// layer, can include.  A row with `until FAMILY` gives each such include a
// finding of the pending kind of its admit row PENDING, which no enforce mode
// of the scope include makes an error.  The ratchet still counts the include.
struct AllowRow {
    int layer = -1;  // the index of the layer row
    std::string header;  // the name inside the angle brackets
    AdmitRow pending;  // the header and its family for a row with `until`, else an empty until
};

// One seal row: the include closure of ROOT holds no file under a PREFIX, and
// no file of that closure names the namespace of a PREFIX.  The namespace of
// a PREFIX is its path after include/, with "::" for each '/', such as
// crucible::ledger for include/crucible/ledger/.  Each namespace keeps its
// names, outermost first.
struct SealRow {
    std::string root;
    std::vector<std::string> prefixes;
    std::vector<std::vector<std::string>> namespaces;
};

// The cost of a header outside the root, as a heavy or a light row gives it.
enum class HeaderCost : std::uint8_t {
    light,
    heavy,
};

// One cite row: the predicate class of a refinement, and the decide
// procedures that test that predicate (expression.cpp, the refined
// parameters).
struct CiteRow {
    std::string predicate;  // the qualified name of the class, with no template arguments
    std::vector<std::string> procedures;
};

// One grant row: the grant file, the qualified name of its grant alias, the
// qualified name of the enumeration of the system calls, and the door files
// whose functions stand for the system calls of their bodies
// (expression.cpp, the grants).
struct GrantRow {
    std::string file;
    std::string alias;
    std::string enumeration;
    std::vector<std::string> doors;
};

// ── Rules and kinds ─────────────────────────────────────────────────────

// The rules of a finding (the rules and the kinds above): one enumerator for
// each rule row of kinds.def, in the order of the rows.
enum class Rule : std::uint8_t {
#define CRUCIBLE_RULE(ENUMERATOR, TEXT, WAY, LINES) ENUMERATOR,
#define CRUCIBLE_KIND(ENUMERATOR, TEXT, RULE, MODE, KEY, LEDGER, OWNER, COVER)
#include "kinds.def"
#undef CRUCIBLE_KIND
#undef CRUCIBLE_RULE
};

// The way of a rule: how the plugin judges a line of the rule (the head
// comment of kinds.def).
enum class RuleWay : std::uint8_t {
    family,
    plain,
};

// The lines of a rule: whether a count ledger judges a line of the rule at the
// compile (the head comment of kinds.def).
enum class RuleLines : std::uint8_t {
    counted,
    uncounted,
};

// The columns of one rule row of kinds.def, after the enumerator.
struct RuleRow {
    const char* text;
    RuleWay way;
    RuleLines lines;
};

// The row of each rule.  The value of the enumerator is the index of its row.
inline constexpr RuleRow kRuleRows[] = {
#define CRUCIBLE_RULE(ENUMERATOR, TEXT, WAY, LINES) {TEXT, RuleWay::WAY, RuleLines::LINES},
#define CRUCIBLE_KIND(ENUMERATOR, TEXT, RULE, MODE, KEY, LEDGER, OWNER, COVER)
#include "kinds.def"
#undef CRUCIBLE_KIND
#undef CRUCIBLE_RULE
};

// Each rule, in the order of the rows.
inline constexpr Rule kRules[] = {
#define CRUCIBLE_RULE(ENUMERATOR, TEXT, WAY, LINES) Rule::ENUMERATOR,
#define CRUCIBLE_KIND(ENUMERATOR, TEXT, RULE, MODE, KEY, LEDGER, OWNER, COVER)
#include "kinds.def"
#undef CRUCIBLE_KIND
#undef CRUCIBLE_RULE
};

// The row of RULE.
constexpr const RuleRow& rule_row(Rule rule) { return kRuleRows[static_cast<std::size_t>(rule)]; }

// The text of a rule, as a line of the report, the registry and a ledger spell
// it (kinds.def).
constexpr const char* rule_name(Rule rule) { return rule_row(rule).text; }

// True when RULE is a family rule (the way family of kinds.def): the module of
// such a rule judges each line of it against the ledger of the rule.
constexpr bool is_family_rule(Rule rule) { return rule_row(rule).way == RuleWay::family; }

// True when a line of RULE is a counted line (the lines counted of kinds.def,
// the counted lines of plugin.cpp).  utils/assay/loop/stamps.py reads the same
// rows through assay.core.kinds.
constexpr bool is_counted_line_rule(Rule rule) { return rule_row(rule).lines == RuleLines::counted; }

// The class of a home row, which selects the sites and the kinds of its entity
// in the rule home (home.cpp, the classes).
enum class HomeClass : std::uint8_t {
    federation,
    owner,
    combine,
    trait,
};

// The word of each class in a home row, in the order of the enumeration.
inline constexpr HomeClass kHomeClasses[] = {HomeClass::federation, HomeClass::owner, HomeClass::combine,
                                             HomeClass::trait};

inline const char* home_class_name(HomeClass home_class) {
    switch (home_class) {
        case HomeClass::federation:
            return "federation";
        case HomeClass::owner:
            return "owner";
        case HomeClass::combine:
            return "combine";
        case HomeClass::trait:
            return "trait";
    }
    return "unknown";
}

// One home row of the family home (home.cpp, the rows).  The entity is a
// qualified name, or one name for each namespace of that name.
struct HomeRow {
    HomeClass home_class = HomeClass::trait;
    std::string entity;
    bool is_one_name = false;  // the entity names each namespace of that name
    std::vector<std::string> paths;
};

// The kinds of a finding, which the table below gives.
enum class Kind : std::uint8_t;

// One owner row of the family owner (owner.cpp, the owner rows): a use of
// ENTITY stands only at a site of the row, and each other use is the kind KIND
// of the rule RULE.  The entity is a qualified name, or the name of a function
// of the global namespace.  The entity of a row of the kind detail-use is a
// top namespace, and each namespace named detail inside it is the entity
// (owner.cpp, the names of the source).  The kind of the row selects what the
// family reads, and the rule RULE gives no more selection.
struct OwnerRow {
    Rule rule = Rule::syscalls;
    Kind kind{};
    std::string entity;
    std::vector<std::string> paths;
    std::string function;  // the qualified name of the function of by=, or empty
    int line = 0;
};

// One size-door row: a function that takes a size or an index as the
// argument at the place position, from 0 and with no object of a member
// function.  The function is a qualified name with no template arguments, and
// it names each overload of that name (the raw sizes of expression.cpp).
struct SizeDoorRow {
    std::string function;
    int position = 0;
    int line = 0;
};

// The rows of the rule table, in the order of the file.  A header keeps the
// name inside its angle brackets.
struct RuleTable {
    std::vector<LayerRow> layers;
    std::vector<AllowRow> allows;
    std::vector<DoorRow> doors;
    std::vector<AdmitRow> admits;
    std::vector<std::string> quarantines;
    std::vector<ExemptRow> exempts;
    std::vector<EnforceRow> enforces;
    std::vector<LanguageRow> languages;
    std::vector<SealRow> seals;
    std::unordered_map<std::string, HeaderCost> header_costs;  // by the name inside the angle brackets
    std::vector<CiteRow> cites;
    std::vector<GrantRow> grants;
    // Each home row by its entity.  A row keeps its address when a later local
    // row comes (stamps.cpp).
    std::unordered_map<std::string, HomeRow> homes;
    // The full name of the class of each witness row, with no template
    // arguments.  The class attests to a fact that it cannot see.  The rule
    // witness-roster reads the name (declaration.cpp, the rule
    // witness-roster), and the rule proof-routes reads the class as a proof
    // type (expression.cpp, the proof routes).  The writer of the negative
    // fixtures reads the header, the refusal and the expression of a forger
    // (utils/assay/loop/derive/witness_fixtures.py).
    std::unordered_set<std::string> witnesses;
    std::vector<OwnerRow> owners;
    std::vector<std::string> syscalls;  // each name of a syscall row (owner.cpp, the claims)
    std::vector<std::string> primitives;  // the function of each primitive row (owner.cpp, the claims)
    std::vector<std::string> denied_syscalls;  // each name of a deny row (owner.cpp, the denied calls)
    std::vector<SizeDoorRow> size_doors;  // each size-door row, in the order of the file
    std::vector<RegionPlaceRow> region_places;  // each region row, in the order of the file
};

// The kinds of a finding (the rules and the kinds above): one enumerator for
// each kind row of kinds.def, in the order of the rows.  opted-out and region
// are kinds of the report of a unit, and plugin.cpp writes them.
enum class Kind : std::uint8_t {
#define CRUCIBLE_RULE(ENUMERATOR, TEXT, WAY, LINES)
#define CRUCIBLE_KIND(ENUMERATOR, TEXT, RULE, MODE, KEY, LEDGER, OWNER, COVER) ENUMERATOR,
#include "kinds.def"
#undef CRUCIBLE_KIND
#undef CRUCIBLE_RULE
};

// The mode of a kind: how the plugin judges a line of the kind (the head
// comment of kinds.def).
enum class KindMode : std::uint8_t {
    by_rule,
    by_include,
    each_mode,
    record,
    join_record,
};

// The key of a finding of a kind: its place alone, or its place and its
// entity (the head comment of kinds.def).
enum class KindKey : std::uint8_t {
    place,
    entity,
};

// The key of a count row of the ledger of the rule of a kind: the directory
// of the file of a line, or the file (the head comment of kinds.def).
enum class KindLedger : std::uint8_t {
    directory,
    file,
};

// Whether an owner row of the rule table names the kind, and what such a row
// reads (the head comment of kinds.def).
enum class KindOwner : std::uint8_t {
    no_owner,
    owner_calls,
    owner_names,
};

// How an opt-out region covers a finding of the kind (the head comment of
// kinds.def, regions.cpp).
enum class KindCover : std::uint8_t {
    by_region,
    by_name,
    never,
};

// The columns of one kind row of kinds.def, after the enumerator.
struct KindRow {
    const char* text;
    Rule rule;
    KindMode mode;
    KindKey key;
    KindLedger ledger;
    KindOwner owner;
    KindCover cover;
};

// The row of each kind.  The value of the enumerator is the index of its row.
inline constexpr KindRow kKindRows[] = {
#define CRUCIBLE_RULE(ENUMERATOR, TEXT, WAY, LINES)
#define CRUCIBLE_KIND(ENUMERATOR, TEXT, RULE, MODE, KEY, LEDGER, OWNER, COVER) \
    {TEXT, Rule::RULE, KindMode::MODE, KindKey::KEY, KindLedger::LEDGER, KindOwner::OWNER, KindCover::COVER},
#include "kinds.def"
#undef CRUCIBLE_KIND
#undef CRUCIBLE_RULE
};

// Each kind, in the order of the rows.
inline constexpr Kind kKinds[] = {
#define CRUCIBLE_RULE(ENUMERATOR, TEXT, WAY, LINES)
#define CRUCIBLE_KIND(ENUMERATOR, TEXT, RULE, MODE, KEY, LEDGER, OWNER, COVER) Kind::ENUMERATOR,
#include "kinds.def"
#undef CRUCIBLE_KIND
#undef CRUCIBLE_RULE
};

// The row of KIND.
constexpr const KindRow& kind_row(Kind kind) { return kKindRows[static_cast<std::size_t>(kind)]; }

// True when the count ledger keys a counted line of KIND on its file, and not
// on its directory (the ledger file of kinds.def): the kind ungated-body
// (gate.cpp), whose ledger counts the doors of each header.  So a header whose
// count is zero refuses a new line at the compile.  FILE_KEYED_KINDS of
// assay.guard.engines.plugin.linear_family reads the same rows.
constexpr bool is_file_keyed_kind(Kind kind) { return kind_row(kind).ledger == KindLedger::file; }

// True when an owner row of the rule table can name KIND (the owner values
// owner_calls and owner_names of kinds.def).
constexpr bool is_owner_kind(Kind kind) { return kind_row(kind).owner != KindOwner::no_owner; }

// True when an owner row of the kind KIND reads the names that the source
// spells, from the events of the parser (owner.cpp, the names of the source):
// the owner value owner_names of kinds.def.  A row of the owner value
// owner_calls reads the calls of the walk of a body (the owner rows).
constexpr bool reads_spelled_names(Kind kind) { return kind_row(kind).owner == KindOwner::owner_names; }

// True when RULE gives an owner kind (is_owner_kind), so an owner row of the
// rule table can name the rule: a rule of the family owner.  Complexity: O(n)
// for n kinds.
constexpr bool is_owner_rule(Rule rule) {
    for (const KindRow& row : kKindRows) {
        if (row.rule == rule && row.owner != KindOwner::no_owner) {
            return true;
        }
    }
    return false;
}

// The text of a kind, as a line of the report spells it (kinds.def).
constexpr const char* kind_name(Kind kind) { return kind_row(kind).text; }

// The rule of a kind (kinds.def).
constexpr Rule rule_of(Kind kind) { return kind_row(kind).rule; }

// True for a kind whose finding is an error in each mode (the mode each_mode
// of kinds.def).  No enforce mode changes such a finding, and an opt-out
// region covers it.
constexpr bool is_each_mode_kind(Kind kind) { return kind_row(kind).mode == KindMode::each_mode; }

// True when a family rule gives the kind (is_family_rule), and a finding of
// the kind is no error in each mode.  Such a finding is an error only in the
// mode error, no opt-out region covers it, and no enforce mode changes it.
// The module of its rule judges it against the ledger of the rule.
// plugin.cpp reports each such line in one way (report_family).  A kind of a
// family rule that is an error in each mode (is_each_mode_kind) is no family
// kind.
constexpr bool is_family_kind(Kind kind) { return !is_each_mode_kind(kind) && is_family_rule(rule_of(kind)); }

// True when a line of the kind is a record: a fact for a reader of the
// records, and no finding of its rule (the modes record and join_record of
// kinds.def).
constexpr bool is_record_kind(Kind kind) {
    return kind_row(kind).mode == KindMode::record || kind_row(kind).mode == KindMode::join_record;
}

// True when an opt-out region covers a finding of KIND only when the text of the
// region names the kind (the cover by_name of kinds.def): the kinds of a borrow, a
// move, a linear value, a brand, a forged proof, a forged number of an enumeration,
// a contract and shared state.
constexpr bool is_named_cover_kind(Kind kind) { return kind_row(kind).cover == KindCover::by_name; }

// The two kinds of a line of the report that the rule quarantine gives for
// each rule: a finding inside an opt-out region, and the region itself.
inline constexpr const char* kOptedOutKind = "opted-out";
inline constexpr const char* kRegionKind = "region";

// True when the entity is part of the key of a finding: two findings of such
// a kind at one place, with different entities, are two findings.  Each other
// kind has one finding for each place (the key of kinds.def).
constexpr bool is_name_kind(Kind kind) { return kind_row(kind).key == KindKey::entity; }

// True when an enforce row of the scope include gives the mode of a finding of
// KIND (the mode by_include of kinds.def).
constexpr bool is_include_kind(Kind kind) { return kind_row(kind).mode == KindMode::by_include; }

struct Place {
    FileClass file_class = FileClass::outside;
    const FileEntry* file = nullptr;
    int line = 0;
    int column = 0;
    location_t spelling = UNKNOWN_LOCATION;
};

struct Finding {
    Kind kind = Kind::contract_specifier;
    // The admit row of a finding of the kind replace-pending, or null.
    const AdmitRow* pending = nullptr;
    const FileEntry* file = nullptr;
    int line = 0;
    int column = 0;
    // The spelling location, or for a contract specifier the location of the
    // tree, so that a diagnostic also names the macro expansion.
    location_t spelling = UNKNOWN_LOCATION;
    std::string entity;
};

// A finding that a check holds until its answer is final (the waiting checks).
struct HeldFinding {
    Kind kind = Kind::contract_specifier;
    const AdmitRow* pending = nullptr;
    Place place;
    std::string entity;
};

// The kind of a finding as the report spells it: the name of its kind, and
// for the kind replace-pending also the entry of its admit row.
inline std::string kind_text(const Finding& finding) {
    return finding.pending != nullptr ? finding.pending->pending_kind : std::string(kind_name(finding.kind));
}

struct Region {
    const FileEntry* file = nullptr;
    int begin_line = 0;
    int end_line = 0;  // zero while the region is open
    location_t begin = UNKNOWN_LOCATION;
    location_t use = UNKNOWN_LOCATION;  // the use of the begin macro in the file, at begin_line
    std::string reason;
    std::string tag_key;  // CLASS[tag], the key with no names, for a rule that asks for the region alone
    std::string key;  // CLASS[tag] or CLASS[tag](names), the name of the region in the ledger
    std::vector<Kind> names;  // the kinds that the region covers by name (regions.cpp, the named kinds)
};

// ── The state of one unit ───────────────────────────────────────────────

// An #include directive of a base or a quarantined file whose target the
// plugin does not know yet.
struct PendingInclude {
    bool is_set = false;
    Place place;  // the directive
    std::string spelled;  // the name inside the delimiters
    bool is_angle = false;
    bool is_next = false;  // an #include_next directive
    // The directory of the search chain after the one where libcpp found the
    // includer, where an #include_next starts (search_path_head of libcpp), and
    // whether libcpp found the includer in a directory of a chain at all.  The
    // directory is null when the chain has no directory after it.
    cpp_dir* next_directory = nullptr;
    bool has_next_directory = false;
};

// An #include directive of a header of the C library in a door unit, and its
// target when the door admission resolved it (the door admission).
struct LibraryInclude {
    PendingInclude directive;  // place.file is the includer
    const FileEntry* target = nullptr;
    bool is_resolved = false;
};

// The include closure of the door headers of one door file, and the count of
// the library directives that it read.
struct DoorClosure {
    std::unordered_set<const FileEntry*> files;
    std::size_t include_count = 0;
    bool is_built = false;
};

// The library classes and enumerations that a type holds: the first one that
// no admit row admits, and the first one that a row with `until` admits, with
// that row.
struct LibraryClasses {
    tree refused = NULL_TREE;
    tree pending = NULL_TREE;
    const AdmitRow* pending_row = nullptr;
    // The refused class sits in a function type, which makes no object, so
    // the declaration names the class and holds no object of it.
    bool is_refused_name = false;

    // Keeps the first refused and the first pending class of the two.
    void add(const LibraryClasses& other) {
        if (refused == NULL_TREE) {
            refused = other.refused;
            is_refused_name = other.is_refused_name;
        }
        if (pending == NULL_TREE) {
            pending = other.pending;
            pending_row = other.pending_row;
        }
    }
    [[nodiscard]] bool is_full() const { return refused != NULL_TREE && pending != NULL_TREE; }
};

// One #include directive of a base or a quarantined file whose target the
// plugin knows: the file of the directive, its target and its place.
struct IncludeEdge {
    const FileEntry* from = nullptr;
    const FileEntry* to = nullptr;
    Place directive;
};

// A reference of the code to a declaration of a namespace of a seal row, at
// a place in a base or a quarantined file.  The report judges it when it
// knows the include closure of each seal root (include.cpp, the seals).
struct SealedReference {
    Place place;
    std::string scope;  // the namespace of the declaration, such as crucible::ledger
    std::string entity;
};

// The facts of a namespace at the top of the global namespace, for each
// reference to a declaration in it (include.cpp, facts_of_top): the rank of
// its project root or -1, and whether a seal row names a namespace in it.
struct TopFacts {
    int rank = -1;
    bool is_sealed_root = false;
};

// A use of a function or a variable of C language linkage that a file of the
// root declares, at a place in a quarantined file.  The DECL_UID names the
// declaration, because a garbage collection can free a tree before the report.
struct ForeignUse {
    unsigned uid = 0;
    Place place;
    std::string entity;
};

using IncludeCallback = void (*)(cpp_reader*, location_t, const unsigned char*, const char*, int, const cpp_token**);
using MacroCallback = void (*)(cpp_reader*, location_t, cpp_hashnode*);
using FileChangeCallback = void (*)(cpp_reader*, const line_map_ordinary*);

// The library classes of a type for each use: the type of a parameter, or
// each other use.  An admit row with the restriction `parameters` admits its
// class only as the type of a parameter.
enum class Use : std::uint8_t {
    other,
    parameter,
};

// The state of one translation unit.
struct State {
    std::string plugin_name;
    std::string root;  // the real path of the source root, without a final '/'
    std::string build;  // the real path of the build directory, or empty
    // The header of include/ of the argument sentinel, relative to the root,
    // or empty, and the real path of the main file of the unit (the sentinel).
    std::string sentinel;
    std::string main_real;
    // Each header of include/ that the list of the argument not-standalone
    // names, relative to the root, such as include/crucible/ledger/ProbeSupport.h
    // (the sentinel).
    std::unordered_set<std::string> not_standalone_headers;
    bool was_reported = false;
    RuleTable table;

    std::string out_dir;
    std::string stamps_dir;
    std::string stamp;
    bool is_error_mode = false;
    // The threshold of the rule padded-list (the argument padded-list-limit of
    // plugin.cpp): a list of more elements than it gives a line, and a list of
    // fewer or the same number gives none (declaration.cpp, the rule
    // padded-list).
    std::uint64_t padded_list_limit = 0;
    // The most calls that the walk of the origins of one body can read (the argument
    // call-reads-limit of plugin.cpp), or 0 for no bound.
    std::uint64_t call_reads_limit = 0;
    // The most loans that the walk of the live borrows of one body can make (the argument
    // loans-limit of plugin.cpp), or 0 for no bound.
    std::uint64_t loans_limit = 0;

    // One entry for each real path.  The empty path holds the entry of each
    // scratch buffer.  A node of an unordered map keeps its address, so the
    // pointers of `files` and `unclassified` stay valid.
    std::unordered_map<std::string, FileEntry> entries;
    std::unordered_map<const char*, const FileEntry*> files;  // by the file name of a line map
    std::vector<const FileEntry*> unclassified;
    std::vector<Finding> findings;
    std::unordered_set<std::string> finding_keys;
    std::vector<Region> regions;

    // The waiting checks: the findings of the check in progress, or null, and
    // whether the front end parsed the unit.
    std::vector<HeldFinding>* held_findings = nullptr;
    bool is_unit_parsed = false;

    // The admit row of each name entry, and of each header entry by its name.
    std::unordered_map<std::string, const AdmitRow*> admitted_names;
    std::unordered_map<std::string, const AdmitRow*> admitted_headers;
    // The admit row of each file that an #include of an admitted header
    // entered, by its real path, and the row of the last directive when it
    // names an admitted header.
    std::unordered_map<std::string, const AdmitRow*> admitted_header_paths;
    const AdmitRow* admitted_header_pending = nullptr;

    // The include rules.
    IncludeCallback previous_include = nullptr;
    PendingInclude pending;
    // The include closure (include.cpp, the seals): each directive whose
    // target the plugin knows, and each reference to a declaration of a
    // sealed namespace.
    std::vector<IncludeEdge> include_edges;
    std::vector<SealedReference> sealed_references;
    // The door admission (the door admission): for each source file of the
    // unit that a door row names as its owner, the target of each include of
    // its own door header.  In a unit whose main file is such a door, each
    // directive of a header of the C library by its includer, and the
    // closure of the door headers of each door file.
    std::unordered_map<const FileEntry*, std::vector<const FileEntry*>> door_entries;
    std::unordered_map<const FileEntry*, std::vector<LibraryInclude>> library_includes;
    std::size_t library_include_count = 0;
    std::unordered_map<const FileEntry*, DoorClosure> door_closures;
    bool is_door_unit_known = false;
    bool is_door_unit = false;
    // The facts of each top namespace that a reference named.  The key is a
    // tree, so the collection hook clears the cache.
    std::unordered_map<tree, TopFacts> top_facts;

    // The unit facts (unit.cpp): the command line defines
    // CRUCIBLE_CONTRACT_SEMANTIC_IGNORE, and the DECL_UID of each function
    // whose optimize options the plugin read.
    bool is_ignore_defined = false;
    std::unordered_set<unsigned> optimized_functions;

    // The foreign symbols: the DECL_UID of each function and variable of C
    // language linkage that the unit defines, and each use in a quarantined
    // file of such a symbol that a file of the root declares.  The report
    // judges each use when it knows each definition of the unit.
    std::unordered_set<unsigned> defined_c_symbols;
    std::vector<ForeignUse> foreign_uses;

    // The provenance: the callback of the front end, the start of the main
    // file, and the location of the last #include directive, which the entry
    // of its target follows.
    FileChangeCallback previous_file_change = nullptr;
    bool is_main_started = false;
    location_t include_directive = UNKNOWN_LOCATION;

    // The expansions of assert.
    MacroCallback previous_used = nullptr;

    // The family declaration property (declaration.cpp, the family).
    // DECL_UID keys the facts of a body that PLUGIN_PRE_GENERICIZE reads,
    // because a garbage collection can free a tree before the walk.
    std::unordered_set<unsigned> defined_functions;  // each mint that the unit defines
    std::unordered_set<unsigned> projection_bodies;  // each mint whose body is a borrow projection

    // Caches keyed by tree.  A garbage collection can free a tree and reuse
    // its address, so each collection clears them.  Nothing depends on them
    // for correctness: a finding is recorded one time for each place.
    // The first three hold one map for each Use.  A type walk visits each
    // type one time with these maps, also when a type tree shares its
    // subtrees, so a walk stays linear in the distinct types.
    std::unordered_map<tree, LibraryClasses> library_class_of[2];
    // The answers in a file of the language, which has admit rows of its own.
    std::unordered_map<const FileEntry*, std::unordered_map<tree, LibraryClasses>> language_class_of[2];
    std::unordered_map<tree, const AdmitRow*> admitting_row_of[2];
    // The answer of unnamed_bit_parts (library.cpp) for each class and union.
    std::unordered_map<tree, std::uint8_t> unnamed_bit_parts_of;
    // The locations of the local variables that a placeholder declares in
    // each function pattern (declaration.cpp, placeholder_locals_of).
    std::unordered_map<tree, std::unordered_set<location_t>> placeholder_locals;
    std::unordered_map<tree, bool> default_argument_of;
    // The declarations that a walk read.  After a clear, a later walk reads a
    // declaration again and gives the same findings.  Only the event of a body
    // keeps the facts of a door (expression.cpp, the grants), and each body
    // has one such event, so a second walk adds no fact.
    std::unordered_set<tree> walked;
    // The trees that the walk of the contract rule visited.
    std::unordered_set<tree> contract_walked;
};

inline State state;

// ── Paths and places ────────────────────────────────────────────────────

inline bool has_prefix(const std::string& text, const std::string& prefix) {
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

inline std::string real_path(const char* path) {
    std::string resolved(PATH_MAX + 1, '\0');
    if (::realpath(path, resolved.data()) == nullptr) {
        return {};
    }
    resolved.resize(std::strlen(resolved.c_str()));
    return resolved;
}

// A path of a row holds a file: a directory holds each file under it, and a
// file path holds that file only.
inline bool row_holds(const std::string& path, const std::string& relative) {
    return !path.empty() && path.back() == '/' ? has_prefix(relative, path) : relative == path;
}

// stamps.cpp: load_local_rows() reads the local rows that the file ENTRY can use
// into the table (the local rows).  The entry has its two paths, and no class
// yet.  set_local_layers() gives the entry the layer of the local layer row
// and of the local language row of the file.  Such a row names the file itself,
// so no path of a global row is longer.
void load_local_rows(FileEntry& entry);
void set_local_layers(FileEntry& entry);

// The class and the layer of a file of the root or of the build directory.
// The longest path decides.  Complexity: O(rows).
inline void classify_by_table(FileEntry& entry) {
    load_local_rows(entry);
    std::size_t best_length = 0;
    bool is_found = false;
    for (std::size_t index = 0; index < state.table.layers.size(); ++index) {
        for (const std::string& path : state.table.layers[index].paths) {
            if (row_holds(path, entry.relative) && (!is_found || path.size() > best_length)) {
                entry.file_class = FileClass::base;
                entry.layer = static_cast<int>(index);
                best_length = path.size();
                is_found = true;
            }
        }
    }
    for (const std::string& path : state.table.quarantines) {
        if (row_holds(path, entry.relative) && (!is_found || path.size() > best_length)) {
            entry.file_class = FileClass::quarantined;
            entry.layer = -1;
            best_length = path.size();
            is_found = true;
        }
    }
    for (const ExemptRow& row : state.table.exempts) {
        for (const std::string& path : row.paths) {
            if (row_holds(path, entry.relative) && (!is_found || path.size() > best_length)) {
                entry.file_class = FileClass::exempt;
                entry.layer = -1;
                best_length = path.size();
                is_found = true;
            }
        }
    }
    if (!is_found) {
        entry.file_class = FileClass::unclassified;
    }
    std::size_t language_length = 0;
    for (const LanguageRow& row : state.table.languages) {
        for (const std::string& path : row.paths) {
            if (entry.file_class == FileClass::base && row_holds(path, entry.relative)
                && path.size() > language_length) {
                entry.language_layer = row.layer;
                language_length = path.size();
            }
        }
    }
    set_local_layers(entry);
    for (const GrantRow& grant : state.table.grants) {
        if (grant.file == entry.relative) {
            entry.grant = &grant;
        }
        for (const std::string& door : grant.doors) {
            if (door == entry.relative) {
                entry.grant_door = &grant;
            }
        }
    }
    entry.is_sentinel =
        entry.file_class == FileClass::base
        && ((!state.sentinel.empty() && entry.relative == state.sentinel) || entry.real == state.main_real);
    entry.cannot_compile_alone = state.not_standalone_headers.count(entry.relative) != 0;
}

// True when RESOLVED is a file of the build directory.  A build directory that
// holds the source root, or is the root, names no generated file, because
// each file of the root would be one.
inline bool is_build_file(const std::string& resolved) {
    return !state.build.empty() && !resolved.empty() && has_prefix(resolved, state.build + "/")
        && !has_prefix(state.root + "/", state.build + "/");
}

// The entry of one real path, made and kept on the first request.  The first
// request also resolves the main file of the unit, so classify_by_table knows
// the base main file (the sentinel).
inline const FileEntry& entry_of_real_path(const std::string& resolved) {
    auto found = state.entries.find(resolved);
    if (found != state.entries.end()) {
        return found->second;
    }
    if (state.main_real.empty() && main_input_filename != nullptr) {
        state.main_real = real_path(main_input_filename);
    }
    FileEntry entry;
    entry.real = resolved;
    if (is_build_file(resolved)) {
        entry.relative = std::string(kBuildPrefix) + resolved.substr(state.build.size() + 1);
        classify_by_table(entry);
    } else if (!resolved.empty() && has_prefix(resolved, state.root + "/")) {
        entry.relative = resolved.substr(state.root.size() + 1);
        classify_by_table(entry);
    }
    const FileEntry& stored = state.entries.emplace(resolved, std::move(entry)).first->second;
    if (stored.file_class == FileClass::unclassified) {
        state.unclassified.push_back(&stored);
    }
    return stored;
}

// The entry of the file name FILE.  The line map keeps one name string for
// each file, and successive calls usually ask one file, so the last name and
// its entry answer most calls before the map does.  An entry stays in
// state.entries to the end of the unit, so the last entry stays valid.
inline const FileEntry& classify_file(const char* file) {
    static const char* last_name = nullptr;
    static const FileEntry* last_entry = nullptr;
    if (file != nullptr && file == last_name) {
        return *last_entry;
    }
    const FileEntry* entry = nullptr;
    auto found = state.files.find(file);
    if (found != state.files.end()) {
        entry = found->second;
    } else {
        std::string resolved = file != nullptr ? real_path(file) : std::string{};
        entry = &entry_of_real_path(resolved);
        state.files.emplace(file, entry);
    }
    if (file != nullptr) {
        last_name = file;
        last_entry = entry;
    }
    return *entry;
}

// True when the token at LOCATION is spelled in a library file: a file outside
// the source root, also a header that -I names and no system flag marks, such
// as the header of a third-party library.  A file under the root is never a
// library file: -isystem and #pragma GCC system_header do not make it one, so
// the rules and the walks read it as each other file of the tree.  A scratch
// buffer, <built-in> and <command-line> have no real path, and they are
// library files only in a system header, so a token that a macro of the tree
// pastes stays a token of the tree.
inline bool in_library_file_at(location_t location) {
    const line_map_ordinary* map = nullptr;
    linemap_resolve_location(line_table, location, LRK_SPELLING_LOCATION, &map);
    const char* file = map != nullptr ? ORDINARY_MAP_FILE_NAME(map) : nullptr;
    const FileEntry* entry = file != nullptr ? &classify_file(file) : nullptr;
    if (entry != nullptr && entry->file_class == FileClass::outside && !entry->real.empty()) {
        return true;
    }
    return (entry == nullptr || entry->file_class == FileClass::outside) && in_system_header_at(location);
}

// The place of a location is its spelling location.  When the file that
// spells it owns no place in SCOPE, as a system header owns none, the place is
// the expansion point of that macro, one level at a time.  A macro of fixy
// therefore owns what it spells, and a quarantined file owns each system macro
// that it uses.  An unclassified file owns a place only in the scope of the
// tree.
inline Place find_place(location_t location, Scope scope) {
    Place place;
    location_t current = location;
    for (int depth = 0; depth < kMacroDepth; ++depth) {
        location_t spelled = linemap_resolve_location(line_table, current, LRK_SPELLING_LOCATION, nullptr);
        expanded_location where = expand_location(spelled);
        if (where.file != nullptr) {
            const FileEntry& entry = classify_file(where.file);
            if (owns_place(entry.file_class, scope)) {
                place.file_class = entry.file_class;
                place.file = &entry;
                place.line = where.line;
                place.column = where.column;
                place.spelling = spelled;
                return place;
            }
        }
        if (!linemap_location_from_macro_expansion_p(line_table, current)) {
            return place;
        }
        const line_map* map = linemap_lookup(line_table, current);
        current = linemap_unwind_toward_expansion(line_table, current, &map);
    }
    return place;
}

// The place of LOCATION in SCOPE (find_place).  Several rules ask the place of
// one location, one after the other, so a table keeps the last answers.  The
// line map gives a location one meaning for the whole unit, and so does the
// class of a file, so an answer stays right.  Complexity: constant for a kept
// answer.
inline Place place_of(location_t location, Scope scope) {
    struct KeptPlace {
        location_t location = UNKNOWN_LOCATION;
        Place place;
    };
    constexpr unsigned kIndexBits = 10;
    static std::array<std::array<KeptPlace, std::size_t{1} << kIndexBits>, 2> kept_places;
    if (location <= BUILTINS_LOCATION) {
        return Place{};
    }
    std::uint64_t const mixed = static_cast<std::uint64_t>(location) * 0x9E3779B97F4A7C15U;
    KeptPlace& kept = kept_places[static_cast<std::size_t>(scope)][mixed >> (64U - kIndexBits)];
    if (kept.location != location) {
        kept = KeptPlace{location, find_place(location, scope)};
    }
    return kept.place;
}

// The place of the expansion point of LOCATION: the place where the outermost
// macro that holds LOCATION is expanded, or the place of LOCATION outside each
// macro.  A declaration that a macro writes then counts in the file that
// expands the macro.  The place has no file when the file of the point owns no
// place in the scope quarantine.
inline Place expansion_place(location_t location) {
    return place_of(linemap_resolve_location(line_table, location, LRK_MACRO_EXPANSION_POINT, nullptr),
                    Scope::quarantine);
}

// True when the use at LOCATION is a use of DECL that its door admits (the
// door admission): the use is in a door file, and the file of DECL is in the
// include closure of a door header that the file owns (include.cpp).
bool is_door_admitted(location_t location, tree decl);

// True when the front end gave DECL no type after an error.  The walks of the
// end of a unit also run after a compile error (the hooks of the unit of
// plugin.cpp), and they skip such a declaration.
inline bool is_erroneous_decl(tree decl) {
    return decl == error_mark_node || (DECL_P(decl) && TREE_TYPE(decl) == error_mark_node);
}

inline bool is_quarantined(location_t location) {
    return place_of(location, Scope::quarantine).file_class == FileClass::quarantined;
}

// True when the rule of the library names reads ENTRY with the admit rows of
// the language: a file of the language, and a base file in its sentinel unit
// (the base kinds).  is_sentinel holds only for a base file.
inline bool is_read_as_language(const FileEntry& entry) { return entry.language_layer >= 0 || entry.is_sentinel; }

// The file that holds PLACE when the rule of the library names reads it with
// the admit rows of the language (is_read_as_language), or null.
inline const FileEntry* language_of(const Place& place) {
    return place.file != nullptr && is_read_as_language(*place.file) ? place.file : nullptr;
}

// The file of language_of that holds the place of LOCATION, or null.
inline const FileEntry* language_file_of(location_t location) {
    return language_of(place_of(location, Scope::quarantine));
}

// The kind of a finding of the rule of the library names at PLACE: KIND in a
// file of the language and in a quarantined file, and its base kind in each
// other base file (the base kinds).
inline Kind language_kind(Kind kind, const Place& place) {
    if (place.file == nullptr || place.file->file_class != FileClass::base || place.file->language_layer >= 0) {
        return kind;
    }
    switch (kind) {
        case Kind::std_entity:
            return Kind::base_std_entity;
        case Kind::std_object:
            return Kind::base_std_object;
        case Kind::c_library_object:
            return Kind::base_c_library_object;
        case Kind::c_library_call:
            return Kind::base_c_library_call;
        default:
            return kind;
    }
}

// True when the walks of the declarations and of the bodies read the file of
// PLACE in this unit: a quarantined file, a file of the language, and a base
// file in its sentinel unit (the sentinel).
inline bool is_walked_file(const Place& place) {
    return place.file_class == FileClass::quarantined || language_of(place) != nullptr;
}

// A walked file gets a walk.  A declaration that a macro expansion makes can
// hold tokens that a quarantined file spells, even when the name token is
// spelled elsewhere.  PLACE is the place of LOCATION in the scope quarantine.
inline bool is_worth_a_walk_at(const Place& place, location_t location) {
    return is_walked_file(place)
        || (location > BUILTINS_LOCATION && !in_library_file_at(location)
            && linemap_location_from_macro_expansion_p(line_table, location));
}

inline bool is_worth_a_walk(location_t location) {
    return is_worth_a_walk_at(place_of(location, Scope::quarantine), location);
}

// True when a finding of a rule with a base scope counts at PLACE in this
// unit: in a quarantined file, and in a base file only in its sentinel unit
// (the sentinel).
inline bool counts_in_unit(const Place& place) {
    return place.file_class == FileClass::quarantined
        || (place.file_class == FileClass::base && place.file != nullptr && place.file->is_sentinel);
}

// ── The record of a finding ─────────────────────────────────────────────

// The key of a finding in the set of the findings of the unit.
inline std::string finding_key(Kind kind, const AdmitRow* pending, const Place& place, const std::string& entity) {
    std::string kind_spelling = pending != nullptr ? pending->pending_kind : std::string(kind_name(kind));
    std::string column = kind == Kind::member_splice ? std::string{} : ':' + std::to_string(place.column);
    return kind_spelling + ' ' + place.file->relative + ':' + std::to_string(place.line) + column
         + (is_name_kind(kind) ? ' ' + entity : std::string{});
}

// True when the unit has a finding of the kind at the place.  A check asks this before it
// prints the entity of a second finding, which add_finding drops.  A kind whose key holds the
// entity gives false.
inline bool has_finding_at(Kind kind, const Place& place) {
    return !is_name_kind(kind) && state.finding_keys.count(finding_key(kind, nullptr, place, {})) != 0;
}

// One finding for each kind and place.  Two names at one place, such as a type
// and its member function in one expression, are two findings, and so are two
// headers that one place includes (is_name_kind).  PENDING is the admit row of
// a finding of the kind replace-pending, or null.  The finding of a check in
// progress waits for the end of that check (the waiting checks).  A place that
// no file of the scope owns has no line in a report, so it gives no finding.
// One member splice reaches the plugin two times, through the splice event at
// its opening bracket and through the SPLICE_EXPR of the body at its closing
// bracket.  So the key of a member splice holds its line and no column, and the
// finding keeps the column of the first report.
inline void add_finding(Kind kind, const AdmitRow* pending, const Place& place, const std::string& entity) {
    if (place.file == nullptr) {
        return;
    }
    if (state.held_findings != nullptr) {
        state.held_findings->push_back(HeldFinding{kind, pending, place, entity});
        return;
    }
    if (!state.finding_keys.insert(finding_key(kind, pending, place, entity)).second) {
        return;
    }
    Finding finding;
    finding.kind = kind;
    finding.pending = pending;
    finding.file = place.file;
    finding.line = place.line;
    finding.column = place.column;
    finding.spelling = place.spelling;
    finding.entity = entity;
    state.findings.push_back(std::move(finding));
}

// ── The waiting checks ──────────────────────────────────────────────────

// A check of a class, of an object or of a type of a body reads the classes that
// a type reaches.  A class behind a pointer or in a type argument can be
// incomplete at that time, and the unit can complete it later.  Such a check is
// open, and it waits: it holds its findings, and the end of the unit runs it
// again, where each class that the unit completes is complete (plugin.cpp,
// run_waiting_checks).  Only the last run gives the findings.

// The trees that a check reads: a class, a declaration or a type, and the
// function that holds it, or null.  A check holds each other tree that it reads
// through them.
struct CheckSubject {
    tree subject = NULL_TREE;
    tree function = NULL_TREE;
};

// Runs CHECK about SUBJECT, and runs it again at the end of the unit when it is
// open.  CHECK holds its facts by value.  A check that runs inside another check
// waits by itself.
void check_or_wait(CheckSubject subject, const std::function<void()>& check);

// Calls ASK, and returns true when ASK reached a part that it cannot read.  The
// check in progress does not wait for that part.
template <typename Ask>
bool is_open_question(Ask ask) {
    unsigned const outer_parts = std::exchange(unread_parts, 0U);
    ask();
    return std::exchange(unread_parts, outer_parts) != 0;
}

// Runs CHECK about SUBJECT at the end of the unit.
void check_at_end(CheckSubject subject, std::function<void()> check);

// The copy of a body that waits, for a family whose tables hold trees of the
// body (the kept bodies of plugin.cpp).
struct BodyCopy {
    // Adds the nodes of the body to the twins.
    std::function<void()> add_body;
    // Each node of the body, after add_body, and of each expression that copy_of
    // copied, with its twin in the copy.  A node that the body holds at two places
    // has two twins.
    std::vector<std::pair<tree, tree>> twins;
    // The copy of an expression that is no part of the body, or of a local or a
    // parameter, with the locals and the parameters of the copy.  The plugin
    // holds it to the end of the unit.
    std::function<tree(tree)> copy_of;
};

// How a family reads a body.
struct BodyReader {
    // The reading.
    void (*read)(tree function) = nullptr;
    // A reading that takes an open question as each of its answers at once, or
    // null.  It returns true when an answer can give a fact.  A wide reading with
    // no finding and no fact shows that no answer gives one.
    bool (*read_wide)(tree function) = nullptr;
    // Keeps the facts of the body that the family holds in tables of its own
    // with the copy, or null.
    void (*keep_facts)(tree function, BodyCopy& copy) = nullptr;
};

// Reads the body of FUNCTION with READER, at PLUGIN_PRE_GENERICIZE.  An open
// reading waits too, unless a wide reading shows that no answer matters.  The
// front end changes the body in place after that event, so the plugin keeps a
// copy of the body as it is there.  The end of the unit gives the copy to
// FUNCTION and reads it again (plugin.cpp, the kept bodies).  Returns true when
// the reading waits.
bool read_or_keep_body(tree function, const BodyReader& reader);

// Gives each node of BODY, the saved tree of a function, to VISIT, a callback
// of cp_walk_tree, with DATA.  The order is the one of
// cp_walk_tree_without_duplicates: a node comes before its operands, and it
// comes one time.  VISIT gets no type and no node below one: the build refuses
// an array with a bound of the run time, so a type holds no call that runs.
// VISIT must leave out no other node and change no tree, so it sees what a walk
// of its own gives.  The first result of VISIT that is not null ends the visit,
// and the function returns it.  Several rules read each node of each body, so
// the first call for a body walks it and keeps the list of its nodes for the
// later calls in the same event.  Complexity: linear in the nodes of the body.
tree visit_body(tree body, walk_tree_fn visit, void* data);

// True in a check or a reading that the end of the unit runs again.  A check
// that records a fact in a table of its own records none then.  The count of
// the unread parts rises at each part that the run cannot read, so the answer
// can change from false to true in the middle of a run, and it is final only
// after the last question of the run.  So a caller asks at the end of its run,
// after each question: read_body of escape.cpp after the walk of the
// parameters, and read_body of live.cpp after read_live.
inline bool is_run_again() { return unread_parts != 0 && !state.is_unit_parsed; }

// The macro assert of a system header outside the root.  A file under the
// root that marks itself as a system header and defines assert does not hide
// the tokens of its definition.
inline bool is_system_assert(cpp_hashnode* node) {
    if (node == nullptr || !cpp_user_macro_p(node) || node->value.macro == nullptr || !node->value.macro->syshdr
        || std::strcmp(reinterpret_cast<const char*>(NODE_NAME(node)), "assert") != 0) {
        return false;
    }
    expanded_location definition = expand_location(cpp_macro_definition_location(node));
    return definition.file == nullptr || classify_file(definition.file).file_class == FileClass::outside;
}

// True when a macro of a system header spells the token at LOCATION inside an
// expansion of the macro assert of a system header.  The finding
// assert-expansion stands for each such token, such as __assert_fail or
// __builtin_FILE.  A token of the condition is spelled where assert is used,
// so it stays a finding.  Complexity: O(depth of the macro expansion).
inline bool is_inside_system_assert(location_t location) {
    if (!linemap_location_from_macro_expansion_p(line_table, location)
        || !in_library_file_at(linemap_resolve_location(line_table, location, LRK_SPELLING_LOCATION, nullptr))) {
        return false;
    }
    location_t current = location;
    for (int depth = 0; depth < kMacroDepth && linemap_location_from_macro_expansion_p(line_table, current); ++depth) {
        const line_map* map = linemap_lookup(line_table, current);
        if (is_system_assert(MACRO_MAP_MACRO(linemap_check_macro(map)))) {
            return true;
        }
        current = linemap_unwind_toward_expansion(line_table, current, &map);
    }
    return false;
}

// The place where a different quarantined file expands a macro whose body
// spells the token at LOCATION, when PLACE, the place of the token, is in a
// quarantined file.  A finding in the body of a macro of a quarantined file
// also counts at each place that expands the macro in another quarantined
// file, so a new expansion in a new file is a new finding.  A token of a macro
// argument stands in the file that expands the macro, and it gets no second
// place.  The result has no file when there is no such place.
inline Place expansion_place_of(location_t location, const Place& place) {
    if (place.file_class != FileClass::quarantined || !linemap_location_from_macro_expansion_p(line_table, location)) {
        return Place{};
    }
    Place expansion = expansion_place(location);
    if (expansion.file_class != FileClass::quarantined || expansion.file == place.file) {
        return Place{};
    }
    return expansion;
}

// True when TYPE is long double or a complex long double, with each
// cv-qualifier (the kind long-double).
inline bool is_long_double(tree type) {
    if (type != NULL_TREE && TREE_CODE(type) == COMPLEX_TYPE) {
        type = TREE_TYPE(type);
    }
    return type != NULL_TREE && TREE_CODE(type) == REAL_TYPE && TYPE_MAIN_VARIANT(type) == long_double_type_node;
}

// True when TYPE is long double, also through a pointer, a reference and an
// array (the kind long-double).  Complexity: one step for each level of the
// type, at most kTypeDepth.
inline bool holds_long_double(tree type) {
    for (int depth = 0; depth < kTypeDepth && type != NULL_TREE; ++depth) {
        if (TREE_CODE(type) != POINTER_TYPE && TREE_CODE(type) != REFERENCE_TYPE && TREE_CODE(type) != ARRAY_TYPE) {
            return is_long_double(type);
        }
        type = TREE_TYPE(type);
    }
    return false;
}

// A finding of the quarantine rule, at a place in a quarantined file, and at
// each place that expands the macro of the place in another quarantined file
// (expansion_place_of).
inline void record(Kind kind, location_t location, const std::string& entity) {
    if (is_inside_system_assert(location)) {
        return;
    }
    Place place = place_of(location, Scope::quarantine);
    if (place.file_class == FileClass::quarantined) {
        add_finding(kind, nullptr, place, entity);
        if (Place expansion = expansion_place_of(location, place); expansion.file != nullptr) {
            add_finding(kind, nullptr, expansion, entity);
        }
    }
}

// A finding of the rule of the library names: a use of a library entity that
// no admit row admits, or that a row with `until` admits.  It counts in a
// quarantined file and in each file of language_of, with the base kind in a
// base file that is no file of the language (the base kinds).  Each other kind
// is no finding in a base file, because the base holds the raw pointers, the
// arrays and the builtins of its families.  The caller decides the admission
// with the admit rows of the file that holds LOCATION, and a finding of a
// quarantined file also counts at each place of expansion_place_of.  PENDING
// is the admit row of a finding of the kind replace-pending, or null.
inline void record_library_kind(Kind kind, const AdmitRow* pending, location_t location, const std::string& entity) {
    if (is_inside_system_assert(location)) {
        return;
    }
    Place place = place_of(location, Scope::quarantine);
    if (place.file_class == FileClass::quarantined || language_of(place) != nullptr) {
        add_finding(language_kind(kind, place), pending, place, entity);
        if (Place expansion = expansion_place_of(location, place); expansion.file != nullptr) {
            add_finding(kind, pending, expansion, entity);
        }
    }
}

inline void record_library(Kind kind, location_t location, const std::string& entity) {
    record_library_kind(kind, nullptr, location, entity);
}

// A use of ENTITY that ROW admits with `until FAMILY`.
inline void record_pending(const AdmitRow& row, location_t location, const std::string& entity) {
    record_library_kind(Kind::replace_pending, &row, location, entity);
}

// A finding of the rule for the type of a declaration.  LANGUAGE is null in a
// quarantined file, and names the file of language_of that holds the
// declaration otherwise.
inline void record_declared(Kind kind, location_t location, const std::string& entity, const FileEntry* language) {
    if (language == nullptr) {
        record(kind, location, entity);
        return;
    }
    if (is_inside_system_assert(location)) {
        return;
    }
    Place place = place_of(location, Scope::quarantine);
    if (place.file == language) {
        add_finding(language_kind(kind, place), nullptr, place, entity);
    }
}

// ── The macros ──────────────────────────────────────────────────────────

// The value of the object-like macro NAME, through each macro that its one
// token names, as libcpp holds it.  The families expression shape and owner
// read the number of a system call from its macro SYS_NAME this way.
// Complexity: O(depth of the chain), at most 8 macros.
inline bool macro_number(const std::string& name, int depth, long long& number) {
    if (depth > 8
        || !cpp_defined(parse_in, reinterpret_cast<const unsigned char*>(name.c_str()),
                        static_cast<int>(name.size()))) {
        return false;
    }
    cpp_hashnode* node =
        cpp_lookup(parse_in, reinterpret_cast<const unsigned char*>(name.c_str()), static_cast<unsigned>(name.size()));
    if (node == nullptr || !cpp_user_macro_p(node) || node->value.macro == nullptr) {
        return false;
    }
    const cpp_macro* macro = node->value.macro;
    if (macro->fun_like || macro->kind != cmk_macro || macro->count != 1) {
        return false;
    }
    const cpp_token& token = macro->exp.tokens[0];
    if (token.type == CPP_NAME) {
        return macro_number(reinterpret_cast<const char*>(NODE_NAME(token.val.node.node)), depth + 1, number);
    }
    if (token.type != CPP_NUMBER || token.val.str.len == 0) {
        return false;
    }
    long long value = 0;
    for (unsigned index = 0; index < token.val.str.len; ++index) {
        unsigned char digit = token.val.str.text[index];
        if (digit < '0' || digit > '9' || value > (LLONG_MAX - 9) / 10) {
            return false;
        }
        value = value * 10 + (digit - '0');
    }
    number = value;
    return true;
}

// ── The interface of each source ────────────────────────────────────────

// rule_table.cpp: reads the rule table at PATH into state.table.  Returns
// false after an error.
bool load_rule_table(const std::string& path);
// rule_table.cpp: reads the list of the headers that cannot compile alone at
// PATH into state.not_standalone_headers (the sentinel).  Returns false after
// an error.
bool load_not_standalone(const std::string& path);
// rule_table.cpp: reads the count rows of the ledger of each counted rule
// (is_counted_line_rule) under the source root, and gives each one above zero
// to add_counted_kind() (the counted lines of plugin.cpp).  A tree with no such
// ledger has no row.  Returns false after an error.
bool load_counted_rows();

// stamps.cpp: the files that `loop stamps` writes for the plugin.
// load_local_rows_of() reads local.txt when no file of the unit has to spell
// the name of DECL (the local rows).  Each reader of the home rows and of the
// witness rows calls it before a question about DECL.
void load_local_rows_of(tree decl);
// The mode of the file ENTRY, from its mode stamp, or from the enforce rows and
// the count rows when it has none.
const FileMode& mode_of(const FileEntry& entry);
// Records that a ledger counts the kind KIND, as RULE:KIND, for the directory or
// the file PATH (mode_of).
void add_counted_kind(const std::string& path, const std::string& kind);
// The path of the mode stamp of the file ENTRY.
std::string mode_stamp_of(const FileEntry& entry);
// Adds the file at PATH to the dependency file of the unit.
void add_dependency(const std::string& path);
// Appends the bytes of the file at PATH to TEXT.  Returns false, with no
// error, when the file cannot be read.
bool read_file(const std::string& path, std::string& text);

// The line LINE of the source file FILE, with no end of a line, as the disk
// holds it.  A null address when the plugin cannot read the file, or when the
// file has no such line.  The plugin reads each file one time and keeps its
// text to the end of the compile, so the view stays valid.  The file cache of
// GCC reads a file again from its start for a line before the last ones, and
// the events of a unit go from file to file.  Complexity: O(1) after the read
// of the file.
std::string_view source_line(const char* file, int line);
// The directory of a path relative to the root, with '/' at its end, as the
// key of a ledger row (directory_of of assay.guard.engines.plugin.quarantine).
// A file at the root has the directory "./".
std::string directory_of(const std::string& relative);

// regions.cpp: the opt-out regions.
inline constexpr char kBeginMacro[] = "CRUCIBLE_I_KNOW_WHAT_IM_DOING";
inline constexpr char kEndMacro[] = "CRUCIBLE_END_I_KNOW_WHAT_IM_DOING";
void register_regions(const char* plugin_name);
bool is_opted_out(const Finding& finding);
void explain_unnamed_cover(const Finding& finding);
void report_open_regions();

// plugin.cpp: the vocabulary of the base that each rule reads.
// annotation_class() gives the class of the P3394 annotation ATTRIBUTE, or
// null when ATTRIBUTE is no annotation.  GCC keeps an annotation as an
// attribute that annotation_p() accepts, and the value of the attribute has
// the type of the annotation, with a const qualifier.
// carries_base_annotation() is true when ATTRIBUTES hold an annotation of the
// class foundation::SPACE::NAME, or of foundation::NAME when SPACE is null.
// function_carries_base_annotation() is true when FUNCTION carries such an
// annotation, or the pattern of its template or of its most general template
// does, as the pattern of a member template of a class template does.  Each
// is linear in the attributes.  is_std_move_cast() is true for std::move,
// std::forward, std::move_if_noexcept and std::forward_like, and
// is_std_as_const() for std::as_const.
tree annotation_class(tree attribute);
bool carries_base_annotation(tree attributes, tree name, tree space);
// borrow_target() gives the target of a borrow class: the type that the
// statement of its refers, refers_unique or refers_deep mark of
// foundation/Transfer.h names, as refers_deep{^^T} names T, or else its first type
// argument, or null for a class with no refers mark.  The target keeps its
// qualifiers, so a walk of the paths that are not const stops at a Ref of a const
// object.  A statement that names no type, or the unknown type of an unresolved
// overloaded function, gives the first type argument too.  Complexity: linear in
// the attributes of the class.
tree borrow_target(tree type);

// The type arguments that a class owns, from its annotation by_arguments of
// include/foundation/Transfer.h: each type argument when the annotation names
// no position, or one bit for each named position.  A position is the index
// in the flat list of the type and value arguments, where each argument of a
// pack counts as one, and a template argument that is a template counts as
// none, as in the header.  owned_positions() reads the positions from the
// template arguments of the class of the annotation, so it reads no evaluated
// value, and it trusts the mark of each class.  A rule that reads no member of an
// owner asks is_of_base_namespace() first.  visit_owned_arguments() calls
// VISIT with each type argument of TYPE that OWNED names.  Each is linear in
// the attributes or the template arguments.
struct OwnedPositions {
    bool is_stated = false;
    bool is_each = false;
    std::uint64_t positions = 0;

    // True when the class owns the argument at POSITION.
    bool owns(int position) const {
        return is_stated && (is_each || (position >= 0 && position < 64 && ((positions >> position) & 1U) != 0));
    }

    // The owner of its first type argument, as a cell of a payload is.
    static OwnedPositions first() { return OwnedPositions{true, false, 1}; }
    // The owner of each type argument, as an owner on OwnerCore is.
    static OwnedPositions each() { return OwnedPositions{true, true, 0}; }
};
OwnedPositions owned_positions(tree type);

template <typename Visit>
void visit_owned_arguments(tree type, OwnedPositions owned, Visit visit) {
    tree info = owned.is_stated && CLASS_TYPE_P(type) ? CLASSTYPE_TEMPLATE_INFO(type) : NULL_TREE;
    tree arguments = info != NULL_TREE ? INNERMOST_TEMPLATE_ARGS(TI_ARGS(info)) : NULL_TREE;
    int position = 0;
    for (int index = 0; arguments != NULL_TREE && index < TREE_VEC_LENGTH(arguments); ++index) {
        tree argument = TREE_VEC_ELT(arguments, index);
        tree pack = argument != NULL_TREE && ARGUMENT_PACK_P(argument) ? ARGUMENT_PACK_ARGS(argument) : NULL_TREE;
        int const count = pack != NULL_TREE ? TREE_VEC_LENGTH(pack) : 1;
        for (int element = 0; element < count; ++element) {
            tree each = pack != NULL_TREE ? TREE_VEC_ELT(pack, element) : argument;
            // A template argument that is a template has no position.
            if (each == NULL_TREE || TREE_CODE(each) == TEMPLATE_DECL || TREE_CODE(each) == TEMPLATE_TEMPLATE_PARM) {
                continue;
            }
            if (TYPE_P(each) && owned.owns(position)) {
                visit(each);
            }
            ++position;
        }
    }
}

// Calls VISIT with each type argument of the class TYPE, also each type of a
// pack.  A pack is a type node of its own (TYPE_ARGUMENT_PACK), and it is no
// class, so a walk that reads it as one type reads none of its types.
// Complexity: linear in the template arguments.
template <typename Visit>
void visit_type_arguments(tree type, Visit visit) {
    tree info = CLASSTYPE_TEMPLATE_INFO(type);
    tree arguments = info != NULL_TREE ? INNERMOST_TEMPLATE_ARGS(TI_ARGS(info)) : NULL_TREE;
    for (int index = 0; arguments != NULL_TREE && index < TREE_VEC_LENGTH(arguments); ++index) {
        tree argument = TREE_VEC_ELT(arguments, index);
        if (argument == NULL_TREE) {
            continue;
        }
        if (TYPE_P(argument) && TREE_CODE(argument) != TYPE_ARGUMENT_PACK) {
            visit(argument);
        } else if (TREE_CODE(argument) == TYPE_ARGUMENT_PACK) {
            tree pack = ARGUMENT_PACK_ARGS(argument);
            for (int item = 0; item < TREE_VEC_LENGTH(pack); ++item) {
                if (TREE_VEC_ELT(pack, item) != NULL_TREE && TYPE_P(TREE_VEC_ELT(pack, item))) {
                    visit(TREE_VEC_ELT(pack, item));
                }
            }
        }
    }
}
bool function_carries_base_annotation(tree function, tree name, tree space);
// The class of the annotation that function_carries_base_annotation() finds, or
// null, so a caller reads its template arguments.
tree function_base_annotation(tree function, tree name, tree space);
bool is_std_move_cast(tree function);
bool is_std_as_const(tree function);

// The most general template of the class TYPE, or null for a class that no
// class template gives.  A member class template of an instance of a class
// template gives the template of its pattern.
inline tree general_template_of(tree type) {
    tree info = type != NULL_TREE && CLASS_TYPE_P(type) ? CLASSTYPE_TEMPLATE_INFO(TYPE_MAIN_VARIANT(type)) : NULL_TREE;
    tree template_decl = info != NULL_TREE ? TI_TEMPLATE(info) : NULL_TREE;
    return template_decl != NULL_TREE && TREE_CODE(template_decl) == TEMPLATE_DECL
             ? most_general_template(template_decl)
             : NULL_TREE;
}

// True when TEMPLATE_DECL is a class template.
inline bool is_class_template(tree template_decl) {
    tree result = TREE_CODE(template_decl) == TEMPLATE_DECL ? DECL_TEMPLATE_RESULT(template_decl) : NULL_TREE;
    return result != NULL_TREE && TREE_CODE(result) == TYPE_DECL && DECL_IMPLICIT_TYPEDEF_P(result)
        && CLASS_TYPE_P(TREE_TYPE(result));
}

// True when DECL stands at the scope of the namespace std or of a namespace
// inside it, such as an inline namespace of a version (the names of the
// standard library).  A member of a class stands at no namespace scope.
// Complexity: linear in the depth of the namespaces.
inline bool is_std_scope(tree decl) {
    for (tree scope = CP_DECL_CONTEXT(decl);
         scope != NULL_TREE && scope != global_namespace && TREE_CODE(scope) == NAMESPACE_DECL;
         scope = CP_DECL_CONTEXT(scope)) {
        if (DECL_NAMESPACE_STD_P(scope)) {
            return true;
        }
    }
    return false;
}

// library.cpp: the names, the library and the admitted list.
enum class Library : std::uint8_t {
    none,
    standard,
    c_library
};
std::string identifier_text(tree identifier);
std::string simple_name(tree decl);
std::string qualified_name(tree decl);
// The text of a type or of a declaration, with each template argument and
// with the name T<DEPTH>_<POSITION> for each template parameter (library.cpp,
// the text of a key).  Each unit prints one text for one type.  The plugin
// prints each type and each declaration of an entity with these two
// functions only.
std::string type_text(tree type);
std::string declaration_text(tree decl);
tree top_namespace(tree decl);
Library library_of(tree decl);
const AdmitRow* admitting_row_of_name(const std::string& name, const FileEntry* language = nullptr);
const AdmitRow* admitting_row(tree decl, Use use = Use::other, tree result = NULL_TREE,
                              const FileEntry* language = nullptr);
bool is_plainly_admitted(const AdmitRow* row);
tree result_of_explicit_arguments(tree function, tree arguments);
bool record_standard_use(tree decl, location_t location, const std::string& entity, Use use = Use::other,
                         tree result = NULL_TREE, const FileEntry* language = nullptr);
LibraryClasses library_class_in(tree type, int depth, Use use = Use::other, const FileEntry* language = nullptr);
LibraryClasses library_class_in_argument(tree argument, int depth, const FileEntry* language = nullptr);
tree library_type_name_in(tree type, int depth, const FileEntry* language = nullptr);
bool is_standard_class(tree type);
void record_pending_class(const LibraryClasses& classes, location_t location, const std::string& suffix = {});
LibraryClasses library_classes_at(tree type, location_t location, Use use, const FileEntry*& language);
void record_named_entities(tree type, location_t location, const FileEntry* language = nullptr);
// Closed tags (library.cpp): register_closed_tags() reads each body for a
// bit copy into a type that holds the tag of a sum, and report_forged_tag()
// gives the error of one such finding that no region opts out.
void register_closed_tags(const char* plugin_name);
void report_forged_tag(const Finding& finding);

// The error of a copy of bytes that writes a part of a word (the partial words of
// library.cpp).
void report_partial_word(const Finding& finding);

// owner.cpp: the family owner, each named reference of the code.
std::string identifier_spelled_at(location_t location);
bool spells_class_at(location_t location, tree class_type);
bool check_builtin_use(tree function, location_t location);
std::string foreign_binding_of(tree decl);
bool has_c_linkage(tree decl);
void check_named(tree named, location_t location, int arguments = -1, tree explicit_arguments = NULL_TREE);
void record_namespace_name(tree ns, const std::string& member, location_t location);
void check_scope_use(tree scope_ref, location_t location);
void check_type_use(tree type, location_t location);
void check_using(tree decl);
// The owner rules (owner.cpp, the owner rows and the claims): each use of an
// entity of an owner row at NODE, and each call of a system call, in the walk
// of a body of FUNCTION, or of an initializer when FUNCTION is null.
void check_owned_node(tree node, location_t location, tree function);
// The declarations of the names of the source (owner.cpp), from the walk of
// the family declaration property (declaration.cpp, the walk): a class, a
// variable or a static data member, a function, and an alias or a typedef.
void check_named_class(tree type);
void check_named_variable(tree decl);
void check_named_function(tree function);
void check_named_alias(tree decl);
void register_owner(const char* plugin_name);
void walk_owner();
// The folded names (owner.cpp): a library name that a walk reads at LOCATION,
// the library names that TYPE spells, and the judgment of each name of the
// parser that no walked name claims, at the end of the walks of the parse
// (the collections).  IS_DECLARATION is
// true for the declared type of a declaration.
void note_walked_decl(tree named, location_t location);
void note_walked_type(tree type, location_t location, bool is_declaration);
void note_walked_identifier(tree identifier, location_t location);
void judge_folded_names();

// declaration.cpp: the family declaration property, the walk of the
// declarations.
enum class Role : std::uint8_t {
    variable,
    member,
    parameter,
    return_value
};
void walk_decltype(tree type, location_t location);
void check_object(tree decl, Role role);
void check_alias(tree decl);
void check_foreign_declaration(tree decl);
void check_signature(tree function, bool is_pattern);
void walk_constraints(tree decl);
void walk_class(tree type, bool is_pattern);
bool is_in_instantiation(tree decl);
void check_instantiation(tree function);
void walk_declarations();
void register_declarations(const char* plugin_name);
std::string function_signature(tree function);
// The error of one finding of the kind thread-bound-static or loan-key-static
// that no region opts out (declaration.cpp, the thread-bound statics and the
// loan-key statics).
void report_static_reach(const Finding& finding);

// True when a rule of each body reads the code of FUNCTION in this unit: an
// instance of a template of a base or a quarantined file in each unit that
// makes it, and each other body of a walked file (is_walked_file).  FUNCTION
// is null at namespace scope, where the place LOCATION decides.  The rules
// binding-hook (binding.cpp), borrow-match (borrow.cpp) and the rules of
// linear.cpp, and the closed tags (library.cpp), read these bodies.  It is the
// one test of a body for each of them.
inline bool is_body_read_here(tree function, location_t location) {
    if (function != NULL_TREE && is_in_instantiation(function)) {
        Place place = place_of(DECL_SOURCE_LOCATION(function), Scope::quarantine);
        return place.file_class == FileClass::base || place.file_class == FileClass::quarantined;
    }
    Place place = place_of(function != NULL_TREE ? DECL_SOURCE_LOCATION(function) : location, Scope::quarantine);
    return place.file != nullptr && is_walked_file(place);
}

// expression.cpp: the family expression shape, the walk of a body, and the
// rules proof-routes and refined-pre-subsumption, and the grants of the rule
// syscalls.
void walk_root(tree* root, location_t location, bool is_pattern);
void walk_body(tree function, bool is_pattern);
void check_route_alias(tree decl);
void register_expressions(const char* plugin_name);
void finish_expression_rules();

// niche.cpp: the kind niche-access of the rule proof-routes, the bodies
// outside a class that states its niche that build or write the class
// through a member that is not public.
void register_niche_access(const char* plugin_name);
void finish_niche_access();

// include.cpp: the family include closure, the include rules, the door units,
// the seals, the heavy headers, the names of a higher root and the provenance.
void register_includes(const char* plugin_name);
void finish_pending_include(const FileEntry* entered);
void note_project_reference(tree named, location_t location);
void report_include_closure();
void report_door_units();

// unit.cpp: the family unit fact.
void register_unit_facts(const char* plugin_name);
void note_main_started();
void report_unit_facts();

// contract.cpp: the contract rule.
void register_contract_rule(const char* plugin_name);
// Each contract specifier of the function DECL, or of the result of the template DECL (contract.cpp).
void check_contracts(tree decl);
void report_contract(const Finding& finding);

// binding.cpp: the family binding hook, the rule binding-hook.
// report_binding_hook() gives the error of one finding of the rule that no
// region opts out (the errors of binding.cpp).  is_binding_hook() is true for the
// hook get<I> of a structured binding over a class of the base, and live.cpp reads
// the part of a name of a binding through it.
void register_binding_hook(const char* plugin_name);
void report_binding_hook(const Finding& finding);
bool is_binding_hook(tree function);

// borrow.cpp: the family borrow match, the rule borrow-match.
// finish_borrow_matches() joins the writes of the arms and the calls with a
// static receiver after the parse (the join of borrow.cpp), and adds the
// findings of the loops and the doors.  report_borrow_match() gives the
// error of one finding that no region opts out.
void register_borrow_match(const char* plugin_name);
void finish_borrow_matches();
void report_borrow_match(const Finding& finding);

// escape.cpp: the family view escape, the rule view-escape.  It records a
// return or a store of a borrow of an object that ends with the frame (the
// finding and the stores of escape.cpp), and report_view_escape() gives the
// error of one finding that no region opts out.
void register_view_escape(const char* plugin_name);
void report_view_escape(const Finding& finding);

// escape.cpp: the texts of a finding of the kind stored-borrow, for a store that a body of
// the unit makes (the borrows of a local of live.cpp).  object_text() names the borrowed
// object, and place_text() names the object that keeps the borrow.  note_body_store() tells
// report_view_escape() that a body makes the store of the finding at LOCATION.
std::string object_text(tree decl);
std::string place_text(tree place);
void note_body_store(location_t location);

// escape.cpp: true when CRUCIBLE_LIFETIMEBOUND marks the parameter at INDEX of FUNCTION and the mark can state only one
// thing: the body keeps a borrow of the parameter in static storage.  Then the result holds no borrow, the function
// builds no object, and no other parameter names an object that can keep a borrow (the statics of escape.cpp).
bool mark_states_static_store(tree function, int index);
// escape.cpp: true when the mark on the parameter at INDEX of FUNCTION tells the same in each instance of its template.
// A caller that lacks the body can trust mark_states_static_store() only then.
bool is_mark_of_each_instance(tree function, int index);
// escape.cpp: gives the finding of each call that brings an object with an end into static storage, when the whole unit
// is read and before finish_keeps().
void judge_static_calls();
// escape.cpp: true for a class whose borrows name only objects of static storage: a class that states refers_static{},
// and a borrow class with StaticStorageBrand of foundation/Brand.h, such as the Ref of ref_of_static.
bool names_process_objects(tree type);

// escape.cpp: the facts of a type that the rule reads (the borrow), for the
// families borrow route and live borrow.  holds_borrow() is true when a value of
// TYPE can hold a borrow.  held_owner_arguments() gives the positions of the type
// arguments that the values of an owner of the base hold, with no statement for
// a class that is no such owner.  It trusts by_arguments{} only in a class of the
// base.  is_borrow_class() is true for a class that states refers{},
// refers_unique{} or refers_deep{}, is_unique_borrow_class() for a class that
// states refers_unique{}, is_storage_owner() for a class of the base that states
// owns_its_storage{}, is_block_keeper() for a class of the base that states
// owns_its_storage{} or keeps_its_blocks{}, and is_outside_owner() for an owner
// of the base that releases nothing at its end (the runs outside).  In a wide
// reading an incomplete class can hold a borrow (set_wide_borrows).
// is_number_owner_class() is true for a class that states owns_by_number{}, and
// is_number_borrow_class() for a class that states refers_by_number{}: an owner
// and a borrow of a resource by its number, whose first type argument names the
// resource (the numbers of route.cpp).  The two take a null type too.
// names_static_storage() is true for a class of the base that states
// refers_static{}: each pointer that it holds names static storage, so it holds
// no borrow and names no object of the program (the static texts).
// outside_run_core() gives the base OwnerCore of an owner of the base whose core
// releases nothing at its end, or null (the runs outside).  states_its_storage()
// is true for a class of the base that states that it owns the storage of its
// pointer members: owns_its_storage{}, or the member type owner_state_mark of a
// state of an OwnerCore (the byte reading).  states_data_bytes() is true for a
// class of the base that states names_data_bytes{} of foundation/core/Frame.h
// and has no public member function that can give an object back, the class
// whose statement the walk of an erased object trusts: its pointers to void name
// data bytes and no object of the program.  gives_place_for_writing() is true when a const
// object of TYPE can give a place that the code can write (gives_writable_place).
bool holds_borrow(tree type);
// True when a const object of TYPE can keep a borrow that the code stores in it: a mutable
// member holds one, at each depth (holds_mutable_borrow of escape.cpp).
bool keeps_borrow_behind_const(tree type);
OwnedPositions held_owner_arguments(tree type);
bool is_borrow_class(tree type);
bool is_unique_borrow_class(tree type);
bool is_number_owner_class(tree type);
bool is_number_borrow_class(tree type);
bool names_static_storage(tree type);
bool is_storage_owner(tree type);
bool is_block_keeper(tree type);
bool is_outside_owner(tree type);
// True for a linear owner of an outside run, such as an OwnedRegion: the one holder of the
// right to write that run.  Its end gives no storage back, but a borrow of the run reads
// beside no writer only while the caller keeps that right.  So a borrow ends when the owner
// leaves the caller, as it does for an owner of storage (the right to write of live.cpp).
bool holds_write_right(tree type);
tree outside_run_core(tree type);
bool states_its_storage(tree type);
bool states_data_bytes(tree type);
bool gives_place_for_writing(tree type);
// True for a type or a declaration of the namespace foundation or fixy, or of a namespace
// inside them (escape.cpp).
bool is_of_base_namespace(tree entity);
// True when a const object of the class TYPE can change through a mutable member of its own
// (holds_mutable_member of escape.cpp).
bool can_change_behind_const(tree type);
void set_wide_borrows(bool is_wide);

// route.cpp: the family borrow route, how a borrow of one type reaches an object
// of another type.

// The TYPE_UID of each type of a set, in their order.
using TypeSet = std::vector<unsigned>;

// How a result reaches an argument (the reach).
enum class Reach : std::uint8_t {
    none,  // the result cannot name an object of the argument
    through,  // the result names what the argument borrows
    into,  // the result names the argument, a part of it or an object that it owns
};

// The reach of a result into an argument, the owners of the argument that have a
// target behind them, the owners of those whose own pointers name a target, and the
// targets with an end.
struct BorrowRoute {
    Reach reach = Reach::none;
    bool is_erased = false;  // the result can name each object
    TypeSet route;
    TypeSet direct;
    TypeSet targets;
};

// True for std::uint8_t and std::byte, whose runs hold objects and no text: a
// run of such bytes can hold an object of each type (the targets).
bool is_raw_byte(tree type);
// True for std::uint8_t, std::byte and a character type: a pointer to such a
// type can name the bytes of each object (the targets).
bool is_one_byte_type(tree type);

// The targets of a borrow of a type (the targets of route.cpp).  IDS is the set
// of types_named_by().  TYPED holds each type of a target in the order of its
// TYPE_UID, also a type of one byte.  NAMES_EACH tells that a target names each
// object: a pointer to const void, a class that a wide reading cannot read, or a
// part behind the bound of the walk.  NAMES_EACH_WRITABLE tells that a target
// names each object that the code can write: a pointer to void with no const, as
// an erased address holds.  A pointer to void of a class that states its storage
// or its data bytes is a typed target void.  NAMES_RAW_BYTES and
// NAMES_CHARACTERS tell that a target of one byte can name the bytes of each
// object, when no class that states its storage holds the pointer.
// NAMES_ONLY_UNREAD tells that only a class that a wide reading cannot read gives
// NAMES_EACH, and that no pointer that the walk read names a target.
struct TargetSet {
    TypeSet ids;
    std::vector<tree> typed;
    bool names_each = false;
    bool names_each_writable = false;
    bool names_raw_bytes = false;
    bool names_characters = false;
    bool names_only_unread = false;
};

// How a walk of the held types reads an owner whose run lives outside it (the
// runs outside of escape.cpp), and a borrow class: a list of values that hold a
// Ref holds the Ref, and not its target.
enum class OutsideRuns : std::uint8_t {
    ignore,
    read,
};
enum class PartsOfBorrow : std::uint8_t {
    enter,
    stop,
};

// An owner, the types behind its pointers, and the types behind the pointers that no
// owner inside it has.  For an owner that keeps each block until its own end: the parts
// that hold its pointers, whether a block can hold an object of each type, and whether
// no call can end the owner, because no code can move or assign it and no pointer names
// it.  Each set lives until the next begin_route_reading().
struct OwnerClass {
    unsigned id = 0;
    const TypeSet* behind = nullptr;
    const TypeSet* own_behind = nullptr;
    const TypeSet* state = nullptr;
    bool has_raw_blocks = false;
    bool is_fixed = false;
    bool is_lazy = false;  // is_fixed read a special member that the front end did not declare yet
    bool is_right = false;  // the owner holds the right to write a run, and no storage (holds_write_right)
};

// How a reading of route.cpp takes a class that is not complete.
enum class RouteReading : std::uint8_t {
    narrow,  // as a class with no part
    wide,  // as a class that can name, hold and own each object, for the end of the unit
    // As wide, and each pointer to such a class can also reach an object whose type the
    // argument names.  A use that this reading finds is no finding: it only keeps the body
    // until the end of the unit, where the class can be complete.
    guessing,
};

// Starts the reading of one body.  A reference to an answer of an earlier reading ends
// here.
void begin_route_reading(RouteReading reading);
// True when each use of a kept answer of route.cpp and of escape.cpp walks the
// answer again, and gives an error at a difference (the argument kept-check of
// plugin.cpp).
inline bool checks_kept_answers = false;
bool have_common_type(const TypeSet& first, const TypeSet& second);
void add_types(TypeSet& set, const TypeSet& added);
// Adds each type of CONTENTS to SET, apart from the mark of an erased type, which
// meets each set (can_name_one_object).
void add_typed_contents(TypeSet& set, const TypeSet& contents);
// The type TYPE with no array and no qualifier.
tree element_class(tree type);
// True for a pointer and for a reference.
bool is_indirect_type(tree type);
const BorrowRoute& borrow_route(tree result, tree held);
// The targets of TYPE (route.cpp): each type that its pointers name, also in its
// fields, in the arguments of an owner and in the statement of a refers mark.  The
// set holds ~0U for a target that can name each object.  A reference to an answer
// lives until the next begin_route_reading().
const TargetSet& borrow_targets(tree type);
const TypeSet& types_named_by(tree type);
// The TYPE_UID of the class of TYPE and of each base of it at each depth
// (route.cpp), as the ids of a target of that class hold them.  An object of
// the class meets a borrow of a base and of the class.
TypeSet class_ids(tree type);
// True when a borrow of the types NAMED and a borrow of the types LENT can name one
// object.  A set that holds ~0U meets each set that is not empty.
bool can_name_one_object(const TypeSet& named, const TypeSet& lent);
// The class TYPE and each part of it by value that has an end.
const TypeSet& ended_parts(tree type);
// The number of the parts of each class that ended_parts() gives for TYPE, by the TYPE_UID.  An array
// counts as very many elements.
std::map<unsigned, std::uint64_t> count_ended_parts(tree type);
// Each class with an end that an object of TYPE holds in a member of a union.
const TypeSet& ended_cells(tree type);
// The types in the own bytes of an object of TYPE: TYPE, each class of a member by
// value, and the element type of each array, at each depth.  An element of one
// byte gives ~0U.  A move changes the address of each of them.
const TypeSet& inline_types(tree type);
// Each type that a value of TYPE is or can hold: TYPE itself, a part by value and
// a type argument, at each depth, under the reading RUNS and BORROWS.  An
// incomplete class holds nothing, and it leaves the answer open.  A reference to
// an answer lives until the next begin_route_reading().
const TypeSet& held_types(tree type, OutsideRuns runs, PartsOfBorrow borrows);
// True when a value of TYPE can hold an object of HELD: TYPE itself, a part by
// value or a type argument, at each depth.
bool can_hold_object(tree type, tree held);
// True when a value of TYPE can own an object of HELD, as can_hold_object reads it,
// but with no target of a borrow class: a View or a Ref names its target and owns
// no object of it.
bool can_own_object(tree type, tree held);
// True when a value of TYPE is or can hold an object of one class of OWNERS, and of
// each class of OWNERS.
bool can_hold_owner(tree type, const TypeSet& owners);
bool can_hold_each_owner(tree type, const TypeSet& owners);
// True for a class of the base that states owns_its_storage{} or
// keeps_its_blocks{}: each member that is not const keeps the objects of its
// blocks.
bool keeps_its_blocks(tree type);
// Each owner that an object of TYPE is or owns.
const std::vector<OwnerClass>& owner_classes(tree type);

// live.cpp: the family live borrow, the kind stale-borrow of the rule view-escape.
// finish_live_borrows() judges each use of a borrow after a call that can end it,
// after the parse, and report_stale_borrow() gives the error of one finding that
// no region opts out.
void register_live_borrows(const char* plugin_name);
void finish_live_borrows();
void report_stale_borrow(const Finding& finding);
// carry.cpp: the carriers of a stored borrow.  can_carry() tells if the function CALLEE, by its DECL_UID, can bring a
// borrow out of its parameter LENDER into the object of its parameter HOLDER.  finish_carries() ends the answers.
bool can_carry(unsigned callee, int holder, int lender);
void finish_carries();
// keep.cpp: the static stores.  note_body() notes that the unit has the body of FUNCTION, and body_in_unit() gives the
// function or the clone that has it at the end of the unit, or null.  The body is the one that GCC lowered
// (cp_genericize).  keeps_in_static() tells if the function CALLEE, by its DECL_UID, puts an address out of its
// parameter PARAMETER into static storage.  has_body_in_unit() tells if the unit has the body of CALLEE.
// finish_keeps() ends the answers and the notes.  drop_freed_bodies() is the callback of PLUGIN_GGC_MARKING: it drops
// each function that the collection frees, so the unit has no body of it then.
void note_body(tree function);
void drop_freed_bodies(void* gcc_data, void* user_data);
tree body_in_unit(unsigned callee);
bool keeps_in_static(unsigned callee, int parameter);
bool has_body_in_unit(unsigned callee);
void finish_keeps();
// live.cpp: notes each function that the initializer of the static VARIABLE takes as a value,
// because a call through a function pointer shows no move (the hidden moves).
void note_function_values(tree variable);
// live.cpp: the error of one finding of the kind moved-use of the rule view-escape.
void report_moved_use(const Finding& finding);
// live.cpp: the error of one finding of the kind hidden-move of the rule view-escape.
void report_hidden_move(const Finding& finding);
// live.cpp: the error of one finding of the kind two-names of the rule view-escape.
void report_two_names(const Finding& finding);
// live.cpp: the error of one finding of the kind sibling-borrow of the rule view-escape.
void report_sibling_borrow(const Finding& finding);

// live.cpp: the effects of the calls, which the family borrow match reads too.

// The key of a type that owns nothing.  No TYPE_UID has this value.
constexpr unsigned kOwnsNothing = ~0U;

// A call that takes an object: the parameter or the capture that it gives, and the
// key of the owners that a call with no body can end (owner_key).
struct Taking {
    std::uint64_t key = 0;
    unsigned callee = 0;  // the DECL_UID of the function, or 0 for a closure or an unknown function
    bool is_capture = false;
    bool is_inner = false;  // the result of the call gets an owner inside the object
    unsigned owners = kOwnsNothing;
    // Only a body that the call reaches ends the object, and a function with no body
    // ends none, also behind each call of that body (a borrow by a reference).  Then
    // OWNERS names the owners that the argument itself owns.  An end of one of them is no
    // end of the object behind the borrow, also when that object is of the same class
    // (fail open).
    bool is_body_only = false;
    // The call gave false on the path, so a move counts only at an exit of the body that can
    // give false (the refused calls of live.cpp).
    bool is_refused = false;
    // The argument is behind an lvalue reference, or the result can give it back.  So a function with no body
    // in the unit ends no right to write of it (the right to write of live.cpp).
    bool keeps_right = false;

    bool operator<(const Taking& other) const {
        return std::tie(key, callee, is_capture, is_inner, owners, is_body_only, is_refused, keeps_right)
             < std::tie(other.key, other.callee, other.is_capture, other.is_inner, other.owners, other.is_body_only,
                        other.is_refused, other.keeps_right);
    }
};

// How a call ends an object.
enum class CallEnd : std::uint8_t {
    none,
    body,  // a body that the call reaches ends the object
    unseen,  // the call reaches a function with no body in the unit, which can end it
};

// The key of the owners that an object of TYPE is or owns and that a call can end.
// The owners are right after the parse.
unsigned owner_key(tree type);
// The call of CALLEE that gives an object of HELD to the parameter INDEX.  CALLEE is
// null for an unknown function.
Taking taking_of_parameter(tree callee, std::size_t index, tree held);
// The call of a closure that captures an object in FIELD.
Taking taking_of_capture(unsigned closure, unsigned field);
// How the call of TAKING ends an owner of TYPES, or of the key OWNERS, after the
// parse and before finish_live_borrows().
CallEnd call_end(const Taking& taking, const TypeSet& types);
CallEnd call_end(const Taking& taking, unsigned owners);

// declaration.cpp: the walk of the returns of escape.cpp gives each parameter
// by a const reference that a return borrows, and the end of the parse judges
// it (the borrowed parameters of declaration.cpp).
void note_borrowed_parameter(tree function, tree parameter, int index);

// declaration.cpp: true when CRUCIBLE_LIFETIMEBOUND marks the parameter, by its
// own attribute or by the noted place of a marked parameter (the rule
// lifetime-twin of declaration.cpp).  The walk of the origins of escape.cpp
// reads it (the marked owners of escape.cpp).
bool is_lifetime_bound_parameter(tree parameter);

// home.cpp: the family home, where a definition or a specialization stands.
// The place helpers of the place and the sites of home.cpp, which the family
// specialization home reads too.
void register_home(const char* plugin_name);
void walk_home();
Place site_place(location_t location);
const FileEntry* file_at(location_t location);
std::string read_as(const std::string& relative);
location_t defining_location(tree template_decl);

// specialization.cpp: the family specialization home, the rule
// specialization-home.  The family home gives it each template that no home
// row governs (home.cpp, the sites).  reads_template_sites() is true when the
// rule reads the sites of the template, and so seals it, and
// note_template_site() judges one site.  report_specialization() gives the
// error of one finding of the rule that no region opts out (the errors).
void register_specialization_home(const char* plugin_name);
bool is_specialization_home_active();
bool reads_template_sites(tree template_decl);
void note_template_site(tree template_decl, location_t location);
void report_specialization(const Finding& finding);

// fresh_brand.cpp: the family fresh brand, the rule fresh-brand.
// walk_fresh_brands() reads each template of the unit at its end, and
// report_fresh_brand() gives the error of one finding of the rule that no
// region opts out (the errors).
void register_fresh_brand(const char* plugin_name);
void walk_fresh_brands();
void report_fresh_brand(const Finding& finding);

// initializer.cpp: the family open field, the rule open-field.
// finish_open_fields() reads each instance of each class template of the unit at its
// end, and report_open_field() gives the error of one finding of the rule that no
// region opts out (the errors).
void register_open_field(const char* plugin_name);
void finish_open_fields();
void report_open_field(const Finding& finding);

// gate.cpp: the family door gate, the kind ungated-body of the rule
// must-consume.  finish_door_gates() reads each door that the sentinel unit
// parsed, at the end of the unit.
void register_door_gate(const char* plugin_name);
void finish_door_gates();

// namespace.cpp: the family base namespace, the rule base-namespace.
// finish_base_namespace() walks the namespaces of the base after the parse,
// and judges each using-directive of the global namespace (the reads).
// report_base_namespace() gives the error of one finding that no region opts
// out (the errors).  is_base_namespace_active() is true when the compile runs
// the rule.
void register_base_namespace(const char* plugin_name);
bool is_base_namespace_active();
void finish_base_namespace();
void report_base_namespace(const Finding& finding);
// namespace.cpp: in_base_namespace() is true for the namespace foundation or
// fixy of the global namespace and each namespace inside it (the namespaces of
// namespace.cpp).  enclosing_namespace_of() gives the namespace that holds
// DECL through each class, or NULL_TREE for a declaration of a function scope,
// and CLASS_SCOPE gets the outermost class that holds DECL, or NULL_TREE.
bool in_base_namespace(tree ns);
tree enclosing_namespace_of(tree decl, tree& class_scope);

// definition.cpp: the family definition home, the rule definition-home.
// finish_definition_home() walks the header of the argument sentinel after
// the parse, or the classes of a base source file (the reads, the classes of
// definition.cpp).
void register_definition_home(const char* plugin_name);
void finish_definition_home();

// narrowing.cpp: the family narrowing cast, the rule narrowing-cast.
void register_narrowing_cast(const char* plugin_name);

// abi_boundary.cpp: the family abi boundary, the rule abi-boundary.
void register_abi_boundary(const char* plugin_name);

// body.cpp: the family library code, the pass that reads the instructions of
// each function.
void register_library_code(const char* plugin_name);

// linear.cpp: the family linear.  CHECKS_MUST_CONSUME runs the rule
// must-consume, and CHECKS_SHAPES runs the rules of the shapes.
void register_linear(const char* plugin_name, bool checks_must_consume, bool checks_shapes);
// linear.cpp: the rule brand-escape at an alias of namespace scope, which the
// walk of the declarations of declaration.cpp gives.
void check_linear_alias(tree decl);
// linear.cpp: the rule brand-reentry at the end of the unit, from the walks of
// plugin.cpp after the parse.
void finish_linear_rules();
// linear.cpp: the kinds option-static and static-linear of the rule
// must-consume at the variable DECL of static or thread storage duration and
// of a type that no template parameter names, which the static walks of
// declaration.cpp give with its name ENTITY (the sum holders).  The first
// names a linear sum, and the second a linear value with no sum.
void check_static_linear_sum(tree decl, const std::string& entity);
void check_static_linear_value(tree decl, const std::string& entity);
// linear.cpp: true for a linear class, which states linear{} or holds a linear
// value, and true for a function of a base file with the annotation
// two_names_door of foundation/Linear.h.  The kind two-names of live.cpp reads
// them.  states_linear() is true only for a class that states linear{} itself and
// is no sum, such as a handle, whose moved-from object only ends.  A class that
// only holds a linear value, and a sum such as an Option, stay usable objects
// after a move of the payload.
bool is_linear_class(tree type);
bool states_linear(tree type);
// linear.cpp: true for the brand of one call of a scope door (the scope brands).  The
// rule view-escape reads it: a borrow of the base with that brand names an object of
// the call and no local of a function that the call runs.
bool is_call_brand(tree type);
bool is_two_names_door(tree function);
// True for a member of a binding class of the base that empties the binding, such
// as unbind() of ChannelBinding (the kind moved-use of live.cpp).
bool is_unbind_door(tree function);
// True for a member of the base that leaves its object empty, such as take() of an Option
// (the uses of a destructor of live.cpp).
bool is_empties_door(tree function);
// True for a member of a container of the base that ends each element of its
// object, such as clear() of a FixedList (the kind stale-borrow of live.cpp).
bool is_empties_holder_door(tree function);
// True for a member of a container of the base that ends an element of its object or
// moves one to a different place, such as take_last() of a FixedList (the kind
// stale-borrow of live.cpp).
bool is_displacing_door(tree function);
// True for a member of a list of the base that puts its argument after the last element
// when the list has room, such as append() of a FixedList, and for a member that gives the
// last element out, such as take_last() (the counted lists of live.cpp).
bool is_adds_last_door(tree function);
bool is_takes_last_door(tree function);
// True for a state test of the base, a member with the annotation tests_full or
// tests_empty, as is_bound() of ChannelBinding (the kind moved-use of live.cpp).
bool is_state_test(tree function);

// An object of static or thread storage duration DECL that holds a borrow
// type of the base: the kind static-borrow of the rule view-escape (the
// statics of escape.cpp).  ENTITY names it.
void check_static_borrow(tree decl, const std::string& entity);
// linear.cpp: the error of one finding of the kind self-move of the rule
// must-consume, in each mode (the self-moves).  Its text names the move, so a
// fixture reads it as an error of the compile and not as a finding.
void report_self_move(const Finding& finding);
// linear.cpp: the error of one finding of the kinds scope-static,
// scope-return, arena-member, epoch-member and epoch-static of the rule
// brand-escape that no region opts out (the scope brands and the arena brands
// of linear.cpp).
void report_scope_escape(const Finding& finding);
// linear.cpp: the error of one finding of the option kinds and of the kind
// borrow-move-out of the rule must-consume that no region opts out (the sums
// and the sum holders of linear.cpp).
void report_option_end(const Finding& finding);

// plugin.cpp: the report of the unit.
void report(bool can_add_dependencies);

// ── The fresh brands ────────────────────────────────────────────────────

// True when ARGUMENT, the default argument of a template parameter, is the
// closure type of a lambda or a value of a closure type: the fresh brand of a
// mint, as CRUCIBLE_FRESH_BRAND and CRUCIBLE_SCOPE_BRAND of
// include/foundation/Brand.h write it.  In a template, the default of a type
// parameter can be a decltype of the lambda expression, and each use of the
// default makes a closure of its own.
inline bool is_closure_default(tree argument) {
    if (argument == NULL_TREE || argument == error_mark_node) {
        return false;
    }
    if (TYPE_P(argument)) {
        if (TREE_CODE(argument) == DECLTYPE_TYPE) {
            tree expression = DECLTYPE_TYPE_EXPR(argument);
            return expression != NULL_TREE && TREE_CODE(expression) == LAMBDA_EXPR;
        }
        return LAMBDA_TYPE_P(TYPE_MAIN_VARIANT(argument));
    }
    tree value = tree_strip_any_location_wrapper(argument);
    if (TREE_CODE(value) == LAMBDA_EXPR) {
        return true;
    }
    tree type = TREE_TYPE(value);
    return type != NULL_TREE && TYPE_P(type) && LAMBDA_TYPE_P(TYPE_MAIN_VARIANT(type));
}

// The innermost template parameter list of the most general template of
// TEMPLATE_DECL, which holds each default argument, or null.
inline tree innermost_parameters_of(tree template_decl) {
    tree general = most_general_template(template_decl);
    if (general == NULL_TREE) {
        general = template_decl;
    }
    tree levels = DECL_TEMPLATE_PARMS(general);
    return levels != NULL_TREE ? INNERMOST_TEMPLATE_PARMS(levels) : NULL_TREE;
}

// ── The callees of a call ───────────────────────────────────────────────

// Calls VISIT for each function that the callee CALLEE of a call can name:
// the function itself, each candidate of an overload set and the function of
// a template.  A template keeps the set of a dependent call.  The families
// expression shape and owner read a call this way.
template <typename Visit>
void for_each_function(tree callee, Visit&& visit, int depth = 0) {
    if (callee == NULL_TREE || depth > 8) {
        return;
    }
    switch (TREE_CODE(callee)) {
        case FUNCTION_DECL:
            visit(callee);
            return;
        case TEMPLATE_DECL:
            if (tree result = DECL_TEMPLATE_RESULT(callee); result != NULL_TREE && TREE_CODE(result) == FUNCTION_DECL) {
                visit(result);
            }
            return;
        case ADDR_EXPR:
        case TEMPLATE_ID_EXPR:
            for_each_function(TREE_OPERAND(callee, 0), visit, depth + 1);
            return;
        case COMPONENT_REF:
            for_each_function(TREE_OPERAND(callee, 1), visit, depth + 1);
            return;
        case BASELINK:
            for_each_function(BASELINK_FUNCTIONS(callee), visit, depth + 1);
            return;
        case OVERLOAD:
            for (ovl_iterator candidate(callee, true); candidate; ++candidate) {
                for_each_function(*candidate, visit, depth + 1);
            }
            return;
        default:
            return;
    }
}

// True when NODE is a call: a CALL_EXPR, or the AGGR_INIT_EXPR of a call
// that builds a class result in place.
inline bool is_call_tree(tree node) { return TREE_CODE(node) == CALL_EXPR || TREE_CODE(node) == AGGR_INIT_EXPR; }

// The callee tree of a call: the function of a CALL_EXPR or of an
// AGGR_INIT_EXPR.
inline tree callee_of(tree call) {
    return TREE_CODE(call) == AGGR_INIT_EXPR ? AGGR_INIT_EXPR_FN(call) : CALL_EXPR_FN(call);
}

inline int argument_count(tree call) {
    return TREE_CODE(call) == AGGR_INIT_EXPR ? aggr_init_expr_nargs(call) : call_expr_nargs(call);
}

inline tree argument_at(tree call, int index) {
    return TREE_CODE(call) == AGGR_INIT_EXPR ? AGGR_INIT_EXPR_ARG(call, index) : CALL_EXPR_ARG(call, index);
}

// True when the argument at INDEX of a call of CALLEE is the object that a
// constructor builds.  Each form of the call holds that object first, as the
// parameter list of the constructor does, so argument k meets parameter k.  In
// an AGGR_INIT_EXPR the operands after the slot are the arguments of the call
// (cp-tree.def), build_aggr_init_expr of gcc/cp/tree.cc copies each argument
// of the CALL_EXPR, and simplify_aggr_init_expr of gcc/cp/semantics.cc puts
// the address of the slot at argument 0.
inline bool is_built_object_argument(tree callee, int index) {
    return index == 0 && callee != NULL_TREE && TREE_CODE(callee) == FUNCTION_DECL && DECL_CONSTRUCTOR_P(callee);
}

// True when CALLEE copies or moves a value of its class: a copy or move
// constructor, or a copy or move assignment operator.  Such a call copies the
// borrows of its source, and it borrows no storage of the source.  It gives the
// whole object a new value.  A compound operator, and an operator of a different
// class, are no copy.
bool is_copy_of_class(tree callee);

// True when the member function FUNCTION, a constructor or another member of an
// object, stores an address of its own object, or of a member of it, in a member
// of that object whose type holds a borrow (the parts of this).  The object then
// holds a borrow of itself, as the result of a member door of the object does,
// so a copy of that member reads the object.  The families live borrow and
// borrow route read such a call as a call that lends its object.  The front end
// releases the body of a function after its genericize, so the event of each
// body records its answer (note_own_part_body).  A member of a class template
// that the unit instantiates after the call reads its pattern.  A member with no
// body and no pattern in the unit stores no address of its object (fail open).
bool stores_own_part(tree function);
void note_own_part_body(tree function);

// The address of the object that the constructor call CALL builds: argument 0 of
// a CALL_EXPR, or the address of the slot of an AGGR_INIT_EXPR, whose argument 0
// is a placeholder until simplify_aggr_init_expr of gcc/cp/semantics.cc.
inline tree built_object_address(tree call) {
    return TREE_CODE(call) == AGGR_INIT_EXPR ? build_fold_addr_expr(AGGR_INIT_EXPR_SLOT(call)) : argument_at(call, 0);
}

// True when FUNCTION is a function of the global namespace of a library
// header named NAME.
inline bool is_library_function(tree function, tree name) {
    return DECL_NAME(function) == name && library_of(function) == Library::c_library;
}

// The number of the first argument of a call of syscall(), through its
// location wrappers and conversions.
inline bool syscall_number_of(tree call, long long& number) {
    if (argument_count(call) == 0) {
        return false;
    }
    tree argument = argument_at(call, 0);
    for (int depth = 0; argument != NULL_TREE && depth < kTypeDepth; ++depth) {
        argument = tree_strip_any_location_wrapper(argument);
        if (TREE_CODE(argument) != NOP_EXPR && TREE_CODE(argument) != CONVERT_EXPR
            && TREE_CODE(argument) != NON_LVALUE_EXPR) {
            break;
        }
        argument = TREE_OPERAND(argument, 0);
    }
    if (argument == NULL_TREE || TREE_CODE(argument) != INTEGER_CST || !tree_fits_shwi_p(argument)) {
        return false;
    }
    number = tree_to_shwi(argument);
    return true;
}

// The enumerator of the call that a key of the primitive names in its type:
// the one template argument of foundation::os::SyscallKey, or NULL_TREE for
// each other type.  A keyed call of the primitive names its call in the type
// of its first argument, also when the argument is the result of
// granted_call of fixy/os/GrantKey.h.
inline tree key_call_value(tree type) {
    if (type == NULL_TREE || !CLASS_TYPE_P(type) || CLASSTYPE_TEMPLATE_INFO(type) == NULL_TREE
        || qualified_name(type) != "foundation::os::SyscallKey") {
        return NULL_TREE;
    }
    tree arguments = INNERMOST_TEMPLATE_ARGS(CLASSTYPE_TI_ARGS(type));
    return TREE_VEC_LENGTH(arguments) == 1 ? TREE_VEC_ELT(arguments, 0) : NULL_TREE;
}

// The name of the enumerator that the first argument of the call CALL names,
// through its location wrappers and conversions, or "" when the argument is
// no enumerator: a value that no enumerator has, or an argument that is not a
// constant.  A key of the primitive names the enumerator in its type
// (key_call_value).  Complexity: O(enumerators of the enumeration).
inline std::string first_enumerator_name(tree call) {
    if (argument_count(call) == 0) {
        return {};
    }
    tree argument = argument_at(call, 0);
    for (int depth = 0; argument != NULL_TREE && depth < kTypeDepth; ++depth) {
        argument = tree_strip_any_location_wrapper(argument);
        if (TREE_CODE(argument) != NOP_EXPR && TREE_CODE(argument) != CONVERT_EXPR
            && TREE_CODE(argument) != NON_LVALUE_EXPR) {
            break;
        }
        argument = TREE_OPERAND(argument, 0);
    }
    if (argument == NULL_TREE) {
        return {};
    }
    // An immediate invocation, such as granted_call(key) of fixy/os/GrantKey.h,
    // becomes its constant only when the front end lowers the body, after the
    // walks of the plugin.  So the read evaluates it here.
    if (TREE_CODE(argument) == CALL_EXPR && processing_template_decl == 0) {
        tree callee = get_callee_fndecl(argument);
        if (callee != NULL_TREE && DECL_IMMEDIATE_FUNCTION_P(callee)) {
            tree folded = cxx_constant_value(argument, tf_none);
            if (folded != NULL_TREE && TREE_CODE(folded) == INTEGER_CST) {
                argument = folded;
            }
        }
    }
    if (tree value = key_call_value(TREE_TYPE(argument)); value != NULL_TREE) {
        argument = value;
    }
    if (TREE_CODE(argument) == CONST_DECL && DECL_NAME(argument) != NULL_TREE) {
        return IDENTIFIER_POINTER(DECL_NAME(argument));
    }
    tree type = TREE_TYPE(argument);
    if (TREE_CODE(argument) != INTEGER_CST || type == NULL_TREE || TREE_CODE(type) != ENUMERAL_TYPE) {
        return {};
    }
    for (tree value = TYPE_VALUES(TYPE_MAIN_VARIANT(type)); value != NULL_TREE; value = TREE_CHAIN(value)) {
        tree enumerator = TREE_VALUE(value);
        tree initial = TREE_CODE(enumerator) == CONST_DECL ? DECL_INITIAL(enumerator) : enumerator;
        if (initial != NULL_TREE && TREE_CODE(initial) == INTEGER_CST && tree_int_cst_equal(initial, argument)) {
            return IDENTIFIER_POINTER(TREE_PURPOSE(value));
        }
    }
    return {};
}

// True when the function FUNCTION is the function of a primitive row.
// LAST_NAMES holds the last name of the function of each primitive row, so a
// function with a different last name costs one test of a set.
inline bool is_primitive_row_function(tree function, const std::unordered_set<tree>& last_names) {
    if (DECL_NAME(function) == NULL_TREE || last_names.count(DECL_NAME(function)) == 0) {
        return false;
    }
    std::string name = qualified_name(function);
    for (const std::string& primitive : state.table.primitives) {
        if (primitive == name) {
            return true;
        }
    }
    return false;
}

}  // namespace crucible_plugin

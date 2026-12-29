// The family open field: a field and an object that can keep a byte with no
// value.  A later read of such a byte is not defined, and GCC warns only when it
// sees the read in the same function.
//
// Open types
//     A default initialization of a type can leave a byte of the object with no
//     value (leaves_open):
//       a scalar and a vector register, and an array of them
//       a class with an open field, when no user wrote its default constructor
//     A class whose default constructor a user wrote is closed for its holder: the
//     rule reads that constructor by itself.  A reference is closed, because it
//     always has an initializer.  A union is closed, because its constructor or its
//     code chooses the member, and the kind union of the rule proof-routes reads it.
//     A class that cannot start bare is closed too: `X x;` does not compile, because the
//     source or the compiler deletes the default constructor (cannot_start_bare).
//     The compiler gives each of these facts, so no list and no annotation takes
//     part.
//
// Permitted forms
//     A field has one of three forms: must_be_given or a constructor that takes the value,
//     const, and a first value.  include/foundation/core/MustBeGiven.h tells what each one
//     refuses and when each one is right.
//
// Kinds
//     open-field   a field with no initializer of an open type
//                    - in a class whose default constructor no user wrote, or that
//                      inherits a constructor of a base, because an inherited
//                      constructor fills only the base.  The place is the field
//                    - that a constructor in the source does not name before its
//                      body.  The place is the constructor.  A constructor that
//                      calls a different constructor of its class names each field
//                      through it.  A write in the body does not count, because a
//                      read or a return can come before it.  So a constructor whose
//                      loop fills an array names the array with `{}` first, also a
//                      consteval one, where that costs nothing at run time.  A copy
//                      constructor and a move constructor of the source count too, and so
//                      does a default constructor with `= default` out of the class.  A
//                      base with an open field counts as a field does
//     open-object  a local, such as `Header header;`, of a class with an open field
//                  and with no initializer, also when GCC calls a constructor that no
//                  user wrote for the object.  The rule open-field cannot change a
//                  class of a C header or of a foreign library, so the object must
//                  have the initializer
//     open-local   a local of a scalar type, or an array of scalars, with no
//                  initializer.  GCC joins a write on one path with the missing write on
//                  the other path, and then -Wuninitialized says nothing:
//                      int value;
//                      if (is_set) value = 4;
//                      return value;
//                  A first value is not always the right answer.  A local that each
//                  case of a switch fills must have none: with `= 0`, a case that
//                  forgets it gives a wrong value that no check sees.  Return the
//                  value from each case of a function of its own, so GCC refuses a
//                  case with no return (compute_own_hash of crucible/MerkleDag.h)
//
// Templates
//     The type of a field of a template can depend on a parameter.  So the rule
//     reads the instances of each template at the end of the unit, and the place is
//     the field of the pattern.  The entity names the first instance that leaves the
//     field open.
//
// Limits
//     The rule does not judge a union, also as a local or as a field.  It reads no template
//     that the unit makes no instance of.  It does not judge the object of `new T` with no
//     initializer: the rule quarantine refuses the operator outside the base.  A field with a
//     first value is closed, so a builder that leaves it out is no finding.
//     A constructor of a foreign header that leaves a field open is no finding, and an
//     object that it builds counts as closed.  The rule reads no body outside the tree.
//     The rule does not compile an initializer of a field.  When GCC refuses `X x;` only
//     because such an initializer does not compile, as with must_be_given, the other open
//     fields of the class are findings.  The same holds for a constructor template that
//     drops out by its template parameters.
//     The rule does not judge a padding byte, which is the second half of the axiom
//     InitSafe.  It does not read raw memory: a block of an allocator, or bytes that a
//     cast turns into a class.  The start doors of foundation/core/Lifetime.h own
//     these.  An object of static or thread storage duration starts with zero bytes,
//     and a closure takes its captures, so neither one is a finding.
//
// Questions to GCC
//     The rule reads the trees that GCC has: the declared constructors, the flags of a
//     class, the fields and the bodies.  It has one question whose answer GCC makes and
//     keeps (the questions to GCC of plugin.h), the constraint of a default constructor
//     (is_eligible).  The program can complete a class or specialize a template after an
//     early question, and then the kept answer is wrong for the program.  So the rule asks
//     only after the parse of the unit, and only for a class with a part that can be a
//     finding.  An error of GCC at that question goes to no person, because the program
//     never asked it, and the constraint then counts as one that does not hold (holds_now).
//     The rule judges the answer at the end of the unit.  When the program asks a constraint
//     before a class is complete, and the answer is a different one after it, a finding can
//     come and go with a collection of GCC.  With the early answer in its memory GCC refuses
//     `X x;` at the end, so the class gives no finding, also for an object from before.  After
//     a collection GCC takes the later answer.  C++ calls a program with two answers to one
//     constraint ill-formed, and no compiler has to say so.
//     A constraint with an endless depth of templates ends the compile at the question with the
//     text "compilation terminated." and with no cause, also when the program never asks it.
//
// Errors
//     Each finding is a compile error in each build and each mode
//     (is_each_mode_kind of plugin.h).  The message does not start with
//     "quarantine: ", so a regex of a negative fixture reads it.  A region covers a
//     finding only by the name of its kind, such as the region of a header that a C
//     compiler reads too.
//
// Activation
//     The argument open-field=on turns on the rule (plugin.cpp), and
//     Quarantine.cmake gives it to each compile of the tree.  A compile of a plant of
//     a different rule has no such argument.
//
// Complexity: linear in the fields of the classes and of the instances, and in the
// nodes of each body.

#include "plugin.h"

namespace crucible_plugin {

namespace {

bool is_active = false;

// The template of each class pattern that the unit defines.
std::vector<tree> class_patterns;

// The answers of the questions about a complete class: cannot_start_bare, keeps_a_bare_part
// and is_open_class.  Two fields can hold the same class, and that class can do the same, so
// a walk with no kept answer visits a class one time for each path to it.  Each answer comes
// from what the source of the class states, and from the constraint of a constructor at the
// end of the unit.  It does not read what GCC computes on request, such as the deleted mark
// of a defaulted constructor.  The collection of GCC can free a class, so on_marking drops
// each answer.
//
// An answer that met a constraint before the end of the parse is open (is_eligible), and the
// first question after the parse makes it again.
template <class Answer>
struct KeptAnswer {
    Answer answer{};
    bool is_open = false;
};
std::unordered_map<tree, KeptAnswer<bool>> blocked_answers;
std::unordered_map<tree, KeptAnswer<bool>> bare_part_answers;

// What the walk of the open parts knows about the start of a class: the answer of
// cannot_start_bare, or nothing, and then each class counts as one that starts bare.  The walk
// with no answer reads no constraint, so it is the test before a question to GCC.
enum class Start : std::uint8_t {
    asked,
    assumed,
};
template <Start Bare>
std::unordered_map<tree, KeptAnswer<bool>> open_answers;

// The kept answer of WALK for the complete class, or a new one.  A class holds no object
// of its own type, so a walk never asks for the answer that it makes.
template <class Answer, class Walk>
Answer answer_of(std::unordered_map<tree, KeptAnswer<Answer>>& answers, tree type, Walk walk) {
    if (auto const kept = answers.find(type); kept != answers.end()) {
        if (!kept->second.is_open) {
            return kept->second.answer;
        }
        if (!state.is_unit_parsed) {
            ++unread_parts;
            return kept->second.answer;
        }
    }
    unsigned const before = unread_parts;
    Answer const answer = walk(type);
    answers.insert_or_assign(type, KeptAnswer<Answer>{answer, unread_parts != before});
    return answer;
}

template <Start Bare = Start::asked>
bool leaves_open(tree type);
bool has_part_that_blocks(tree type);

// True when the field has a name of its own and no initializer.  A bit-field with
// no name holds only padding.
bool is_bare_field(tree field) {
    return TREE_CODE(field) == FIELD_DECL && !DECL_ARTIFICIAL(field) && DECL_NAME(field) != NULL_TREE
        && DECL_INITIAL(field) == NULL_TREE;
}

// The default constructor that `X x;` calls, among the ones that the source declares.
// GCC removes a constructor whose constraint does not hold.  Two constructors with no
// template are ambiguous when one of them has parameters with default arguments.
struct BareStart {
    tree constructor = NULL_TREE;
    bool is_ambiguous = false;
    // True when GCC did not declare the constructor that it writes itself.  A use of the
    // class declares it, so the flag of GCC goes into the answer beside the constructor.
    bool is_lazy = false;
};
std::unordered_map<tree, KeptAnswer<BareStart>> starts;

// A context of diagnostics that counts each message and has no output.  A buffer of GCC keeps
// the messages from the person too, but it still formats each one for each output.  The output
// of SARIF then ends the compile at a constraint whose name GCC cannot mangle.
diagnostics::context& silent_context() {
    static diagnostics::context* const silent = [] {
        auto* const made = new diagnostics::context;
        made->initialize(N_OPTS);
        made->remove_all_output_sinks();
        return made;
    }();
    return *silent;
}

// True when the constraint of the function holds at this moment.  GCC gives an error when the
// constraint does not compile for its arguments, such as a trait of a class that is not
// complete, and when its answer changed since a question of the program.  `X x;` gives the
// same error, so the constraint then does not hold, and the error goes to no person
// (silent_context).  GCC turns off the warnings of the function after such an error, so
// holds_now gives them the state from before.
//
// The count of errors starts at one.  A question can read a tree that an earlier error left
// behind, of the program or of a different question.  GCC gives no second error for it, and it
// stops when its context has no error at all (seen_error).
bool holds_now(tree function) {
    bool const has_no_warnings = warning_suppressed_p(function);
    diagnostics::context& silent = silent_context();
    silent.diagnostic_count(diagnostics::kind::error) = 1;
    diagnostics::context* const outer = std::exchange(global_dc, &silent);
    bool const holds = constraints_satisfied_p(function);
    global_dc = outer;
    suppress_warning(function, all_warnings, has_no_warnings);
    return holds && silent.diagnostic_count(diagnostics::kind::error) == 1;
}

// True when the constraint of a default constructor holds, or when the constructor has none.
// This is the one question of the rule whose answer GCC keeps (the questions to GCC).  Before
// the end of the parse the answer is open: the constraint counts as one that holds, and the
// check waits (check_or_wait).
bool is_eligible(tree function) {
    if (get_constraints(function) == NULL_TREE) {
        return true;
    }
    if (!state.is_unit_parsed) {
        ++unread_parts;
        return true;
    }
    return holds_now(function);
}

BareStart walk_for_a_start(tree type) {
    BareStart start;
    start.is_lazy = CLASSTYPE_LAZY_DEFAULT_CTOR(type);
    for (ovl_iterator item(CLASSTYPE_CONSTRUCTORS(type)); item; ++item) {
        tree const constructor = *item;
        tree const function = STRIP_TEMPLATE(constructor);
        bool const is_template = TREE_CODE(constructor) == TEMPLATE_DECL;
        if (!default_ctor_p(function) || DECL_INHERITED_CTOR(function) != NULL_TREE
            || (!is_template && !is_eligible(function))) {
            continue;
        }
        if (start.constructor == NULL_TREE || TREE_CODE(start.constructor) == TEMPLATE_DECL) {
            start.constructor = constructor;
        } else if (!is_template) {
            auto const has_parameter = [](tree part) { return FUNCTION_FIRST_USER_PARMTYPE(part) != void_list_node; };
            start.is_ambiguous = start.is_ambiguous || has_parameter(function) || has_parameter(start.constructor);
            if (state.is_unit_parsed && more_constrained(function, start.constructor) > 0) {
                start.constructor = constructor;
            }
        }
    }
    return start;
}

// The kept answer of walk_for_a_start for the complete class, because each holder of the
// class asks.
BareStart bare_start_of(tree type) { return answer_of(starts, type, walk_for_a_start); }

// True when the source deletes the function.  GCC marks a defaulted function as deleted
// only when some code asks for it, so that mark is no fact of the source.
bool is_deleted_by_the_source(tree function) {
    function = STRIP_TEMPLATE(function);
    return DECL_DELETED_FN(function) && !DECL_DEFAULTED_FN(function);
}

// True when `X x;` does not compile, because the source or the compiler deletes the
// default constructor of the class, or because two constructors are ambiguous.  The walk
// follows synthesized_method_walk of GCC, and it asks GCC for no lazy constructor,
// because such a question declares a member.
bool walk_for_a_block(tree type) {
    if (!TYPE_HAS_DEFAULT_CONSTRUCTOR(type)) {
        return true;
    }
    if (LAMBDA_TYPE_P(type)) {
        tree const closure = CLASSTYPE_LAMBDA_EXPR(type);
        return LAMBDA_EXPR_CAPTURE_LIST(closure) != NULL_TREE || LAMBDA_EXPR_DEFAULT_CAPTURE_MODE(closure) != CPLD_NONE;
    }
    BareStart const start = bare_start_of(type);
    if (start.constructor == NULL_TREE) {
        // GCC declares a constructor of its own, or no constructor of the source applies.
        return !start.is_lazy || has_part_that_blocks(type);
    }
    if (start.is_ambiguous || is_deleted_by_the_source(start.constructor)) {
        return true;
    }
    return !user_provided_p(start.constructor) && has_part_that_blocks(type);
}

bool cannot_start_bare(tree type) {
    type = TYPE_MAIN_VARIANT(type);
    return COMPLETE_TYPE_P(type) && answer_of(blocked_answers, type, walk_for_a_block);
}

// True when a default initialization of the type leaves a part with no initializer, as
// default_init_uninitialized_part of GCC answers.  GCC refuses a const object of such a
// type.  A union has such a part too, although the rule does not judge a union.
bool keeps_a_bare_part(tree type);

bool walk_for_a_bare_part(tree type) {
    if (!type_has_non_user_provided_default_constructor(type)) {
        return false;
    }
    tree base = NULL_TREE;
    for (int index = 0; BINFO_BASE_ITERATE(TYPE_BINFO(type), index, base); ++index) {
        if (keeps_a_bare_part(BINFO_TYPE(base))) {
            return true;
        }
    }
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) == FIELD_DECL && !DECL_ARTIFICIAL(field) && !DECL_UNNAMED_BIT_FIELD(field)
            && DECL_INITIAL(field) == NULL_TREE && keeps_a_bare_part(TREE_TYPE(field))) {
            return true;
        }
    }
    return false;
}

bool keeps_a_bare_part(tree type) {
    type = strip_array_types(type);
    return !CLASS_TYPE_P(type) || answer_of(bare_part_answers, TYPE_MAIN_VARIANT(type), walk_for_a_bare_part);
}

// True when a constructor of the holder can call the constructor or the destructor of its
// part.  A friend of the part and a class inside the part can call a private one
// (is_friend of GCC), and a derived class can call a protected one for its base.
bool can_call(tree function, tree part, tree holder, bool is_base) {
    bool const is_closed = TREE_PRIVATE(function) || (TREE_PROTECTED(function) && !is_base);
    return !is_closed || is_friend(part, holder) != 0;
}

// True when the holder cannot call the destructor of its part.  Each constructor of the
// holder names that destructor, because a later part can end the construction.
bool cannot_end(tree part, tree holder, bool is_base) {
    for (ovl_iterator item(COMPLETE_TYPE_P(part) ? CLASSTYPE_DESTRUCTOR(part) : NULL_TREE); item; ++item) {
        if (is_deleted_by_the_source(*item) || !can_call(*item, part, holder, is_base)) {
            return true;
        }
    }
    return false;
}

// True when a part with this class and no initializer deletes the default constructor of
// the holder, which calls the default constructor and the destructor of the part.
bool part_blocks(tree part, tree holder, bool is_base) {
    part = TYPE_MAIN_VARIANT(part);
    if (cannot_start_bare(part)) {
        return true;
    }
    tree const constructor = COMPLETE_TYPE_P(part) ? bare_start_of(part).constructor : NULL_TREE;
    if (constructor != NULL_TREE && !can_call(constructor, part, holder, is_base)) {
        return true;
    }
    return cannot_end(part, holder, is_base);
}

// The same for the fields of the holder, and for the fields of an anonymous class or union
// inside it.  A union with an initializer of one member starts with that member, and in
// each other union a member of a class must have a trivial default constructor.  A field
// with an initializer blocks only through its destructor.
bool has_field_that_blocks(tree fields, tree holder) {
    bool const is_union = fields != NULL_TREE && TREE_CODE(DECL_CONTEXT(fields)) == UNION_TYPE;
    for (tree field = fields; field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) == FIELD_DECL && !DECL_ARTIFICIAL(field) && DECL_INITIAL(field) != NULL_TREE) {
            tree const part = strip_array_types(TREE_TYPE(field));
            if (CLASS_TYPE_P(part) && cannot_end(TYPE_MAIN_VARIANT(part), holder, false)) {
                return true;
            }
        }
    }
    for (tree field = fields; is_union && field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) == FIELD_DECL && DECL_INITIAL(field) != NULL_TREE) {
            return false;
        }
    }
    for (tree field = fields; field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) != FIELD_DECL || DECL_ARTIFICIAL(field) || DECL_UNNAMED_BIT_FIELD(field)
            || DECL_INITIAL(field) != NULL_TREE) {
            continue;
        }
        tree const part = strip_array_types(TREE_TYPE(field));
        if (part == error_mark_node) {
            continue;
        }
        if (TYPE_REF_P(part) || (CP_TYPE_CONST_P(part) && keeps_a_bare_part(part))) {
            return true;
        }
        if (!CLASS_TYPE_P(part)) {
            continue;
        }
        if (ANON_AGGR_TYPE_P(part) ? has_field_that_blocks(TYPE_FIELDS(part), holder)
                                   : (is_union && TYPE_HAS_COMPLEX_DFLT(part)) || part_blocks(part, holder, false)) {
            return true;
        }
    }
    return false;
}

// True when a base or a field with no initializer deletes the default constructor that no
// user wrote.  An abstract class starts no virtual base.
bool has_part_that_blocks(tree type) {
    tree base = NULL_TREE;
    for (int index = 0; BINFO_BASE_ITERATE(TYPE_BINFO(type), index, base); ++index) {
        if (!BINFO_VIRTUAL_P(base) && part_blocks(BINFO_TYPE(base), type, true)) {
            return true;
        }
    }
    vec<tree, va_gc>* const virtual_bases = CLASSTYPE_VBASECLASSES(type);
    for (unsigned index = 0; !ABSTRACT_CLASS_TYPE_P(type) && vec_safe_iterate(virtual_bases, index, &base); ++index) {
        if (part_blocks(BINFO_TYPE(base), type, true)) {
            return true;
        }
    }
    return has_field_that_blocks(TYPE_FIELDS(type), type);
}

// True when a default initialization of the complete class leaves a field or a base
// open.
template <Start Bare>
bool walk_for_an_open_field(tree type) {
    if (!type_has_non_user_provided_default_constructor(type) || (Bare == Start::asked && cannot_start_bare(type))) {
        return false;
    }
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) != FIELD_DECL || DECL_VIRTUAL_P(field)) {
            continue;
        }
        bool const is_base = DECL_FIELD_IS_BASE(field);
        if ((is_base || is_bare_field(field)) && leaves_open<Bare>(TREE_TYPE(field))) {
            return true;
        }
    }
    return false;
}

template <Start Bare>
bool is_open_class(tree type) {
    return TREE_CODE(type) != UNION_TYPE && !LAMBDA_TYPE_P(type) && COMPLETE_TYPE_P(type)
        && answer_of(open_answers<Bare>, type, walk_for_an_open_field<Bare>);
}

// True when a default initialization of the type leaves a byte with no value (the
// open types).
template <Start Bare>
bool leaves_open(tree type) {
    type = strip_array_types(type);
    if (type == error_mark_node || TYPE_REF_P(type)) {
        return false;
    }
    if (CLASS_TYPE_P(type)) {
        return is_open_class<Bare>(TYPE_MAIN_VARIANT(type));
    }
    return SCALAR_TYPE_P(type) || TREE_CODE(type) == VECTOR_TYPE;
}

// The bases whose constructors the class inherits (`using Base::Base;`).  Such a
// constructor fills its base, and each other base and each field of the class keeps its
// default initialization.
std::set<tree> bases_of_inherited_constructors(tree type) {
    std::set<tree> bases;
    for (ovl_iterator item(CLASSTYPE_CONSTRUCTORS(type)); item; ++item) {
        tree const inherited = DECL_INHERITED_CTOR(STRIP_TEMPLATE(*item));
        if (inherited != NULL_TREE) {
            bases.insert(TYPE_MAIN_VARIANT(DECL_CONTEXT(OVL_FIRST(inherited))));
        }
    }
    return bases;
}

// True when a field or a base of the class is a finding, if the class can start bare.  The
// test reads no constraint, so each other class gets no question at all.
bool can_have_a_finding(tree type) {
    if (TREE_CODE(type) == UNION_TYPE || LAMBDA_TYPE_P(type)) {
        return false;
    }
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        bool const is_part = TREE_CODE(field) == FIELD_DECL && (DECL_FIELD_IS_BASE(field) || is_bare_field(field));
        if (is_part && leaves_open<Start::assumed>(TREE_TYPE(field))) {
            return true;
        }
    }
    return false;
}

// The finding open-field of each open field of the class, whose default constructor
// no user wrote.  INSTANCE is true for an instance of a template: its text goes into
// the entity.
void check_fields(tree type, bool is_instance) {
    if (!can_have_a_finding(type)) {
        return;
    }
    bool const starts_bare = type_has_non_user_provided_default_constructor(type) && !cannot_start_bare(type);
    std::set<tree> const inherited = bases_of_inherited_constructors(type);
    if (!starts_bare && inherited.empty()) {
        return;
    }
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (is_bare_field(field) && leaves_open(TREE_TYPE(field))) {
            // The first instance gives the finding of the line, so a later one prints no name.
            Place const place = place_of(DECL_SOURCE_LOCATION(field), Scope::tree);
            if (place.file != nullptr && !has_finding_at(Kind::open_field, place)) {
                std::string const name = qualified_name(field);
                add_finding(Kind::open_field, nullptr, place, is_instance ? name + " of " + type_text(type) : name);
            }
            continue;
        }
        if (TREE_CODE(field) != FIELD_DECL || !DECL_FIELD_IS_BASE(field) || !leaves_open(TREE_TYPE(field))) {
            continue;
        }
        // The inherited constructor of a different base leaves this base open.
        std::size_t const own = inherited.count(TYPE_MAIN_VARIANT(TREE_TYPE(field)));
        Place const place = place_of(DECL_SOURCE_LOCATION(TYPE_NAME(type)), Scope::tree);
        if (inherited.size() > own && place.file != nullptr && !has_finding_at(Kind::open_field, place)) {
            add_finding(Kind::open_field, nullptr, place,
                        "the base " + type_text(TREE_TYPE(field)) + " of " + type_text(type)
                            + " after an inherited constructor");
        }
    }
}

// True when a file of the tree declares the entity.  A field and a local stand in the
// file of their class and of their function, so the rule reads no other class and no
// other body.
bool is_of_the_tree(tree decl) {
    return decl != NULL_TREE && DECL_P(decl) && place_of(DECL_SOURCE_LOCATION(decl), Scope::tree).file != nullptr;
}

// The classes of the checks that can wait for the end of the unit.  The list is a root of
// the collections, so no collection frees such a class.
tree held_classes = NULL_TREE;

const ggc_root_tab held_class_roots[] = {
    {&held_classes, 1, sizeof(held_classes), &gt_ggc_mx_tree_node, &gt_pch_nx_tree_node},
    LAST_GGC_ROOT_TAB,
};

// Runs CHECK for the class now, and again at the end of the unit when a constraint of it is
// open.
template <class Check>
void check_with_class(tree type, Check check) {
    if (!state.is_unit_parsed) {
        held_classes = tree_cons(NULL_TREE, type, held_classes);
    }
    check_or_wait(CheckSubject{type, NULL_TREE}, check);
}

// PLUGIN_FINISH_TYPE: each class that the source defines.  The pattern of a template
// waits for its instances at the end of the unit.
void on_finish_type(void* gcc_data, void*) {
    tree const type = static_cast<tree>(gcc_data);
    if (type == NULL_TREE || type == error_mark_node || !CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type)
        || !is_of_the_tree(TYPE_NAME(type))) {
        return;
    }
    if (CLASSTYPE_TEMPLATE_INFO(type) != NULL_TREE && uses_template_parms(type)) {
        class_patterns.push_back(CLASSTYPE_TI_TEMPLATE(type));
        return;
    }
    if (processing_template_decl == 0 && can_have_a_finding(type)) {
        check_with_class(type, [type] { check_fields(type, false); });
    }
}

// What one body gives a value before a read.
struct BodyWrites {
    tree function = NULL_TREE;
    std::vector<tree> locals;
    // The locals and the fields that an initialization fills.
    std::set<tree> written;
    // The classes of the bases of *this that an initialization fills.
    std::set<tree> written_bases;
    // The array that each pointer of GCC walks.  GCC fills an array of a class in a loop
    // over such a pointer, which has no name.
    std::map<tree, tree> walked_arrays;
    bool delegates = false;
};

// The expression below the casts, the address and the element of an expression.
tree strip_to_a_part(tree expression) {
    while (expression != NULL_TREE
           && (CONVERT_EXPR_P(expression) || TREE_CODE(expression) == ADDR_EXPR
               || TREE_CODE(expression) == NON_LVALUE_EXPR || TREE_CODE(expression) == VIEW_CONVERT_EXPR
               || TREE_CODE(expression) == ARRAY_REF || TREE_CODE(expression) == POINTER_PLUS_EXPR)) {
        expression = TREE_OPERAND(expression, 0);
    }
    return expression;
}

// The variable or the field that an expression names.  A pointer of GCC that walks an
// array names the array.
tree named_part(tree expression, const BodyWrites& writes) {
    for (;;) {
        expression = strip_to_a_part(expression);
        if (expression == NULL_TREE) {
            return NULL_TREE;
        }
        bool const is_reference = TREE_CODE(expression) == INDIRECT_REF;
        tree const pointer = is_reference ? strip_to_a_part(TREE_OPERAND(expression, 0)) : expression;
        auto const walked = writes.walked_arrays.find(pointer);
        if (walked == writes.walked_arrays.end()) {
            return expression;
        }
        expression = walked->second;
    }
}

// Notes the target of an initialization: a local, a field or a base of *this.  GCC can
// split the initializer of an aggregate into one initialization of each field, so each
// part on the way to the object counts.  A base is *this with the type of the base.  An
// initialization of the whole *this is a call of a different constructor whose object GCC
// makes in place, such as `Range(int size) : Range(make(size)) {}`.
void note_target(tree target, BodyWrites& writes) {
    bool is_whole = true;
    for (target = named_part(target, writes); target != NULL_TREE; target = named_part(target, writes)) {
        if (VAR_P(target)) {
            writes.written.insert(target);
        }
        if (TREE_CODE(target) == INDIRECT_REF && is_this_parameter(strip_to_a_part(TREE_OPERAND(target, 0)))) {
            tree const type = TYPE_MAIN_VARIANT(TREE_TYPE(target));
            writes.written_bases.insert(type);
            writes.delegates = writes.delegates || (is_whole && type == DECL_CONTEXT(writes.function));
        }
        if (TREE_CODE(target) != COMPONENT_REF) {
            return;
        }
        is_whole = false;
        writes.written.insert(TREE_OPERAND(target, 1));
        target = TREE_OPERAND(target, 0);
    }
}

// True for the start of an array of a class with no initializer: GCC calls the default
// constructor of each element, and no user can have written it.
bool is_bare_array_start(tree code) {
    return TREE_CODE(code) == VEC_INIT_EXPR && VEC_INIT_EXPR_INIT(code) == NULL_TREE && !VEC_INIT_EXPR_VALUE_INIT(code);
}

// Notes the call of a constructor for an object.  A constructor that no user wrote fills
// no scalar, so its call does not count.  An object behind a named pointer is a different
// object, and the call gives the pointer no value.
void note_constructor_call(tree call, tree callee, BodyWrites& writes) {
    tree const argument = CALL_EXPR_ARG(call, 0);
    tree const object = named_part(argument, writes);
    bool const is_value_of_a_pointer =
        object != NULL_TREE && !is_this_parameter(object) && TYPE_PTR_P(TREE_TYPE(object));
    if (object == NULL_TREE || is_value_of_a_pointer) {
        return;
    }
    bool const is_of_this = is_this_parameter(object);
    if (!default_ctor_p(callee) || user_provided_p(callee)) {
        note_target(argument, writes);
        if (is_of_this) {
            writes.written_bases.insert(TYPE_MAIN_VARIANT(DECL_CONTEXT(callee)));
        }
    }
    writes.delegates = writes.delegates || (is_of_this && DECL_CONTEXT(callee) == DECL_CONTEXT(writes.function));
}

tree read_body_node(tree* node, int*, void* data) {
    BodyWrites& writes = *static_cast<BodyWrites*>(data);
    tree const code = *node;
    if (TREE_CODE(code) == DECL_EXPR && VAR_P(DECL_EXPR_DECL(code))) {
        writes.locals.push_back(DECL_EXPR_DECL(code));
    } else if (TREE_CODE(code) == INIT_EXPR && !is_bare_array_start(TREE_OPERAND(code, 1))) {
        tree const target = TREE_OPERAND(code, 0);
        tree const object = VAR_P(target) && DECL_ARTIFICIAL(target) && TYPE_PTR_P(TREE_TYPE(target))
                              ? named_part(TREE_OPERAND(code, 1), writes)
                              : NULL_TREE;
        if (object != NULL_TREE && object != target && (VAR_P(object) || TREE_CODE(object) == COMPONENT_REF)) {
            writes.walked_arrays.emplace(target, object);
        } else {
            note_target(target, writes);
        }
    } else if (TREE_CODE(code) == VEC_INIT_EXPR && !is_bare_array_start(code)) {
        note_target(VEC_INIT_EXPR_SLOT(code), writes);
    } else if (TREE_CODE(code) == CALL_EXPR && call_expr_nargs(code) > 0) {
        tree const callee = cp_get_callee_fndecl_nofold(code);
        if (callee != NULL_TREE && DECL_CONSTRUCTOR_P(callee)) {
            note_constructor_call(code, callee, writes);
        }
    }
    return NULL_TREE;
}

// The open fields and the open bases that a constructor of the source does not name before
// its body.
void check_constructor(tree function, const BodyWrites& writes) {
    bool const is_bare_default = default_ctor_p(function) && user_provided_p(function);
    tree const type = DECL_CONTEXT(function);
    if ((DECL_DEFAULTED_FN(function) && !is_bare_default) || writes.delegates || TREE_CODE(type) == UNION_TYPE
        || DECL_INHERITED_CTOR(function) != NULL_TREE) {
        return;
    }
    Place const place = place_of(DECL_SOURCE_LOCATION(function), Scope::tree);
    if (place.file == nullptr) {
        return;
    }
    std::vector<tree> parts;
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        bool const is_base = TREE_CODE(field) == FIELD_DECL && DECL_FIELD_IS_BASE(field);
        bool const is_written = writes.written.count(field) != 0
                             || (is_base && writes.written_bases.count(TYPE_MAIN_VARIANT(TREE_TYPE(field))) != 0);
        if ((is_base || is_bare_field(field)) && !is_written && leaves_open<Start::assumed>(TREE_TYPE(field))) {
            parts.push_back(field);
        }
    }
    // The first instance gives the finding of the line, so a later one prints no name.
    if (parts.empty() || has_finding_at(Kind::open_field, place)) {
        return;
    }
    char const* const kind = DECL_COPY_CONSTRUCTOR_P(function) ? "copy constructor"
                           : DECL_MOVE_CONSTRUCTOR_P(function) ? "move constructor"
                                                               : "constructor";
    check_with_class(type, [parts, place, kind] {
        std::string names;
        for (tree const field : parts) {
            if (leaves_open(TREE_TYPE(field))) {
                names += names.empty() ? "" : ", ";
                names += DECL_FIELD_IS_BASE(field) ? "the base " + type_text(TREE_TYPE(field)) : qualified_name(field);
            }
        }
        if (!names.empty()) {
            add_finding(Kind::open_field, nullptr, place, names + " after this " + kind);
        }
    });
}

// True when the local names a part of a different object and owns no storage: a name of
// a structured binding or the proxy of a capture.  GCC moves each local of a coroutine
// into its frame, so there a local with an expression of its own is a true object.  The
// names with the prefix _Coro_ are the parts of the frame that GCC makes.
bool is_name_of_a_part(tree local, tree function) {
    if (!DECL_HAS_VALUE_EXPR_P(local)) {
        return false;
    }
    return !DECL_COROUTINE_P(function) || DECL_DECOMPOSITION_P(local) || is_capture_proxy(local)
        || startswith(IDENTIFIER_POINTER(DECL_NAME(local)), "_Coro_");
}

// The locals of an open type with no initializer.
void check_locals(const BodyWrites& writes) {
    for (tree const local : writes.locals) {
        tree const type = strip_array_types(TREE_TYPE(local));
        if (TREE_STATIC(local) || DECL_EXTERNAL(local) || DECL_ARTIFICIAL(local) || DECL_NAME(local) == NULL_TREE
            || DECL_INITIAL(local) != NULL_TREE || is_name_of_a_part(local, writes.function) || CP_TYPE_CONST_P(type)
            || writes.written.count(local) != 0 || !leaves_open<Start::assumed>(type)) {
            continue;
        }
        Place const place = place_of(DECL_SOURCE_LOCATION(local), Scope::tree);
        if (place.file == nullptr || has_finding_at(CLASS_TYPE_P(type) ? Kind::open_object : Kind::open_local, place)) {
            continue;
        }
        std::string const name = IDENTIFIER_POINTER(DECL_NAME(local));
        check_with_class(type, [type, place, name] {
            if (leaves_open(type)) {
                add_finding(CLASS_TYPE_P(type) ? Kind::open_object : Kind::open_local, nullptr, place,
                            name + " of " + type_text(type));
            }
        });
    }
}

// PLUGIN_PRE_GENERICIZE: the body of each function that is no template, also of each
// instance.  GCC makes a constructor into clones, and the event of a clone has no body
// of the source, so the rule reads only the function that the source writes.  After an
// error GCC can drop an initializer that it cannot convert, so the rule reads no body.
void on_pre_genericize(void* gcc_data, void*) {
    tree const function = static_cast<tree>(gcc_data);
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL || DECL_SAVED_TREE(function) == NULL_TREE
        || DECL_CLONED_FUNCTION_P(function) || seen_error() || !is_of_the_tree(function)) {
        return;
    }
    BodyWrites writes;
    writes.function = function;
    cp_walk_tree_without_duplicates(&DECL_SAVED_TREE(function), read_body_node, &writes);
    if (DECL_CONSTRUCTOR_P(function)) {
        check_constructor(function, writes);
    }
    check_locals(writes);
}

// PLUGIN_GGC_MARKING: a template with no mark of the collection is free after it, so
// its record goes.  A class can be free too, so each kept answer goes.  Complexity:
// linear in the records.
void on_marking(void*, void*) {
    starts.clear();
    blocked_answers.clear();
    bare_part_answers.clear();
    open_answers<Start::asked>.clear();
    open_answers<Start::assumed>.clear();
    class_patterns.erase(std::remove_if(class_patterns.begin(), class_patterns.end(),
                                        [](tree pattern) { return !ggc_marked_p(pattern); }),
                         class_patterns.end());
}

}  // namespace

// The end of the unit: each instance of each template that the unit defines.  The key
// of the kind is its place, so the first instance that leaves a field open gives the
// one finding of the line.
void finish_open_fields() {
    if (!is_active) {
        return;
    }
    // A partial specialization gives the template of its primary one again.  The instances of
    // a member template stand below an instance of the class around it, whose own entry
    // still has a template parameter and names the member template of that instance.
    std::vector<tree> patterns;
    std::set<tree> seen;
    auto const add_pattern = [&patterns, &seen](tree pattern) {
        if (seen.insert(pattern).second) {
            patterns.push_back(pattern);
        }
    };
    for (tree const pattern : class_patterns) {
        add_pattern(pattern);
    }
    for (std::size_t position = 0; position < patterns.size(); ++position) {
        for (tree item = DECL_TEMPLATE_INSTANTIATIONS(patterns[position]); item != NULL_TREE; item = TREE_CHAIN(item)) {
            tree const type = TREE_VALUE(item);
            if (type == NULL_TREE || !TYPE_P(type) || !CLASS_TYPE_P(type)) {
                continue;
            }
            if (!uses_template_parms(type)) {
                if (COMPLETE_TYPE_P(type)) {
                    check_fields(type, true);
                }
            } else {
                add_pattern(CLASSTYPE_TI_TEMPLATE(type));
            }
        }
    }
}

void report_open_field(const Finding& finding) {
    const char* const entity = finding.entity.c_str();
    if (finding.kind == Kind::open_object) {
        error_at(finding.spelling, "this object has no initializer, and its class leaves a field with no value: %s",
                 entity);
        inform(finding.spelling, "write %<T value{};%>, so that each byte has a value before the first read");
    } else if (finding.kind == Kind::open_local) {
        error_at(finding.spelling, "this local has no initializer, so a read can find no value: %s", entity);
        inform(finding.spelling, "declare the local where its value is known, or give it a first value that is "
                                 "right on each path.  When each case of a switch fills it, return the value "
                                 "from each case of a function of its own");
    } else {
        // The entity of a constructor is `PARTS after this constructor`.
        std::size_t const after = finding.entity.rfind(" after this ");
        if (after != std::string::npos) {
            error_at(finding.spelling, "%s gives no value to: %s", finding.entity.substr(after + 7).c_str(),
                     finding.entity.substr(0, after).c_str());
        } else {
            error_at(finding.spelling,
                     "this field has no initializer, and an object of the class can keep it with no value: %s", entity);
        }
        bool const is_copy = finding.entity.find(" after this copy constructor") != std::string::npos
                          || finding.entity.find(" after this move constructor") != std::string::npos;
        if (is_copy) {
            inform(finding.spelling, "name each field and each base in the member initializers, before the body.  When "
                                     "the constructor copies each field, write %<= default%>");
        } else if (finding.entity.find(" after this constructor") != std::string::npos) {
            inform(finding.spelling, "name each field and each base in the member initializers, before the body.  An "
                                     "array that a loop fills takes %<{}%> there");
        } else if (finding.entity.find(" after an inherited constructor") != std::string::npos) {
            inform(finding.spelling, "write a constructor that names each base in place of the inherited one");
        } else {
            inform(finding.spelling, "plain class: write a constructor that takes the value.  Class template: write "
                                     "%<must_be_given%>.  Do not write %<= nullptr%> only to end this error.  "
                                     "foundation/core/MustBeGiven.h tells what each form of a field refuses");
        }
    }
    inform(finding.spelling, "a test of this refusal is a fixture that must not compile");
}

void register_open_field(const char* plugin_name) {
    is_active = true;
    register_callback(plugin_name, PLUGIN_FINISH_TYPE, on_finish_type, nullptr);
    register_callback(plugin_name, PLUGIN_PRE_GENERICIZE, on_pre_genericize, nullptr);
    register_callback(plugin_name, PLUGIN_GGC_MARKING, on_marking, nullptr);
    register_callback(plugin_name, PLUGIN_REGISTER_GGC_ROOTS, nullptr, const_cast<ggc_root_tab*>(held_class_roots));
}

}  // namespace crucible_plugin

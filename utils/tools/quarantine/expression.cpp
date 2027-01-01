// The family expression shape: the walk of a body, the rules proof-routes and
// refined-pre-subsumption, and the grants of the rule syscalls.  The walk
// reads each expression of a function body, of an initializer, of a default
// argument and of an unevaluated operand.  It gives the shapes of an
// expression their findings, such as a new-expression, an explicit temporary
// and an asm statement, and it gives each declaration that an expression
// names to the family owner.  It reads a quarantined file, a file of the
// language and a base file in its sentinel unit (is_walked_file of plugin.h).
//
// PLUGIN_PRE_GENERICIZE gives the body of each function that is not a
// template.  The body of a template instantiation is not read, because its
// pattern is read instead.  The event of a member access gives a dependent
// member that only the instantiation resolves (the folded names of owner.cpp).
// An instantiation of a template of a quarantined file gives only the types
// that it deduces for the placeholders of its template (check_instantiation).
// The function of the dynamic initializers of the unit is read too.
//
// An unevaluated operand makes no object, and each library name in it is a
// use: the operand of a sizeof, an alignof, a noexcept, a decltype, a type
// trait and a requires-expression, the condition of a static_assert, the
// definition of a concept and each requires-clause.  The walk does not read
// the operand of a reflection, because a query that the front end folds gives
// a reflection of an entity that the source does not spell.
//
// The walk cannot see what the front end keeps as no tree, or as a tree with
// no source location: a dependent member of a template, and a
// using-declaration and a using-directive of namespace scope.  Outside a
// template, the front end folds a constant expression while it parses: an
// alignof, a noexcept, a type trait, a requires-expression, a static_assert,
// and the initializer of a variable when a call in it gives a constant, also a
// call of a builtin such as strlen.  The events of the parser give each name
// that the source spells there, also in the operand of a reflection (the
// folded names of owner.cpp).  An operator gives no such event.  The libstdc++
// assertions of the Debug, TSan and UBSan-strict presets stop some of these
// folds, so a call such as std::optional::operator-> in an initializer can be
// a finding in those presets and not in Release.  A constructor, a destructor
// and a conversion function of a library class are not findings: the compiler
// calls them for an object that the plugin reports where the code declares
// it.  The controls of the plugin witness in utils/plants/quarantine/ pin each
// such gap.
//
// Proof routes (the rule proof-routes)
//     A proof type attests to a fact that it cannot see, and only its door
//     builds it.  A class is a proof type when a witness row of the rule table
//     names it, by its qualified name with no template arguments.  A class of
//     namespace foundation or fixy is a proof type too when it has the proof
//     shape of test/fixy/test_forgeable_proofs.cpp: it is no union and no
//     aggregate, it declares a constructor, and each public constructor that
//     is not deleted, not a copy and not a move takes a proof type.  The
//     implicit default constructor counts.  The walk does not declare it: it
//     is closed when a base or a member with no initializer of its own is a
//     reference or a proof type (closes_lazy_default).  A public constructor
//     template takes a proof type when a parameter of its pattern names one.  A
//     constructor that takes an object of the same class template by a move
//     counts as a move (takes_own_template).
//     A specialization that is not complete has the shape of its pattern.  A
//     type holds a proof type when it is one, or through a pointer, a
//     reference, an array, a template argument, or a base or a data member by
//     value of a complete class, at each depth.
//     A route builds a proof with no call to its door.  Each route is a kind:
//       union           each union definition (PLUGIN_FINISH_TYPE), also an
//                       anonymous one and the pattern of a union template
//       pointer-cast    a static_cast, a reinterpret_cast or a bit_cast to a
//                       pointer or a reference whose target holds a proof
//                       type.  Outside a template, the cast is a conversion at
//                       a place where the source spells static_cast or
//                       reinterpret_cast.  A cast of nullptr and a cast to a
//                       function pointer give no pointer to storage.  The front
//                       end removes a cast with no side effect whose value the
//                       code discards, and a cast to the type of its operand.
//                       Neither gives a pointer that the code keeps.  A cast
//                       to a base of the class of its source views a
//                       subobject, also at an offset, so it builds no object
//       allocator      a type that holds std::allocator, allocator_traits or
//                       polymorphic_allocator of a type that holds a proof
//                       type, through a written template argument: in a
//                       declaration, a base, an alias of a namespace or of a
//                       class (check_route_alias), a signature, a type that an
//                       expression names, a temporary that the source spells,
//                       and a call of a member of such a class.
//                       The allocator of a default argument, as in
//                       std::vector<P>, makes no object that can allocate
//       function-specialization
//                       an explicit specialization of a function template.
//                       It is a friend of each class that befriends the
//                       template, so a specialization of a door builds the
//                       proof with no call of the door
//       member-pointer-specialization
//                       an explicit specialization whose template arguments
//                       hold a pointer to a member.  The access check does not
//                       apply to the arguments of an explicit specialization,
//                       so a pointer to a private member escapes through one
//       friend-template-specialization
//                       an explicit or a partial specialization of a class
//                       template that a class of include/ befriends with a
//                       template friend, outside the file that defines the
//                       template with a body.  The specialization is a friend
//                       of that class
//       explicit-instantiation
//                       each explicit instantiation directive, also an
//                       explicit instantiation declaration.  The access check
//                       does not apply to the names in a directive, so a
//                       pointer to a private member can escape through one
//       raw-allocation  a call of operator new, operator new[], malloc,
//                       calloc, realloc or aligned_alloc, of each namespace
//                       and class, whose arguments hold a sizeof of a type
//                       that holds a proof type.  The operand of the sizeof
//                       is a type, or an expression with that type.  A cast of
//                       that storage makes a proof with no call to its door
//       synchronized-friend
//                       a friend function or friend function template of a
//                       class that states synchronized{} (foundation/Transfer.h,
//                       PLUGIN_FINISH_TYPE), and a friend class of it that can
//                       reach it: through a field, a parameter of a member
//                       function, or a template argument of the friend.  A
//                       friend class that is a template parameter, a class
//                       template or an incomplete class can reach it, so the
//                       walk fails closed.  The check of the statement reads
//                       each door of the class through reflection, and a door
//                       that writes plain state takes a proof.  GCC 16 gives no
//                       friend of a class to reflection, so the check cannot read
//                       a friend, and a friend that writes plain state would take
//                       no proof.  The route retires when GCC gives the friends
//                       of a class to reflection and the check reads them, or
//                       when the base admits no such friend on a class that
//                       states synchronized{}.  KEY is the class and the friend
//       downcast        a cast in a quarantined file that makes a pointer or a
//                       reference to a class from a pointer or a reference to
//                       one of its base classes: a static_cast, a
//                       reinterpret_cast, a cast of C or a functional cast.
//                       Each finding is an error in each mode.
//                       The target class holds a proof type or not.  A capture
//                       gate of the base reads the type of each capture, and
//                       the tree has no virtual function.  So a reference to a
//                       base class reaches the object of the derived class only
//                       through such a cast, and the gate cannot read that
//                       object.  The kind reads each body that a build
//                       compiles: a body that is no template, and each
//                       instance of a template that a quarantined file
//                       defines, where a cast to a template parameter has its
//                       two classes.  A template with no instance in a build
//                       gives no line, because no program runs its casts, and
//                       the kind reads no pattern.  A cast of the base gives
//                       no line, also in an instance of a base template for a
//                       class of a quarantined file.  An upcast, a cast to the class of
//                       the operand, a cast that adds const, std::move and
//                       std::forward change no class, so they give no line.
//                       KEY is BASE -> DERIVED, the two classes with no
//                       cv-qualifier.  The line counts at the place of the
//                       cast.  A cast in the initializer of a variable or of a
//                       data member counts at the place of that object.  The
//                       front end gives the conversion of a cast to a
//                       reference no location: such a cast counts at the place
//                       of the nearest expression with a location.  Two casts
//                       of one statement with the same two classes give one
//                       line.  The front end folds two casts of an address
//                       through void in one expression into one conversion,
//                       and the kind reads that conversion.  The kind also
//                       reads a cast of a pointer to a member function of a
//                       derived class to a pointer to a member function of a
//                       base class: a call through it runs the member
//                       function of the derived class on the object behind a
//                       reference to the base class.  Such a cast counts at
//                       the address of the member function.  The front end
//                       folds an access through a constant pointer to a data
//                       member into a conversion of the address of the
//                       object to a pointer to the type of the member, and a
//                       constant offset.  So the cast of a pointer to a data
//                       member of a derived class leaves only that shape: a
//                       conversion of a pointer or a reference to a class to
//                       a pointer or a reference to a type, at an offset
//                       where the class and its base classes hold no data
//                       member of that type (is_member_downcast).  KEY is
//                       then BASE -> TYPE at byte OFFSET, because the fold
//                       keeps no name of the derived class.  A pointer to a
//                       member of the class or of a base class gives no line.
//                       A pointer to a data member that a variable keeps
//                       gives an offset that is no constant, and the kind
//                       raw-function-pointer of the rule quarantine refuses
//                       the variable.  GCC refuses a cast pointer to a data
//                       member as a template argument.  The kind does not
//                       read a cast of a pointer to void that a variable
//                       keeps, which the kind cast-from-void of the rule
//                       banned refuses
//     GCC keeps no tree of the explicit instantiations and of the sizeof of a
//     raw allocation that a plugin can read.  At the
//     end of the parse, an explicit instantiation of a class has the place of
//     its template, and an explicit instantiation of a function is on no list.
//     Outside a template, GCC folds each sizeof in the arguments of a call to
//     a constant before PLUGIN_PRE_GENERICIZE.  The patched GCC gives two
//     events of the parser for them (utils/toolchain/gcc/patches/0004-*.patch).
//     PLUGIN_EXPLICIT_INSTANTIATION gives each directive with its place.
//     PLUGIN_SIZEOF_OR_ALIGNOF gives each sizeof before the fold.  The plugin
//     keeps the place of each sizeof of a proof type, and a call of an
//     allocation function whose source range holds such a place is the route.
//     An instantiation of a template gives no event, so the sizeof of a
//     template parameter is no route.
//     The entity of a finding is ROUTE: KEY.  KEY is the name of the union,
//     the qualified name of the proof type, the qualified name of the
//     specialized template, or the instantiated class or declaration with its
//     template arguments.  The place of a route is the expansion point of its
//     location, so a route that a macro forms counts in the file that expands
//     the macro.
//
// Pointer pairs (the rule quarantine)
//     An order compare (<, <=, >, >= or <=>) or a subtraction whose two
//     operands have a pointer type is the kind pointer-pair, in a quarantined
//     file only.  The order and the difference of the addresses of two
//     objects are not defined.  AddressSanitizer reports them only on a path
//     that a test runs, and not for two objects of one block of an arena.  An
//     equality compare is defined, so it is no finding.  The walk of the
//     bodies, the walk of each instance of a template of a quarantined file
//     and the walk of a folded initializer read each such node.  The walk of
//     a defaulted operator of a quarantined class reads the compare of each
//     member that the front end writes, at the place of the member.  An
//     operation in an unevaluated operand computes no value, so it gives no
//     finding.  The doors of the base are the size of a View, fixy::find,
//     fixy::is_window_of, fixy::offset_of and BumpArena::position_of.  The
//     entity is the operator and the type of the left operand.
//     The limits: a pair inside a library template, such as std::less or
//     std::distance of two pointers, is in an instance that the walk does
//     not read.  An instance of a template of the base is a place of the
//     base.  A constant that the front end folds and keeps as no tree, such
//     as a template argument, the bound of an array or a case label, gives no
//     finding.  A pair of two pointers to a function counts too.
//
// Casts into an enumeration (the rule quarantine)
//     A cast of a number, a bool or a value of another enumeration into an
//     enumeration with enumerators is the kind enum-cast, in a quarantined
//     file only.  The cast can make a value that names no enumerator, and a
//     switch over the enumerators then takes no arm.  The doors of the base
//     are fixy::enum_from, which gives no value for a number that names no
//     enumerator, and fixy::enum_from_field, which reads a field whose each
//     value names an enumerator.  An enumeration with no enumerator, such as
//     std::byte, and an enumeration with the mark open_values of
//     foundation/ByteSeal.h take each value of the underlying type.
//     Outside a template, a cast is a conversion to the enumeration from a
//     number, or the location wrapper of a constant of the enumeration that a
//     fold of such a conversion gives.  A cast with an operand counts also
//     when its constant names an enumerator: the source writes the
//     enumerator.  An empty brace E{}, E x{} or E() is the value 0, the
//     InitSafe form of a field, and it counts only when 0 names no
//     enumerator.  Its place is the variable, the data member of a default
//     member initializer, or the return.  The front end keeps a cast of a
//     constant as a wrapper, and an empty brace mostly as a bare constant, so
//     a wrapper counts as an empty brace only when the source spells {} there
//     (spells_empty_brace_at).  The fold of flag ? E::one : E::zero into a
//     conversion of flag has its caret at the '?', so it is no cast
//     (spells_enum_cast_at).  A change of cv-qualifiers and the read of a bit
//     field of the enumeration are no casts.  In a template body, a static_cast and a functional cast to an
//     enumeration that does not depend on a parameter count in the pattern.
//     The body of each instantiation of a template of a quarantined file
//     counts too, so a cast to a parameter of the template counts at the
//     place of the cast.  The front end folds the initializer of a constant
//     while it parses, and PLUGIN_FOLDED_INITIALIZER gives the tree before the
//     fold.  The places of the base are no places of the kind, so the door of
//     the base and each instance of it give no finding.
//     The front end folds some constant expressions while it parses and keeps
//     no tree of them: the condition of a static_assert, a template argument,
//     a bound of an array, a case label and the condition of an if constexpr.
//     A cast there gives no finding.  A braced cast in a template that no
//     unit instantiates gives no finding, because the pattern keeps a braced
//     cast as a list with no location.  A zero that a value initialization
//     gives with no brace in the source, such as a data member with no
//     initializer in S s{}, gives no finding: each field has an initializer
//     (InitSafe).  The entity is ENUMERATION from TYPE, ENUMERATION from the
//     constant VALUE, or ENUMERATION from the empty brace.
//
// Raw sizes (the rule quarantine)
//     A size door takes a size or an index as one argument: a function of a
//     size-door row of the rule table, at the position of its row, the
//     constructor of a count of elements or of bytes (a Quantity of the unit
//     Element or Byte, such as ElementCount and ByteCount) from its number,
//     and the subscript operator of a class of a base file, at its index.  So
//     each door that takes an ElementCount or a ByteCount reads its count at
//     the constructor, and the pattern of a template keeps
//     ElementCount{a * b} as a functional cast that the walk reads the same
//     way.  A sum or a
//     product of an unsigned type of 64 bits with no constant operand as that
//     argument is the kind raw-size-arithmetic, in a quarantined file only.
//     Such a sum can wrap with no report, and the door then sizes an
//     allocation or reads an element with a wrong value.  The walk strips the
//     conversions of the argument, and it follows a const local of the
//     function to its initializer one time.  A call of the strict family, of
//     a checked, wrapping or saturating form, or of each other function is
//     no sum, so it gives no finding.  A constant operand, as in count * 8 or
//     cursor + 1, gives no finding: its bound is in the source.  The walk
//     reads the other operand of such a sum or product, so (a + b) * 4 counts,
//     and so does a * 8 + b * 4, which the front end folds to (a * 2 + b) * 4.  A sum of 32
//     bits gives no finding, because the conversion to the size happens
//     after the sum.  The walk reads the pattern of a template and each body
//     that is no template.  It does not read a local that is not const, a
//     difference, a signed sum, or a sum that a helper function computes.
//     The places of the base are no places of the kind.  The entity is the
//     door and the operator, such as foundation::core::mint_heap_array (*).
//
// Refined parameters (the rule refined-pre-subsumption)
//     A parameter of a specialization of fixy::Refinement, the class of
//     fixy::Refined and fixy::SealedRefined, carries the proof of the
//     predicate of its first template argument.  The cite row of the class of
//     that predicate gives the decide procedures that test it.  A call of
//     decide::PROCEDURE in the expansion of CRUCIBLE_PRE, CRUCIBLE_PRE_FAST or
//     CRUCIBLE_PRE_MSG, in the body of the same function, whose arguments name
//     the parameter, is the finding retest.  Its entity is FUNCTION:
//     PARAMETER: decide::PROCEDURE.  A lambda has a body of its own.
//
// Grants (the rule syscalls)
//     A grant row of the rule table names a grant file, its alias, the
//     enumeration of the system calls and the door files.  The code of the
//     grant file is each body of the grant file, and each expression that a
//     macro body of the grant file spells, in each file that expands the
//     macro.  The unit keeps the facts of a grant file from the point where
//     the preprocessor enters the file (PLUGIN_INCLUDE_FILE), so the facts of
//     a macro body do not depend on the order of the walks of the unit.  A
//     unit reads the grant file when it walks a body of the grant file or
//     expands a macro body of it.  In a unit that reads the grant file, that
//     code issues these
//     system calls, each one an enumerator NAME of the enumeration:
//       * a call or the address of the function NAME of the global namespace
//         of a library header
//       * a call of syscall() with the number of the macro SYS_NAME, or a call
//         of the function of a primitive row whose first argument is the
//         enumerator NAME
//       * a call of a function of a door file, which stands for the system
//         call of each grant key GrantKey<NAME> among the types of its
//         parameters (fixy/os/GrantKey.h).  A door issues only the calls of
//         its keys, and the grant file makes each key from its alias, so the
//         plugin reads no body of a door.  A key whose call a template
//         parameter gives names no call
//     At the end of the parse the unit compares that set with the enumerators
//     that the type of the alias names.  A system call that one set does not
//     hold is the finding not-granted or not-issued, and the line compared
//     names the grant file in each unit that compared the sets.  A grant file
//     whose alias, enumeration, grants or calls the unit cannot read gives
//     unread-grant.  A macro body that no unit expands issues nothing, because
//     no build compiles it.

#include "plugin.h"

namespace crucible_plugin {

namespace {

// The walk of one body visits each node one time, so it stays linear when
// subtrees are shared.  A declaration is one shared node for all of its uses,
// so each expression reads the declarations that are its operands: each use
// then counts, at the location of the expression that holds it.
struct RefinedParameter {
    tree parameter = NULL_TREE;
    const CiteRow* cite = nullptr;
};

// The places that one walk of a compiled body keeps for the casts to a
// derived class.
struct DowncastPlaces {
    // The place of the variable or the data member whose initializer the walk
    // reads, or UNKNOWN_LOCATION (walk_initializers).
    location_t initialized = UNKNOWN_LOCATION;
    // The conversion under the last null test with a location, and the place
    // of that test.  A cast to a pointer of a derived class whose base class is
    // not the first is a null test of the pointer with the location of the
    // cast, and the conversion under it has none.
    tree tested = NULL_TREE;
    location_t tested_place = UNKNOWN_LOCATION;
    // The conversion under the last sum of a pointer and a constant offset.
    // The sum gives the offset of a folded access through a pointer to a data
    // member, so the conversion under it is no access at the offset 0.
    tree offset_conversion = NULL_TREE;
};

struct BodyWalk {
    location_t last = UNKNOWN_LOCATION;
    // True while the walk reads a destructor registration of the front end,
    // whose nodes keep the place of its object (registered_object).
    bool is_place_pinned = false;
    bool is_pattern = false;
    // True while the walk reads a part that the front end made to end an object
    // (walk_made_end).
    bool is_in_made_end = false;
    hash_set<tree>* visited = nullptr;
    // The nodes of the unevaluated operands (the pointer pairs).
    hash_set<tree> unevaluated;
    // The function whose body the walk reads, or null for an initializer.
    tree function = NULL_TREE;
    // The refined parameters of the function (the refined parameters).
    std::vector<RefinedParameter> refined;
    // The grant row of the grant file that holds the code, or null (the
    // grants).
    const GrantRow* grant = nullptr;
    // The initializer of each const local of the body, by its declaration,
    // from the statement that initializes it (the raw sizes).  The front end
    // keeps no initial value of a local whose initializer calls a function.
    std::unordered_map<tree, tree> local_initializers;
    // The places of the casts to a derived class.
    DowncastPlaces casts;
};

// The identifiers that the family compares, interned one time.
struct Names {
    tree refinement = NULL_TREE;
    tree decide = NULL_TREE;
    tree syscall = NULL_TREE;
    std::unordered_set<tree> cited;  // each procedure of a cite row
    // the proof routes.
    tree bit_cast = NULL_TREE;
    tree allocator = NULL_TREE;
    tree allocator_traits = NULL_TREE;
    tree polymorphic_allocator = NULL_TREE;
    tree foundation = NULL_TREE;
    tree fixy = NULL_TREE;
    tree static_cast_keyword = NULL_TREE;
    tree reinterpret_cast_keyword = NULL_TREE;
    // The names of the allocation functions of the route raw-allocation, other
    // than the operators new.
    std::unordered_set<tree> allocators;
    // The last name of the class of each witness row, which a test asks before
    // it makes a qualified name, and the count of the rows that gave them
    // (is_witnessed).
    std::unordered_set<tree> witnessed_last_names;
    std::size_t witness_count = 0;
    // The last name of each size-door row, which a call compares before it
    // makes a qualified name (the raw sizes).
    std::unordered_set<tree> size_door_last_names;
    // The last name of the function of each primitive row, which a call
    // compares before it makes a qualified name (the grants).
    std::unordered_set<tree> primitive_last_names;
    // The name of the template Quantity of foundation/core/Quantity.h, whose
    // instance with the unit Element or Byte is a count of elements or of
    // bytes (the raw sizes).
    tree quantity = NULL_TREE;
};

Names names;

// The depth of no class that the walk of held_proof_of reads at this time.
constexpr std::size_t kNoOpenRead = ~std::size_t{0};

// The answers of the type walks of the proof routes, keyed by tree.  Each
// collection clears them, because a collection can free a tree and reuse its
// address.
struct Caches {
    std::unordered_map<tree, bool> proof_class;
    std::unordered_map<tree, tree> held_proof;
    std::unordered_map<tree, tree> allocator_proof;
    // The classes whose parts the walk of held_proof_of reads at this time,
    // each with its depth in that walk, and the lowest depth of such a class
    // that the walk of the current class read again.  A null answer that read
    // a class of a lower depth is no answer of its own class, so the cache
    // does not keep it.
    std::unordered_map<tree, std::size_t> held_proof_open;
    std::size_t held_proof_low = kNoOpenRead;
};

Caches caches;

// The facts of the proof routes that the end of the unit reads: each class
// template that a class of include/ befriends with a template friend, and
// each class template with a parameter that is no type, whose explicit
// specializations can hold a pointer to a member.  The bindings of its scope
// keep a template decl of a namespace or a class to the end of the parse, and
// the walk of the end of the parse reads the lists (the collections of
// plugin.h).
struct RouteTemplates {
    std::vector<tree> befriended;
    std::unordered_set<tree> befriended_seen;
    std::vector<tree> value_parameters;
    std::unordered_set<tree> value_parameters_seen;
};

RouteTemplates route_templates;

// The place of each sizeof of a type that holds a proof type, in the sequence
// of the parse, with the qualified name of that proof type (the route
// raw-allocation).  The entries hold no tree, so a collection frees nothing
// that they name.
struct ProofSize {
    location_t location = UNKNOWN_LOCATION;
    std::string proof;
};

std::vector<ProofSize> proof_sizes;

// ── The findings of the family ──────────────────────────────────────────

// A finding of a rule with a base scope: it counts in a quarantined file, and
// in a base file only in the sentinel unit of that file (counts_in_unit).
void record_in_unit(Kind kind, location_t location, const std::string& entity) {
    Place place = place_of(location, Scope::quarantine);
    if (counts_in_unit(place)) {
        add_finding(kind, nullptr, place, entity);
    }
}

// A finding of the proof routes, with the entity ROUTE: KEY, at the expansion
// point of LOCATION (expansion_place).  It counts as a finding of a rule with
// a base scope does (counts_in_unit).
void record_route(Kind kind, location_t location, const std::string& key) {
    Place place = expansion_place(location);
    if (counts_in_unit(place)) {
        add_finding(kind, nullptr, place, std::string(kind_name(kind)) + ": " + key);
    }
}

// ── The proof types (the proof routes) ──────────────────────────────────

// A passkey chain is at most a key, a token that takes the key, and a carrier
// that takes the token, as max_gate_depth of test_forgeable_proofs.cpp.  The
// bound stops a cycle of types whose constructors take each other.
constexpr int kGateDepth = 4;

bool is_proof_class(tree type, int depth);

// The class whose constructors decide the shape of TYPE: the class itself
// when it is complete, else the pattern of its template.
tree shape_source(tree type) {
    if (COMPLETE_TYPE_P(type)) {
        return type;
    }
    tree general = general_template_of(type);
    tree result = general != NULL_TREE ? DECL_TEMPLATE_RESULT(general) : NULL_TREE;
    return result != NULL_TREE && TREE_CODE(result) == TYPE_DECL ? TREE_TYPE(result) : type;
}

// True when a public constructor CONSTRUCTOR takes a proof type, so that only
// a holder of that proof can call it.
bool is_gated_constructor(tree constructor, int depth) {
    for (tree parameter = FUNCTION_FIRST_USER_PARMTYPE(constructor);
         parameter != NULL_TREE && parameter != void_list_node; parameter = TREE_CHAIN(parameter)) {
        tree type = non_reference(TREE_VALUE(parameter));
        if (type != NULL_TREE && CLASS_TYPE_P(type) && is_proof_class(type, depth + 1)) {
            return true;
        }
    }
    return false;
}

// True when a public constructor CONSTRUCTOR takes an object of the class template
// GENERAL by a move, such as the build of an owner of a member from an owner of a
// function (foundation/core/Storage.h).  It builds a proof from a proof of the same
// template, as a move does.  is_gated_constructor would ask that template about the
// same constructor again, up to the bound of the depth.
bool takes_own_template(tree constructor, tree general) {
    tree parameter = FUNCTION_FIRST_USER_PARMTYPE(constructor);
    if (general == NULL_TREE || parameter == NULL_TREE || parameter == void_list_node) {
        return false;
    }
    tree type = TREE_VALUE(parameter);
    return type != NULL_TREE && TYPE_REF_P(type) && TYPE_REF_IS_RVALUE(type)
        && general_template_of(TREE_TYPE(type)) == general;
}

// True when the implicit default constructor of the complete class SOURCE,
// which the compiler has not declared yet, is closed: a base or a member with
// no initializer of its own is a reference or a proof type, so no code
// outside a door can build it.  The walk declares nothing.  The declaration
// of the constructor tests the constraints of the constructors of each
// subobject, and such a test can instantiate a function that the unit never
// calls, at a place where its types are not complete yet.  A subobject of a
// class that is no proof type and has no default constructor makes no value
// of SOURCE either, and the walk takes it as open.  Complexity: O(fields) for
// each class, with the bound kGateDepth on the depth.
bool closes_lazy_default(tree source, int depth) {
    for (tree field = TYPE_FIELDS(source); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) != FIELD_DECL || (!DECL_FIELD_IS_BASE(field) && DECL_INITIAL(field) != NULL_TREE)) {
            continue;
        }
        tree type = strip_array_types(TREE_TYPE(field));
        if (TYPE_REF_P(type) || (CLASS_TYPE_P(type) && is_proof_class(type, depth + 1))) {
            return true;
        }
    }
    return false;
}

// The proof shape of the proof routes, with no test of the namespace.
// Complexity: O(constructors * parameters) for each class.
bool has_proof_shape(tree type, int depth) {
    tree source = shape_source(type);
    if (TREE_CODE(source) != RECORD_TYPE || (COMPLETE_TYPE_P(source) && CP_AGGREGATE_TYPE_P(source))) {
        return false;
    }
    // A class has a copy constructor and a move constructor, which the
    // compiler can declare only on a use.  The implicit default constructor
    // is public, so it is open unless a subobject closes it.
    bool declares_constructor =
        COMPLETE_TYPE_P(source) && (CLASSTYPE_LAZY_COPY_CTOR(source) || CLASSTYPE_LAZY_MOVE_CTOR(source));
    if (source == type && COMPLETE_TYPE_P(source) && CLASSTYPE_LAZY_DEFAULT_CTOR(source)) {
        if (!closes_lazy_default(source, depth)) {
            return false;
        }
        declares_constructor = true;
    }
    // A constructor template is gated when a parameter of its pattern names
    // a proof type, as the erasure constructor of a Permission takes a key.
    for (ovl_iterator candidate(CLASSTYPE_CONSTRUCTORS(source)); candidate; ++candidate) {
        tree constructor = *candidate;
        tree function = TREE_CODE(constructor) == TEMPLATE_DECL ? DECL_TEMPLATE_RESULT(constructor) : constructor;
        if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL) {
            continue;
        }
        declares_constructor = true;
        bool is_closed = (DECL_LANG_SPECIFIC(function) != nullptr && DECL_DELETED_FN(function))
                      || DECL_COPY_CONSTRUCTOR_P(function) || DECL_MOVE_CONSTRUCTOR_P(function)
                      || TREE_PRIVATE(function) || TREE_PROTECTED(function)
                      || takes_own_template(function, general_template_of(type));
        if (!is_closed && !is_gated_constructor(function, depth)) {
            return false;
        }
    }
    return declares_constructor;
}

// True when a witness row of the rule table names the class TYPE.  The last
// name answers most classes before a qualified name is made.  Each new local
// row makes the set of the last names again.
bool is_witnessed(tree main_type) {
    tree decl = TYPE_MAIN_DECL(main_type);
    load_local_rows_of(decl);
    if (names.witness_count != state.table.witnesses.size()) {
        names.witness_count = state.table.witnesses.size();
        for (const std::string& witness : state.table.witnesses) {
            std::size_t last = witness.rfind("::");
            names.witnessed_last_names.insert(
                get_identifier(last == std::string::npos ? witness.c_str() : witness.c_str() + last + 2));
        }
    }
    tree name = decl != NULL_TREE ? DECL_NAME(decl) : NULL_TREE;
    return name != NULL_TREE && names.witnessed_last_names.count(name) != 0
        && state.table.witnesses.count(qualified_name(decl)) != 0;
}

// True when TYPE is a proof type (the proof routes).  The cache keeps the
// answer of each class at the depth 0.
bool is_proof_class(tree type, int depth) {
    if (type == NULL_TREE || depth > kGateDepth) {
        return false;
    }
    tree main_type = TYPE_MAIN_VARIANT(type);
    if (TREE_CODE(main_type) != RECORD_TYPE || !CLASS_TYPE_P(main_type) || LAMBDA_TYPE_P(main_type)
        || TYPE_MAIN_DECL(main_type) == NULL_TREE) {
        return false;
    }
    if (depth == 0) {
        auto cached = caches.proof_class.find(main_type);
        if (cached != caches.proof_class.end()) {
            return cached->second;
        }
    }
    bool is_proof = is_witnessed(main_type);
    if (!is_proof) {
        tree top = top_namespace(TYPE_MAIN_DECL(main_type));
        bool is_base = top != global_namespace && (DECL_NAME(top) == names.foundation || DECL_NAME(top) == names.fixy);
        is_proof = is_base && has_proof_shape(main_type, depth);
    }
    if (depth == 0) {
        caches.proof_class.emplace(main_type, is_proof);
    }
    return is_proof;
}

tree held_proof_of(tree type, int depth);

// The proof type that a template argument holds, or null.
tree held_proof_of_argument(tree argument, int depth) {
    if (argument == NULL_TREE || argument == error_mark_node || depth >= kTypeDepth) {
        return NULL_TREE;
    }
    if (ARGUMENT_PACK_P(argument)) {
        tree arguments = ARGUMENT_PACK_ARGS(argument);
        for (int index = 0; index < TREE_VEC_LENGTH(arguments); ++index) {
            if (tree found = held_proof_of_argument(TREE_VEC_ELT(arguments, index), depth + 1)) {
                return found;
            }
        }
        return NULL_TREE;
    }
    return TYPE_P(argument) ? held_proof_of(argument, depth + 1) : NULL_TREE;
}

// The proof type that a base or a data member by value of the complete class
// TYPE holds, or null.  A member that is a pointer or a reference names an
// object that the class does not hold, so a cast to the class makes no such
// object.  Complexity: linear in the bases and the fields of the class.
tree held_proof_of_part(tree type, int depth) {
    if (tree binfo = TYPE_BINFO(type)) {
        for (unsigned index = 0; index < BINFO_N_BASE_BINFOS(binfo); ++index) {
            if (tree found = held_proof_of(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)), depth + 1)) {
                return found;
            }
        }
    }
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) != FIELD_DECL || DECL_FIELD_IS_BASE(field)) {
            continue;
        }
        tree field_type = strip_array_types(TREE_TYPE(field));
        if (TYPE_PTR_P(field_type) || TYPE_REF_P(field_type)) {
            continue;
        }
        if (tree found = held_proof_of(field_type, depth + 1)) {
            return found;
        }
    }
    return NULL_TREE;
}

// The proof type that TYPE holds: the type itself, or through a pointer, a
// reference, an array, a template argument, the pattern of a pack expansion,
// or a base or a data member by value of a complete class.  A cast to a
// pointer of a class that holds a key as a member makes that key with no call
// of its door, as a cast to a pointer of the key does.  Returns null when it
// holds none.  A class that reaches itself through a template argument, as a
// class with a Box of itself does, reads null at the second visit, so the walk
// ends.  The cache keeps a found proof type.  It keeps a null answer only for
// a complete class whose walk read again no open class of a lower depth: the
// parts of a class that is not complete can come later in the unit, and the
// answer of a cycle to an outer class depends on the class where the walk
// started.  A cycle back to the class itself adds no type, so that answer
// stays in the cache.  Complexity: O(distinct types in the type tree), apart
// from a class in a cycle through an outer class, which each walk reads again.
tree held_proof_of(tree type, int depth) {
    for (; type != NULL_TREE && depth < kTypeDepth; ++depth) {
        if (TREE_CODE(type) == TYPE_PACK_EXPANSION) {
            type = PACK_EXPANSION_PATTERN(type);
            continue;
        }
        if (TREE_CODE(type) != POINTER_TYPE && TREE_CODE(type) != REFERENCE_TYPE && TREE_CODE(type) != ARRAY_TYPE) {
            break;
        }
        type = TREE_TYPE(type);
    }
    if (type == NULL_TREE || depth >= kTypeDepth || TREE_CODE(type) != RECORD_TYPE || !CLASS_TYPE_P(type)) {
        return NULL_TREE;
    }
    tree main_type = TYPE_MAIN_VARIANT(type);
    auto cached = caches.held_proof.find(main_type);
    if (cached != caches.held_proof.end()) {
        return cached->second;
    }
    if (auto open = caches.held_proof_open.find(main_type); open != caches.held_proof_open.end()) {
        caches.held_proof_low = std::min(caches.held_proof_low, open->second);
        return NULL_TREE;
    }
    tree found = is_proof_class(main_type, 0) ? main_type : NULL_TREE;
    // The open classes form a stack, so the count of them is the depth of
    // this class in the walk.
    std::size_t const open_depth = caches.held_proof_open.size();
    std::size_t const outer_low = caches.held_proof_low;
    caches.held_proof_low = kNoOpenRead;
    caches.held_proof_open.emplace(main_type, open_depth);
    if (found == NULL_TREE && CLASSTYPE_TEMPLATE_INFO(main_type) != NULL_TREE) {
        tree arguments = INNERMOST_TEMPLATE_ARGS(CLASSTYPE_TI_ARGS(main_type));
        for (int index = 0; arguments != NULL_TREE && index < TREE_VEC_LENGTH(arguments) && found == NULL_TREE;
             ++index) {
            found = held_proof_of_argument(TREE_VEC_ELT(arguments, index), depth);
        }
    }
    if (found == NULL_TREE && COMPLETE_TYPE_P(main_type)) {
        found = held_proof_of_part(main_type, depth);
    }
    caches.held_proof_open.erase(main_type);
    bool const reads_outer_class = caches.held_proof_low < open_depth;
    caches.held_proof_low = std::min(outer_low, caches.held_proof_low);
    if (found != NULL_TREE || (COMPLETE_TYPE_P(main_type) && !reads_outer_class)) {
        caches.held_proof.emplace(main_type, found);
    }
    return found;
}

// The proof type that the target of a cast to TYPE holds, when TYPE is a
// pointer or a reference whose target is no function, or null.
tree cast_target_proof(tree type) {
    if (type == NULL_TREE || (!TYPE_PTR_P(type) && !TYPE_REF_P(type))) {
        return NULL_TREE;
    }
    tree target = TREE_TYPE(type);
    return target != NULL_TREE && !FUNC_OR_METHOD_TYPE_P(target) ? held_proof_of(target, 0) : NULL_TREE;
}

// True when the class template of CLASS_TYPE is an allocator of the proof
// routes.
bool is_allocator_class(tree class_type) {
    if (!CLASS_TYPE_P(class_type) || CLASSTYPE_TEMPLATE_INFO(class_type) == NULL_TREE) {
        return false;
    }
    tree template_decl = CLASSTYPE_TI_TEMPLATE(class_type);
    tree name = template_decl != NULL_TREE ? DECL_NAME(template_decl) : NULL_TREE;
    return name != NULL_TREE
        && (name == names.allocator || name == names.allocator_traits || name == names.polymorphic_allocator);
}

// The proof type of an allocator that TYPE holds: an allocator class whose
// template arguments hold a proof type, through a pointer, a reference, an
// array or a written template argument, also inside an argument pack or the
// pattern of a pack expansion.  Returns null when it holds none.
// GCC keeps one specialization for the two spellings std::vector<P> and
// std::vector<P, std::allocator<P>>, and the count of its written arguments
// is the count of the first spelling of the unit.  The cache keeps the answer
// of each class.  Complexity: O(distinct types in the type tree).
tree allocator_proof_of(tree type, int depth) {
    for (; type != NULL_TREE && depth < kTypeDepth; ++depth) {
        if (TREE_CODE(type) == TYPE_PACK_EXPANSION) {
            type = PACK_EXPANSION_PATTERN(type);
            continue;
        }
        if (TREE_CODE(type) != POINTER_TYPE && TREE_CODE(type) != REFERENCE_TYPE && TREE_CODE(type) != ARRAY_TYPE) {
            break;
        }
        type = TREE_TYPE(type);
    }
    if (type == NULL_TREE || depth >= kTypeDepth || TREE_CODE(type) != RECORD_TYPE || !CLASS_TYPE_P(type)
        || CLASSTYPE_TEMPLATE_INFO(type) == NULL_TREE) {
        return NULL_TREE;
    }
    tree main_type = TYPE_MAIN_VARIANT(type);
    auto cached = caches.allocator_proof.find(main_type);
    if (cached != caches.allocator_proof.end()) {
        return cached->second;
    }
    tree found = NULL_TREE;
    bool is_allocator = is_allocator_class(main_type);
    tree arguments = INNERMOST_TEMPLATE_ARGS(CLASSTYPE_TI_ARGS(main_type));
    // An argument that a default of the template gives is no name of the
    // source: std::vector<P> holds std::allocator<P> through its default.
    // GCC records the count of the other arguments when a default fills one.
    int written = arguments != NULL_TREE ? TREE_VEC_LENGTH(arguments) : 0;
    if (!is_allocator && arguments != NULL_TREE && NON_DEFAULT_TEMPLATE_ARGS_COUNT(arguments) != NULL_TREE
        && TREE_CODE(NON_DEFAULT_TEMPLATE_ARGS_COUNT(arguments)) == INTEGER_CST) {
        written = static_cast<int>(int_cst_value(NON_DEFAULT_TEMPLATE_ARGS_COUNT(arguments)));
    }
    for (int index = 0; index < written && found == NULL_TREE; ++index) {
        tree argument = TREE_VEC_ELT(arguments, index);
        // An argument pack is a type node that is no class, so the walk reads
        // each type of it.
        tree pack = argument != NULL_TREE && ARGUMENT_PACK_P(argument) ? ARGUMENT_PACK_ARGS(argument) : NULL_TREE;
        int const count = pack != NULL_TREE ? TREE_VEC_LENGTH(pack) : 1;
        for (int element = 0; element < count && found == NULL_TREE; ++element) {
            tree each = pack != NULL_TREE ? TREE_VEC_ELT(pack, element) : argument;
            if (each != NULL_TREE && TYPE_P(each)) {
                found = is_allocator ? held_proof_of(each, depth + 1) : allocator_proof_of(each, depth + 1);
            }
        }
    }
    caches.allocator_proof.emplace(main_type, found);
    return found;
}

// The allocator route of a type that the code names at LOCATION.  A type that
// is no class template instance costs two tests.
void check_allocator_type(tree type, location_t location) {
    if (type == NULL_TREE || !TYPE_P(type)) {
        return;
    }
    if (tree proof = allocator_proof_of(type, 0)) {
        record_route(Kind::route_allocator, location, qualified_name(TYPE_MAIN_DECL(proof)));
    }
}

// The allocator routes of a function type: its return type and each
// parameter.
void check_allocator_signature(tree function_type, location_t location) {
    if (function_type == NULL_TREE || !FUNC_OR_METHOD_TYPE_P(function_type)) {
        return;
    }
    check_allocator_type(TREE_TYPE(function_type), location);
    for (tree parameter = TYPE_ARG_TYPES(function_type); parameter != NULL_TREE && parameter != void_list_node;
         parameter = TREE_CHAIN(parameter)) {
        check_allocator_type(TREE_VALUE(parameter), location);
    }
}

// True when EXPRESSION is a null pointer constant, through its location
// wrappers and conversions.  A dependent expression of a template pattern has
// no type, and it is no null pointer constant.
bool is_null_pointer(tree expression) {
    for (int depth = 0; expression != NULL_TREE && depth < kTypeDepth; ++depth) {
        expression = tree_strip_any_location_wrapper(expression);
        if (TREE_CODE(expression) != NOP_EXPR && TREE_CODE(expression) != CONVERT_EXPR) {
            break;
        }
        expression = TREE_OPERAND(expression, 0);
    }
    if (expression == NULL_TREE) {
        return false;
    }
    tree type = TREE_TYPE(expression);
    return expression == nullptr_node || (type != NULL_TREE && NULLPTR_TYPE_P(type))
        || (TREE_CODE(expression) == INTEGER_CST && integer_zerop(expression));
}

// True when the operand of the cast CONVERSION has no type: a dependent
// expression of a template pattern, such as a data member of an object whose
// class the template names.
bool has_dependent_operand(tree conversion) {
    tree operand = TREE_OPERAND(conversion, 0);
    return operand == NULL_TREE || TREE_TYPE(tree_strip_any_location_wrapper(operand)) == NULL_TREE;
}

// True when the source spells static_cast or reinterpret_cast at the start of
// the range of LOCATION.
bool spells_cast_at(location_t location) {
    std::string spelled = identifier_spelled_at(location);
    return spelled == IDENTIFIER_POINTER(names.static_cast_keyword)
        || spelled == IDENTIFIER_POINTER(names.reinterpret_cast_keyword);
}

// The class of the object that the source of the cast CONVERSION to a pointer
// or a reference names, or null.  The source object decides, after each
// conversion that keeps the bits.  In a template body, the source is the
// expression of the cast: a pointer to the class for a target pointer, and an
// object of the class for a target reference.  Outside a template, the front
// end converts addresses: the source is a pointer or a reference, and the
// object that it names decides.  So a reinterpret_cast<Door&> of a pointer
// object, also through a reference to that pointer, names the pointer, which
// is no class.  A cast to a base at an offset is the sum of the source and
// the offset, and the null test of a pointer holds that sum, so the source
// is the first operand of the sum.
tree cast_source_class(tree conversion, bool is_pattern) {
    tree source = TREE_OPERAND(conversion, !is_pattern && TREE_CODE(conversion) == COND_EXPR ? 1 : 0);
    if (source == NULL_TREE) {
        return NULL_TREE;
    }
    source = tree_strip_any_location_wrapper(source);
    STRIP_NOPS(source);
    if (!is_pattern && TREE_CODE(source) == POINTER_PLUS_EXPR) {
        source = TREE_OPERAND(source, 0);
        STRIP_NOPS(source);
    }
    tree type = TREE_TYPE(source);
    if (type == NULL_TREE) {
        return NULL_TREE;
    }
    if (!is_pattern) {
        type = TYPE_PTR_P(type) || TYPE_REF_P(type) ? TREE_TYPE(type) : NULL_TREE;
    } else {
        type = non_reference(type);
        if (TYPE_PTR_P(TREE_TYPE(conversion))) {
            type = TYPE_PTR_P(type) ? TREE_TYPE(type) : NULL_TREE;
        }
    }
    return type != NULL_TREE && CLASS_TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
}

// True when the cast CONVERSION to a pointer or a reference views an object
// of its target class: only the cv-qualifiers or the value category change,
// as std::move does.  Such a cast builds no object, so it is no proof route.
bool is_same_class_view(tree conversion, bool is_pattern) {
    tree target = TREE_TYPE(TREE_TYPE(conversion));
    tree source = cast_source_class(conversion, is_pattern);
    return target != NULL_TREE && source != NULL_TREE && source == TYPE_MAIN_VARIANT(target);
}

// True when the cast CONVERSION to a pointer or a reference views a base
// subobject of its source object: the source class derives from the target
// class.  Such a cast builds no object, as the implicit conversion to the
// base builds none, so it is no proof route.  A cast to a derived class, and
// a source class that is not complete, such as a dependent one, keep the line.
bool is_base_view(tree conversion, bool is_pattern) {
    tree target = TREE_TYPE(TREE_TYPE(conversion));
    tree source = cast_source_class(conversion, is_pattern);
    if (target == NULL_TREE || source == NULL_TREE || !CLASS_TYPE_P(target) || !COMPLETE_TYPE_P(source)) {
        return false;
    }
    tree base = TYPE_MAIN_VARIANT(target);
    return source != base && DERIVED_FROM_P(base, source);
}

// A cast of a body to a pointer or a reference whose target holds a proof
// type.  Outside a template, CONVERSION is the outer node of the cast: a
// conversion, or the null test and the offset of a cast to a derived class.
// The front end gives that node the location of the cast, so it counts only
// where the source spells the cast at the start of its location.  The front
// end also gives that location to the bind of a reference to the result of a
// call whose object is a cast, as in static_cast<Region&&>(region).release().
// That bind views the object of the call, as each view of an object of the
// target class does, so it is no route.  A cast to a base of the source class
// views a subobject, also at an offset, so it is no route either.  In a
// template pattern, a cast of an operand with no type gives no line: the class
// of the source is not known there, and the walk of each instance judges the
// cast of that instance.
void check_cast(tree conversion, location_t location, bool is_pattern) {
    tree proof = cast_target_proof(TREE_TYPE(conversion));
    if (proof == NULL_TREE) {
        return;
    }
    if (is_pattern && has_dependent_operand(conversion)) {
        return;
    }
    bool is_nop = TREE_CODE(conversion) == NOP_EXPR || TREE_CODE(conversion) == CONVERT_EXPR;
    if ((is_nop || is_pattern) && is_null_pointer(TREE_OPERAND(conversion, 0))) {
        return;
    }
    if ((is_nop || is_pattern) && is_same_class_view(conversion, is_pattern)) {
        return;
    }
    if (is_base_view(conversion, is_pattern)) {
        return;
    }
    if (!is_pattern && !spells_cast_at(location)) {
        return;
    }
    record_route(Kind::route_pointer_cast, location, qualified_name(TYPE_MAIN_DECL(proof)));
}

// A conversion with no location to a pointer or a reference whose target
// holds a proof type.  Outside a template, the front end gives a cast to a
// reference no location of its own: it puts the location on the dereference
// of the result, and the address of that result folds the dereference away.
// No implicit conversion makes a pointer or a reference to a class from an
// object of an unrelated class, of a base class or of no class, so such a
// conversion comes from a cast: a static_cast to a derived class, a
// reinterpret_cast or a cast of C.  A conversion from an object of the target
// type (is_same_class_view), from an array of it (a decay), from a derived
// class (an upcast) and from void (the storage of a new-expression) is no
// route.  A conversion of the sum of a pointer and an offset is the inner
// part of a cast to a pointer of a derived class, whose null test holds the
// location and gives the line.  The line counts at LOCATION: the place of
// the variable or the data member whose initializer holds the cast, or else
// the place of the nearest expression with a location.
void check_unlocated_cast(tree conversion, location_t location) {
    tree target = TREE_TYPE(conversion);
    tree proof = cast_target_proof(target);
    if (proof == NULL_TREE || is_null_pointer(TREE_OPERAND(conversion, 0)) || is_same_class_view(conversion, false)) {
        return;
    }
    tree source = tree_strip_any_location_wrapper(TREE_OPERAND(conversion, 0));
    STRIP_NOPS(source);
    tree type = source != NULL_TREE ? TREE_TYPE(source) : NULL_TREE;
    if (type == NULL_TREE || !POINTER_TYPE_P(type) || TREE_CODE(source) == POINTER_PLUS_EXPR) {
        return;
    }
    // The decay of an array, such as the array of a range loop or of an
    // initializer list, converts the address of the array to the address of
    // its first element.  The initialization of an array converts the address
    // of its first element back to the array.  So the elements decide.
    tree object = strip_array_types(TREE_TYPE(type));
    tree target_object = strip_array_types(TREE_TYPE(target));
    if (object == NULL_TREE || target_object == NULL_TREE) {
        return;
    }
    object = TYPE_MAIN_VARIANT(object);
    target_object = TYPE_MAIN_VARIANT(target_object);
    // An upcast needs the complete class of its object, so GCC has completed it (the
    // questions to GCC of plugin.h).
    bool const is_upcast = CLASS_TYPE_P(object) && COMPLETE_TYPE_P(object) && CLASS_TYPE_P(target_object)
                        && DERIVED_FROM_P(target_object, object);
    if (VOID_TYPE_P(object) || object == target_object || is_upcast) {
        return;
    }
    record_route(Kind::route_pointer_cast, location, qualified_name(TYPE_MAIN_DECL(proof)));
}

// ── The casts to a derived class (the proof routes) ─────────────────────

// The class that the pointer or the reference type TYPE names, with no
// cv-qualifier, or null.  The element type stands for an array.
tree pointed_class(tree type) {
    if (type == NULL_TREE || (!TYPE_PTR_P(type) && !TYPE_REF_P(type))) {
        return NULL_TREE;
    }
    tree object = strip_array_types(TREE_TYPE(type));
    return object != NULL_TREE && CLASS_TYPE_P(object) ? TYPE_MAIN_VARIANT(object) : NULL_TREE;
}

// The two classes of a conversion of a compiled body that makes a pointer or
// a reference to the class DERIVED from a pointer or a reference to BASE, one
// of its base classes.  Returns false for each other node.  No implicit
// conversion has that direction, so the source spells a cast there: a
// static_cast, a reinterpret_cast, a cast of C or a functional cast.  The
// operand keeps its own type, because the front end converts the address of
// the base class, also after the offset of a base class that is not the
// first.  A class with no base class is derived from none, which answers most
// conversions before the lookup of the bases.  The lookup reads complete
// classes only, so the test completes no class.
bool is_downcast(tree node, tree& base, tree& derived) {
    if (TREE_CODE(node) != NOP_EXPR && TREE_CODE(node) != CONVERT_EXPR && TREE_CODE(node) != VIEW_CONVERT_EXPR) {
        return false;
    }
    derived = pointed_class(TREE_TYPE(node));
    if (derived == NULL_TREE || !COMPLETE_TYPE_P(derived) || TYPE_BINFO(derived) == NULL_TREE
        || BINFO_N_BASE_BINFOS(TYPE_BINFO(derived)) == 0) {
        return false;
    }
    tree operand = TREE_OPERAND(node, 0);
    if (operand == NULL_TREE) {
        return false;
    }
    operand = tree_strip_any_location_wrapper(operand);
    base = pointed_class(TREE_TYPE(operand));
    return base != NULL_TREE && base != derived && COMPLETE_TYPE_P(base) && !is_null_pointer(operand)
        && DERIVED_FROM_P(base, derived);
}

// The class of the member function that the pointer type TYPE names, with no
// cv-qualifier, or null for each other type.
tree method_class(tree type) {
    if (type == NULL_TREE || !TYPE_PTR_P(type) || TREE_CODE(TREE_TYPE(type)) != METHOD_TYPE) {
        return NULL_TREE;
    }
    tree object = TYPE_METHOD_BASETYPE(TREE_TYPE(type));
    return object != NULL_TREE && CLASS_TYPE_P(object) ? TYPE_MAIN_VARIANT(object) : NULL_TREE;
}

// The two classes of a conversion of a compiled body that makes a pointer to
// a member function of BASE from a pointer to a member function of DERIVED,
// a class derived from BASE.  Returns false for each other node.  A cast of a
// pointer to a member function of the derived class to a pointer to a member
// of its base gives that conversion: the front end calls a constant through
// it, and it keeps it in the record of a pointer to a member function that
// the code passes on.  A call through the result runs the member function of
// the derived class on an object that the code names by its base class, as a
// cast to the derived class does.  The implicit conversion goes the other way.
bool is_method_downcast(tree node, tree& base, tree& derived) {
    if (TREE_CODE(node) != NOP_EXPR && TREE_CODE(node) != CONVERT_EXPR) {
        return false;
    }
    base = method_class(TREE_TYPE(node));
    tree operand = TREE_OPERAND(node, 0);
    if (base == NULL_TREE || operand == NULL_TREE || !COMPLETE_TYPE_P(base)) {
        return false;
    }
    derived = method_class(TREE_TYPE(tree_strip_any_location_wrapper(operand)));
    return derived != NULL_TREE && derived != base && COMPLETE_TYPE_P(derived) && TYPE_BINFO(derived) != NULL_TREE
        && BINFO_N_BASE_BINFOS(TYPE_BINFO(derived)) != 0 && DERIVED_FROM_P(base, derived);
}

// True when the class TYPE holds a data member of the type MEMBER at the byte
// OFFSET: a member of the class, of one of its base classes or of an anonymous
// union or class in it, at each depth.  A pointer to a data member of the
// class, or of a base class that converts to it with no cast, names such a
// member.  Complexity: linear in the fields of the class and of its base
// classes, to the depth kTypeDepth.
bool names_member_at(tree type, tree member, HOST_WIDE_INT offset, int depth) {
    if (depth > kTypeDepth) {
        return false;
    }
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) != FIELD_DECL || TREE_TYPE(field) == NULL_TREE || DECL_FIELD_OFFSET(field) == NULL_TREE) {
            continue;
        }
        tree position = byte_position(field);
        if (!tree_fits_shwi_p(position)) {
            continue;
        }
        HOST_WIDE_INT const start = tree_to_shwi(position);
        tree field_type = TYPE_MAIN_VARIANT(TREE_TYPE(field));
        if (DECL_FIELD_IS_BASE(field) || ANON_AGGR_TYPE_P(field_type)) {
            if (CLASS_TYPE_P(field_type) && names_member_at(field_type, member, offset - start, depth + 1)) {
                return true;
            }
            continue;
        }
        if (start == offset && field_type == member) {
            return true;
        }
    }
    return false;
}

// The two types of a conversion of a compiled body that makes a pointer or a
// reference to MEMBER from a pointer or a reference to an object of the class
// BASE, when BASE holds no data member of the type MEMBER at the byte OFFSET.
// Returns false for each other node.  The front end folds an access through a
// constant pointer to a data member, as base.*static_cast<int Base::*>(&
// Derived::value), into such a conversion and a constant offset.  The cast of
// the pointer to a member of the derived class leaves no other trace in the
// body, and the access reaches a member of the derived class through a
// reference to its base class.  A pointer to a member of the class or of a
// base class names a member of the class at its offset, so it gives no line.
// A cast between a class and its base class is a downcast or an upcast, which
// is_downcast reads.
bool is_member_downcast(tree node, tree& base, tree& member, HOST_WIDE_INT offset) {
    if (TREE_CODE(node) != NOP_EXPR && TREE_CODE(node) != CONVERT_EXPR) {
        return false;
    }
    tree target = TREE_TYPE(node);
    tree operand = TREE_OPERAND(node, 0);
    if (target == NULL_TREE || (!TYPE_PTR_P(target) && !TYPE_REF_P(target)) || operand == NULL_TREE) {
        return false;
    }
    member = TREE_TYPE(target);
    if (member == NULL_TREE || VOID_TYPE_P(member) || FUNC_OR_METHOD_TYPE_P(member)) {
        return false;
    }
    // A call through a pointer to a member function reads the slot of a
    // virtual table at the start of the object.  The tree has no virtual
    // function, so the slot is no data member, and the kind reads the cast of
    // the pointer to a member function (is_method_downcast).
    member = TYPE_MAIN_VARIANT(member);
    if (member == TYPE_MAIN_VARIANT(vtbl_ptr_type_node)) {
        return false;
    }
    operand = tree_strip_any_location_wrapper(operand);
    base = pointed_class(TREE_TYPE(operand));
    if (base == NULL_TREE || base == member || !COMPLETE_TYPE_P(base) || is_null_pointer(operand)) {
        return false;
    }
    // The front end makes three such conversions of its own: to the type of a
    // class as a base, which the end of an object with tail padding writes, to
    // an array of the class, whose first element the object is, and from the
    // frame of a coroutine.  The front end names that frame MANGLED.Frame, and
    // no class of the source has a dot in its name.  No pointer to a data
    // member names such a type.  A view of the bytes of an object, through a
    // pointer to char, unsigned char or std::byte, reads the representation of
    // the object, which the language permits for each object.  A byte holds no
    // owner, so a member of bytes gives no line either.
    tree const element = TYPE_MAIN_VARIANT(strip_array_types(member));
    tree const base_name = TYPE_IDENTIFIER(base);
    bool const is_front_end_class = base_name != NULL_TREE && strchr(IDENTIFIER_POINTER(base_name), '.') != nullptr;
    if (IS_FAKE_BASE_TYPE(member) || element == base || is_front_end_class || is_byte_access_type(element)) {
        return false;
    }
    bool const is_related = CLASS_TYPE_P(member)
                         && (!COMPLETE_TYPE_P(member) || DERIVED_FROM_P(member, base) || DERIVED_FROM_P(base, member));
    return !is_related && !names_member_at(base, member, offset, 0);
}

// The finding downcast at LOCATION, in a quarantined file only.  The entity
// names the two classes and no instance of a template, so each instance of
// one cast with the same two classes gives the same line.
void record_downcast(tree base, tree derived, location_t location) {
    Place place = expansion_place(location);
    if (place.file_class != FileClass::quarantined || place.file == nullptr) {
        return;
    }
    add_finding(Kind::route_downcast, nullptr, place,
                std::string(kind_name(Kind::route_downcast)) + ": " + type_text(base) + " -> " + type_text(derived));
}

// The finding downcast of a folded access through a pointer to a data member
// at LOCATION, in a quarantined file only.  The fold keeps no name of the
// derived class, so the entity names the class of the object, the type of the
// member and its byte offset.
void record_member_downcast(tree base, tree member, HOST_WIDE_INT offset, location_t location) {
    Place place = expansion_place(location);
    if (place.file_class != FileClass::quarantined || place.file == nullptr) {
        return;
    }
    add_finding(Kind::route_downcast, nullptr, place,
                std::string(kind_name(Kind::route_downcast)) + ": " + type_text(base) + " -> " + type_text(member)
                    + " at byte " + std::to_string(offset));
}

// A folded access through a pointer to a data member at NODE, a node of a
// compiled body (is_member_downcast): a sum of a conversion and a constant
// offset, or a conversion at the offset 0 that no sum holds.  The walk reads
// the sum before its operands.  A sum with an offset that is no constant takes
// a pointer to a member that a variable or a parameter keeps, which the kind
// raw-function-pointer of the rule quarantine refuses, so it gives no line.
// Returns true when NODE is a sum.  The line counts at the place of the object
// of an initializer, at the location of NODE, or at LAST.
bool check_member_downcast(tree node, location_t last, DowncastPlaces& places) {
    tree conversion = node;
    HOST_WIDE_INT offset = 0;
    bool const is_sum = TREE_CODE(node) == POINTER_PLUS_EXPR;
    if (is_sum) {
        conversion = tree_strip_any_location_wrapper(TREE_OPERAND(node, 0));
        places.offset_conversion = conversion;
        tree added = TREE_OPERAND(node, 1);
        STRIP_NOPS(added);
        if (TREE_CODE(added) != INTEGER_CST || !tree_fits_shwi_p(added)) {
            return true;
        }
        offset = tree_to_shwi(added);
    } else if (node == places.offset_conversion) {
        return false;
    }
    tree base = NULL_TREE;
    tree member = NULL_TREE;
    if (!is_member_downcast(conversion, base, member, offset)) {
        return is_sum;
    }
    location_t place = last;
    if (places.initialized != UNKNOWN_LOCATION) {
        place = places.initialized;
    } else if (EXPR_HAS_LOCATION(node)) {
        place = EXPR_LOCATION(node);
    }
    record_member_downcast(base, member, offset, place);
    return is_sum;
}

// A cast to a derived class at NODE, a node of a compiled body.  A cast in
// the initializer of a variable or of a data member counts at the place of
// that object.  Each other conversion counts at its own location, at the
// place of its null test, or at LAST, the place of the nearest expression
// with a location, when the front end gave it none.  A cast of a pointer to a
// member function counts at the address of the member function, because the
// front end makes two conversions with no location for one cast of a constant.
// A folded access through a pointer to a data member counts as
// check_member_downcast tells.
void check_downcast(tree node, location_t last, DowncastPlaces& places) {
    if (TREE_CODE(node) == COND_EXPR) {
        if (EXPR_HAS_LOCATION(node)) {
            places.tested = TREE_OPERAND(node, 1);
            places.tested_place = EXPR_LOCATION(node);
        }
        return;
    }
    if (check_member_downcast(node, last, places)) {
        return;
    }
    tree base = NULL_TREE;
    tree derived = NULL_TREE;
    bool const is_method = !is_downcast(node, base, derived);
    if (is_method && !is_method_downcast(node, base, derived)) {
        return;
    }
    location_t place = last;
    if (places.initialized != UNKNOWN_LOCATION) {
        place = places.initialized;
    } else if (EXPR_HAS_LOCATION(node)) {
        place = EXPR_LOCATION(node);
    } else if (is_method && EXPR_HAS_LOCATION(TREE_OPERAND(node, 0))) {
        place = EXPR_LOCATION(TREE_OPERAND(node, 0));
    } else if (node == places.tested) {
        place = places.tested_place;
    }
    record_downcast(base, derived, place);
}

// The place of the object that the statement NODE initializes, when it is a
// variable or a data member with a default member initializer, or
// UNKNOWN_LOCATION.
location_t initialized_place(tree node) {
    tree target = TREE_OPERAND(node, 0);
    if (target == NULL_TREE) {
        return UNKNOWN_LOCATION;
    }
    if (VAR_P(target)) {
        return DECL_SOURCE_LOCATION(target);
    }
    if (TREE_CODE(target) != COMPONENT_REF) {
        return UNKNOWN_LOCATION;
    }
    tree field = TREE_OPERAND(target, 1);
    return field != NULL_TREE && TREE_CODE(field) == FIELD_DECL && DECL_INITIAL(field) != NULL_TREE
             ? DECL_SOURCE_LOCATION(field)
             : UNKNOWN_LOCATION;
}

// The walk of the initializers at NODE of a compiled body, with the place of
// their object in WALK.casts (the casts to a derived class).  The plugin reads
// the initializer of one object more than one time, and the trees differ.
// The event of a folded initializer gives the tree before the fold, also for
// a variable of a function, and the walk of the body gives the tree after it.
// The fold removes the location wrappers and moves a location, so the nodes
// of one cast and the places near them differ.  Each constructor that uses a
// default member initializer holds a copy of it.  So each cast of an
// initializer counts at the place of its object, and one cast gives one line.
// The walk reads the same nodes in the same sequence as the walk of the tree
// does, and that walk then finds each node visited.  Complexity: linear in
// the variables of a block.
template <class Walk>
void walk_initializers(tree node, Walk& walk, walk_tree_fn visit) {
    auto walk_at = [&walk, visit](tree* root, location_t place) {
        location_t const saved = walk.casts.initialized;
        walk.casts.initialized = place;
        cp_walk_tree(root, visit, &walk, walk.visited);
        walk.casts.initialized = saved;
    };
    if (TREE_CODE(node) == BIND_EXPR) {
        for (tree variable = BIND_EXPR_VARS(node); variable != NULL_TREE; variable = DECL_CHAIN(variable)) {
            if (VAR_P(variable) && DECL_INITIAL(variable) != NULL_TREE) {
                walk_at(&DECL_INITIAL(variable), DECL_SOURCE_LOCATION(variable));
            }
        }
    } else if (TREE_CODE(node) == DECL_EXPR) {
        // The walk of the tree reads the initializer of a temporary of the
        // compiler at its declaration statement, and of no other variable.
        if (tree variable = DECL_EXPR_DECL(node); VAR_P(variable) && DECL_ARTIFICIAL(variable) && !TREE_STATIC(variable)
                                                  && DECL_INITIAL(variable) != NULL_TREE) {
            walk_at(&DECL_INITIAL(variable), DECL_SOURCE_LOCATION(variable));
        }
    } else if (TREE_CODE(node) == INIT_EXPR) {
        if (location_t place = initialized_place(node); place != UNKNOWN_LOCATION) {
            walk_at(&TREE_OPERAND(node, 0), walk.casts.initialized);
            walk_at(&TREE_OPERAND(node, 1), place);
        }
    }
}

// ── The pointer pairs (the rule quarantine) ─────────────────────────────

// The text of the operator of NODE when NODE is an order compare or a
// subtraction whose two operands have a pointer type, or null.  A body that
// is no template keeps a subtraction as POINTER_DIFF_EXPR, and a pattern as
// MINUS_EXPR.  An operand of a type that depends on a parameter has no type
// in a pattern, and the walk of the instance reads it.
const char* pointer_pair_operator(tree node) {
    const char* text = nullptr;
    switch (TREE_CODE(node)) {
        case POINTER_DIFF_EXPR:
        case MINUS_EXPR:
            text = "-";
            break;
        case LT_EXPR:
            text = "<";
            break;
        case LE_EXPR:
            text = "<=";
            break;
        case GT_EXPR:
            text = ">";
            break;
        case GE_EXPR:
            text = ">=";
            break;
        case SPACESHIP_EXPR:
            text = "<=>";
            break;
        default:
            return nullptr;
    }
    for (int index = 0; index < 2; ++index) {
        tree operand = TREE_OPERAND(node, index);
        tree type = operand != NULL_TREE ? TREE_TYPE(operand) : NULL_TREE;
        if (type == NULL_TREE || TREE_CODE(type) != POINTER_TYPE) {
            return nullptr;
        }
    }
    return text;
}

// True when NODE holds an unevaluated operand: a sizeof, an alignof, a
// noexcept, a decltype, a typeof, a requires-expression or a static_assert.
// An operation there computes no value.
bool is_unevaluated_root(tree node) {
    switch (TREE_CODE(node)) {
        case SIZEOF_EXPR:
        case ALIGNOF_EXPR:
        case NOEXCEPT_EXPR:
        case DECLTYPE_TYPE:
        case TYPEOF_TYPE:
        case REQUIRES_EXPR:
        case STATIC_ASSERT:
            return true;
        default:
            return false;
    }
}

tree collect_unevaluated(tree* node_pointer, int*, void* data) {
    static_cast<hash_set<tree>*>(data)->add(*node_pointer);
    return NULL_TREE;
}

// An order compare or a subtraction of two pointer operands at LOCATION is
// the kind pointer-pair.  record() counts it only in a quarantined file, so
// the doors of the base give no finding.  UNEVALUATED holds the nodes of each
// unevaluated operand that the walk met: a walk visits a node before its
// operands, so the first visit of such an operand puts each of its nodes
// there, and those nodes give no finding.  Complexity: linear in the nodes of
// each unevaluated operand, one time for each walk.
void check_pointer_pair(tree node, location_t location, hash_set<tree>& unevaluated) {
    if (unevaluated.elements() != 0 && unevaluated.contains(node)) {
        return;
    }
    if (is_unevaluated_root(node)) {
        hash_set<tree> visited;
        cp_walk_tree(&node, collect_unevaluated, &unevaluated, &visited);
        return;
    }
    if (const char* operation = pointer_pair_operator(node)) {
        record(Kind::pointer_pair, location,
               std::string(operation) + " of " + type_text(TREE_TYPE(TREE_OPERAND(node, 0))));
    }
}

// The walk of the body of a defaulted operator: the last place of the walk,
// first the declaration of the operator, and the unevaluated nodes.
struct DefaultedWalk {
    location_t last = UNKNOWN_LOCATION;
    hash_set<tree> unevaluated;
};

tree visit_defaulted_operator(tree* node_pointer, int*, void* data) {
    tree node = *node_pointer;
    DefaultedWalk& walk = *static_cast<DefaultedWalk*>(data);
    if (EXPR_P(node) && EXPR_HAS_LOCATION(node)) {
        walk.last = EXPR_LOCATION(node);
    }
    check_pointer_pair(node, walk.last, walk.unevaluated);
    return NULL_TREE;
}

// The body of a defaulted operator of a class of a quarantined file, such as
// a defaulted operator<=>.  The front end writes the compare of each member
// with the place of the member, so a pointer member gives a pointer pair
// there.  The walk of the bodies skips each defaulted function, and the walk
// of an instance gives the same place.
// Complexity: linear in the nodes of the body.
void check_defaulted_operator(tree function) {
    location_t location = DECL_SOURCE_LOCATION(function);
    if (DECL_LANG_SPECIFIC(function) == nullptr || !DECL_DEFAULTED_FN(function) || !DECL_OVERLOADED_OPERATOR_P(function)
        || DECL_SAVED_TREE(function) == NULL_TREE || !is_quarantined(location)) {
        return;
    }
    hash_set<tree> visited;
    DefaultedWalk walk;
    walk.last = location;
    cp_walk_tree(&DECL_SAVED_TREE(function), visit_defaulted_operator, &walk, &visited);
}

// ── The casts into an enumeration (the rule quarantine) ─────────────────

// True when TYPE is an enumeration with at least one enumerator and no mark
// open_values of foundation/ByteSeal.h: a number that no enumerator names is
// then no value of it.
bool is_closed_enumeration(tree type) {
    static tree const open_values = get_identifier("open_values");
    static tree const core = get_identifier("core");
    if (type == NULL_TREE || TREE_CODE(type) != ENUMERAL_TYPE) {
        return false;
    }
    tree main_type = TYPE_MAIN_VARIANT(type);
    return COMPLETE_TYPE_P(main_type) && TYPE_VALUES(main_type) != NULL_TREE
        && !carries_base_annotation(TYPE_ATTRIBUTES(main_type), open_values, core);
}

// True when the constant VALUE is the value of an enumerator of TYPE.
// Complexity: linear in the enumerators of TYPE.
bool names_enumerator(tree type, tree value) {
    for (tree item = TYPE_VALUES(TYPE_MAIN_VARIANT(type)); item != NULL_TREE; item = TREE_CHAIN(item)) {
        tree constant = TREE_VALUE(item);
        if (constant != NULL_TREE && TREE_CODE(constant) == CONST_DECL) {
            constant = DECL_INITIAL(constant);
        }
        if (constant != NULL_TREE && TREE_CODE(constant) == INTEGER_CST && tree_int_cst_equal(constant, value)) {
            return true;
        }
    }
    return false;
}

// The source of a cast: OPERAND through each location wrapper and each
// conversion of a number.  A cast of a float to an enumeration with a stated
// base type truncates the float to the base type first (FIX_TRUNC_EXPR), so
// that truncation is a conversion of a number too.
tree enum_cast_source(tree operand) {
    for (int depth = 0; operand != NULL_TREE && depth < kTypeDepth; ++depth) {
        operand = tree_strip_any_location_wrapper(operand);
        bool const is_conversion =
            CONVERT_EXPR_P(operand) || TREE_CODE(operand) == NON_LVALUE_EXPR || TREE_CODE(operand) == FIX_TRUNC_EXPR;
        if (!is_conversion || TREE_TYPE(operand) == NULL_TREE || !INTEGRAL_TYPE_P(TREE_TYPE(operand))
            || TREE_OPERAND(operand, 0) == NULL_TREE) {
            break;
        }
        operand = TREE_OPERAND(operand, 0);
    }
    return operand;
}

// True when SOURCE is a read of a bit field whose declared type is TARGET:
// the front end reads the bits as an integer and converts them.
bool is_bit_field_read(tree source, tree target) {
    if (source == NULL_TREE || TREE_CODE(source) != COMPONENT_REF) {
        return false;
    }
    tree field = TREE_OPERAND(source, 1);
    return field != NULL_TREE && TREE_CODE(field) == FIELD_DECL && DECL_BIT_FIELD_TYPE(field) != NULL_TREE
        && TYPE_MAIN_VARIANT(DECL_BIT_FIELD_TYPE(field)) == TYPE_MAIN_VARIANT(target);
}

// False when the caret of LOCATION is a '?': the fold of a conditional
// expression whose two arms are enumerators, such as flag ? E::one : E::zero,
// converts the condition to the enumeration with the caret at the '?'.  Each
// cast that the source spells has another caret: the keyword static_cast, the
// name of the type, the parenthesis of a cast of C, the initializer of a
// declaration such as E name{2}, or the operator of the operand when the fold
// moves the conversion onto it, as in static_cast<E>(byte % count).  A line
// that the plugin cannot read counts as a cast, so the check fails closed.
// Complexity: O(1) after the read of the line.
bool spells_enum_cast_at(location_t location) {
    location_t caret =
        linemap_resolve_location(line_table, get_pure_location(line_table, location), LRK_SPELLING_LOCATION, nullptr);
    expanded_location at = expand_location(caret);
    if (at.file == nullptr || at.line <= 0 || at.column <= 0) {
        return true;
    }
    std::string_view const line = source_line(at.file, at.line);
    std::size_t const index = static_cast<std::size_t>(at.column - 1);
    return index >= line.size() || line[index] != '?';
}

// True when the source spells an empty brace at the caret of LOCATION: the
// name of a type and {} as in E{}, or {} itself.  A line that the plugin
// cannot read gives false, so the brace counts as a cast.  The function reads
// only the line of the caret, so an empty brace with a comment inside it or a
// line break in it counts as a cast too, and the check fails closed.  The
// pinned clang-format writes E{} on one line.  Complexity: linear in the
// length of the line.
bool spells_empty_brace_at(location_t location) {
    location_t caret =
        linemap_resolve_location(line_table, get_pure_location(line_table, location), LRK_SPELLING_LOCATION, nullptr);
    expanded_location at = expand_location(caret);
    if (at.file == nullptr || at.line <= 0 || at.column <= 0) {
        return false;
    }
    std::string_view const text = source_line(at.file, at.line);
    std::size_t index = static_cast<std::size_t>(at.column - 1);
    auto const is_name_byte = [](char byte) {
        return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9')
            || byte == '_' || byte == ':';
    };
    while (index < text.size() && is_name_byte(text[index])) {
        ++index;
    }
    if (index < text.size() && text[index] == '<') {
        for (int depth = 0; index < text.size(); ++index) {
            if (text[index] == '<') {
                ++depth;
            } else if (text[index] == '>' && --depth == 0) {
                ++index;
                break;
            }
        }
    }
    auto skip_spaces = [&text, &index] {
        while (index < text.size() && (text[index] == ' ' || text[index] == '\t')) {
            ++index;
        }
    };
    skip_spaces();
    if (index >= text.size() || text[index] != '{') {
        return false;
    }
    ++index;
    skip_spaces();
    return index < text.size() && text[index] == '}';
}

// The finding enum-cast at LOCATION, in a quarantined file only.
void record_enum_cast(location_t location, tree target, std::string const& from) {
    Place place = place_of(location, Scope::quarantine);
    if (place.file_class != FileClass::quarantined || place.file == nullptr || !spells_enum_cast_at(location)) {
        return;
    }
    add_finding(Kind::enum_cast, nullptr, place, type_text(TYPE_MAIN_VARIANT(target)) + " from " + from);
}

// The text of the source of a cast: its type, or the value of a constant.
std::string enum_cast_source_text(tree source) {
    if (TREE_CODE(source) == INTEGER_CST && tree_fits_shwi_p(source)) {
        return "the constant " + std::to_string(tree_to_shwi(source));
    }
    if (TREE_CODE(source) == INTEGER_CST && tree_fits_uhwi_p(source)) {
        return "the constant " + std::to_string(tree_to_uhwi(source));
    }
    return type_text(TYPE_MAIN_VARIANT(TREE_TYPE(source)));
}

// The source text of a value of the empty brace E{} or E x{} whose 0 names no
// enumerator.
constexpr char kEmptyBrace[] = "the empty brace, whose value 0 names no enumerator";

// True when VALUE is the constant 0 of a closed enumeration whose 0 names no
// enumerator, with no location wrapper: the value of an empty brace E{},
// E x{} or E(), which the front end keeps as a bare constant.  A cast with an
// operand keeps a wrapper or gives a folded initializer, so it is no such
// value.
bool is_unnamed_zero(tree value) {
    return value != NULL_TREE && TREE_CODE(value) == INTEGER_CST && integer_zerop(value)
        && is_closed_enumeration(TREE_TYPE(value)) && !names_enumerator(TREE_TYPE(value), value);
}

// The variables whose folded initializer gave a cast, by DECL_UID, so the
// bare value that the fold leaves gives no second finding.
std::unordered_set<unsigned> enum_cast_folded_variables;

// An empty brace whose 0 names no enumerator, at the place of the object that
// it initializes: a variable, a data member through its default member
// initializer, or the result of a function at LOCATION.  TARGET is the object
// and VALUE the value of an INIT_EXPR, a field of a CONSTRUCTOR or the
// initializer of a variable.
void check_zero_init(tree target, tree value, location_t location) {
    if (!is_unnamed_zero(value) || target == NULL_TREE) {
        return;
    }
    location_t place = UNKNOWN_LOCATION;
    if (VAR_P(target) && enum_cast_folded_variables.count(DECL_UID(target)) == 0) {
        place = DECL_SOURCE_LOCATION(target);
    } else if (TREE_CODE(target) == COMPONENT_REF && TREE_CODE(TREE_OPERAND(target, 1)) == FIELD_DECL) {
        place = DECL_SOURCE_LOCATION(TREE_OPERAND(target, 1));
    } else if (TREE_CODE(target) == FIELD_DECL) {
        place = DECL_SOURCE_LOCATION(target);
    } else if (TREE_CODE(target) == RESULT_DECL) {
        place = location;
    }
    if (place != UNKNOWN_LOCATION) {
        record_enum_cast(place, TREE_TYPE(value), kEmptyBrace);
    }
}

// A cast of a number into an enumeration with enumerators (the casts into an
// enumeration).  NODE is a conversion to the enumeration from a number, the
// location wrapper of a constant of the enumeration, or in a template body a
// static_cast or a functional cast.  The cast counts at LOCATION.
void check_enum_cast(tree node, location_t location) {
    tree target = TREE_TYPE(node);
    if (!is_closed_enumeration(target)) {
        return;
    }
    tree operand = NULL_TREE;
    switch (TREE_CODE(node)) {
        case NOP_EXPR:
        case CONVERT_EXPR:
        case FIX_TRUNC_EXPR:
        case STATIC_CAST_EXPR:
            operand = TREE_OPERAND(node, 0);
            break;
        case NON_LVALUE_EXPR:
            // The fold of a cast of a constant keeps the location of the cast
            // on the wrapper of the constant.  An enumerator keeps its
            // CONST_DECL, so it is no such constant.  An empty brace E{} is
            // the value 0, and it counts only when 0 names no enumerator.
            // Each other constant has an operand, and it counts also when it
            // names an enumerator: the source writes the enumerator.
            operand = TREE_OPERAND(node, 0);
            if (operand == NULL_TREE || TREE_CODE(operand) != INTEGER_CST) {
                return;
            }
            if (!spells_empty_brace_at(location)) {
                record_enum_cast(location, target, enum_cast_source_text(operand));
            } else if (!names_enumerator(target, operand)) {
                record_enum_cast(location, target, kEmptyBrace);
            }
            return;
        case CAST_EXPR: {
            tree arguments = TREE_OPERAND(node, 0);
            if (arguments == NULL_TREE || TREE_CODE(arguments) != TREE_LIST || TREE_CHAIN(arguments) != NULL_TREE) {
                return;
            }
            operand = TREE_VALUE(arguments);
            break;
        }
        default:
            return;
    }
    tree source = enum_cast_source(operand);
    if (source == NULL_TREE || TREE_TYPE(source) == NULL_TREE || uses_template_parms(TREE_TYPE(source))) {
        return;
    }
    tree type = TREE_TYPE(source);
    if (!INTEGRAL_TYPE_P(type) && !SCALAR_FLOAT_TYPE_P(type)) {
        return;
    }
    if (TYPE_MAIN_VARIANT(type) == TYPE_MAIN_VARIANT(target) || is_bit_field_read(source, target)) {
        return;
    }
    record_enum_cast(location, target, enum_cast_source_text(source));
}

// The empty braces at NODE (the casts into an enumeration): the value of an
// INIT_EXPR, each field of a CONSTRUCTOR, and the initializer of a local
// variable.  LOCATION is the place of the result of a function.
void check_empty_braces(tree node, location_t location) {
    switch (TREE_CODE(node)) {
        case INIT_EXPR:
            check_zero_init(TREE_OPERAND(node, 0), TREE_OPERAND(node, 1), location);
            break;
        case DECL_EXPR:
            if (tree decl = DECL_EXPR_DECL(node); VAR_P(decl)) {
                check_zero_init(decl, DECL_INITIAL(decl), location);
            }
            break;
        case CONSTRUCTOR: {
            unsigned index = 0;
            tree field = NULL_TREE;
            tree value = NULL_TREE;
            FOR_EACH_CONSTRUCTOR_ELT(CONSTRUCTOR_ELTS(node), index, field, value) {
                if (field != NULL_TREE && TREE_CODE(field) == FIELD_DECL) {
                    check_zero_init(field, value, location);
                }
            }
            break;
        }
        default:
            break;
    }
}

// The walk of a tree that the walk of the bodies does not read: the body of
// an instantiation of a template of a quarantined file, and an initializer
// before a fold.  It gives the casts into an enumeration and the casts to a
// derived class, which have the types of a template parameter only there.
struct EnumCastWalk {
    location_t last = UNKNOWN_LOCATION;
    hash_set<tree>* visited = nullptr;
    // The places of the casts to a derived class.
    DowncastPlaces casts;
    // The nodes of the unevaluated operands (the pointer pairs).
    hash_set<tree> unevaluated;
};

tree visit_enum_cast(tree* node_pointer, int*, void* data) {
    tree node = *node_pointer;
    EnumCastWalk& walk = *static_cast<EnumCastWalk*>(data);
    if (node == NULL_TREE) {
        return NULL_TREE;
    }
    if (EXPR_P(node) && EXPR_HAS_LOCATION(node)) {
        walk.last = EXPR_LOCATION(node);
    }
    check_downcast(node, walk.last, walk.casts);
    check_pointer_pair(node, walk.last, walk.unevaluated);
    switch (TREE_CODE(node)) {
        case NOP_EXPR:
        case CONVERT_EXPR:
        case FIX_TRUNC_EXPR:
        case NON_LVALUE_EXPR:
        case STATIC_CAST_EXPR:
        case CAST_EXPR:
            check_enum_cast(node, walk.last);
            break;
        default:
            check_empty_braces(node, walk.last);
            walk_initializers(node, walk, visit_enum_cast);
            break;
    }
    return NULL_TREE;
}

// INITIALIZED is the place of the object whose initializer ROOT is, or
// UNKNOWN_LOCATION.  Complexity: linear in the nodes of ROOT.
void walk_enum_casts(tree* root, location_t location, location_t initialized) {
    hash_set<tree> visited;
    EnumCastWalk walk;
    walk.last = location;
    walk.visited = &visited;
    walk.casts.initialized = initialized;
    cp_walk_tree(root, visit_enum_cast, &walk, &visited);
}

// The body of an instantiation whose template a quarantined file defines.
// The walk of the pattern cannot see a cast to a type that depends on a
// parameter.  The instance of a template of the base gets no walk.
void check_instance_enum_casts(tree function) {
    location_t location = DECL_SOURCE_LOCATION(function);
    if (DECL_SAVED_TREE(function) == NULL_TREE || !is_quarantined(location)) {
        return;
    }
    walk_enum_casts(&DECL_SAVED_TREE(function), location, UNKNOWN_LOCATION);
}

// An initializer that the front end folds while it parses: its tree before the
// fold keeps the cast and its location.  The event also gives the initializer
// of a variable of a function, which the walk of its body reads too, so a
// cast to a derived class counts at the place of the object in the two walks
// (walk_initializers).  The hook learns of a cast from the new entries of the
// findings.  Two instances of one variable template give one cast place, so
// add_finding keeps one entry, and the second variable gets no mark.  When its
// value is a bare 0, check_zero_init then gives it a second line at its own
// place, which names an empty brace, on code that has a finding at the cast
// already.  No check holds its findings while the parser folds an initializer.
void on_folded_enum_cast(void* gcc_data, void*) {
    auto* data = static_cast<plugin_folded_initializer_data*>(gcc_data);
    if (data == nullptr || data->original == NULL_TREE || !is_quarantined(data->location)) {
        return;
    }
    tree object = data->object;
    bool const is_object = object != NULL_TREE && (VAR_P(object) || TREE_CODE(object) == FIELD_DECL);
    std::size_t const before = state.findings.size();
    walk_enum_casts(&data->original, data->location, is_object ? DECL_SOURCE_LOCATION(object) : UNKNOWN_LOCATION);
    bool has_enum_cast = false;
    for (std::size_t index = before; index < state.findings.size(); ++index) {
        has_enum_cast = has_enum_cast || state.findings[index].kind == Kind::enum_cast;
    }
    if (has_enum_cast && object != NULL_TREE && VAR_P(object)) {
        enum_cast_folded_variables.insert(DECL_UID(object));
    }
}

// A variable of a namespace or a static data member whose initializer is an
// empty brace with a 0 that names no enumerator (the casts into an
// enumeration).  The walk of a body reads each local variable.
void on_finish_enum_decl(void* gcc_data, void*) {
    tree decl = static_cast<tree>(gcc_data);
    if (decl == NULL_TREE || !VAR_P(decl) || DECL_FUNCTION_SCOPE_P(decl)
        || !is_quarantined(DECL_SOURCE_LOCATION(decl))) {
        return;
    }
    check_zero_init(decl, DECL_INITIAL(decl), DECL_SOURCE_LOCATION(decl));
}

// ── The specializations (the proof routes) ──────────────────────────────

// True when a template argument holds a pointer to a member: a constant of a
// pointer to a member, the address of a member of a class, or a class
// template instance whose arguments hold one.  Complexity: O(nodes of the
// argument).
bool holds_member_pointer(tree argument, int depth) {
    if (argument == NULL_TREE || argument == error_mark_node || depth >= kTypeDepth) {
        return false;
    }
    if (ARGUMENT_PACK_P(argument)) {
        tree packed = ARGUMENT_PACK_ARGS(argument);
        for (int index = 0; index < TREE_VEC_LENGTH(packed); ++index) {
            if (holds_member_pointer(TREE_VEC_ELT(packed, index), depth + 1)) {
                return true;
            }
        }
        return false;
    }
    if (TYPE_P(argument)) {
        tree main_type = TYPE_MAIN_VARIANT(argument);
        if (!CLASS_TYPE_P(main_type) || CLASSTYPE_TEMPLATE_INFO(main_type) == NULL_TREE) {
            return false;
        }
        tree arguments = INNERMOST_TEMPLATE_ARGS(CLASSTYPE_TI_ARGS(main_type));
        for (int index = 0; arguments != NULL_TREE && index < TREE_VEC_LENGTH(arguments); ++index) {
            if (holds_member_pointer(TREE_VEC_ELT(arguments, index), depth + 1)) {
                return true;
            }
        }
        return false;
    }
    tree value = tree_strip_any_location_wrapper(argument);
    switch (TREE_CODE(value)) {
        case PTRMEM_CST:
        case OFFSET_REF:
            return true;
        case NOP_EXPR:
        case CONVERT_EXPR:
        case VIEW_CONVERT_EXPR:
            return holds_member_pointer(TREE_OPERAND(value, 0), depth + 1);
        case ADDR_EXPR: {
            tree operand = TREE_OPERAND(value, 0);
            return operand != NULL_TREE
                && (TREE_CODE(operand) == SCOPE_REF || TREE_CODE(operand) == OFFSET_REF
                    || TREE_CODE(operand) == BASELINK || (DECL_P(operand) && DECL_CLASS_SCOPE_P(operand)));
        }
        default:
            return false;
    }
}

// True when the innermost arguments of the template arguments ARGUMENTS hold
// a pointer to a member.
bool holds_member_pointer_in(tree arguments) {
    tree inner = arguments != NULL_TREE ? INNERMOST_TEMPLATE_ARGS(arguments) : NULL_TREE;
    if (inner == NULL_TREE || TREE_CODE(inner) != TREE_VEC) {
        return false;
    }
    for (int index = 0; index < TREE_VEC_LENGTH(inner); ++index) {
        if (holds_member_pointer(TREE_VEC_ELT(inner, index), 0)) {
            return true;
        }
    }
    return false;
}

// The qualified name of the most general template of TEMPLATE_DECL.
std::string template_key(tree template_decl) {
    tree general = most_general_template(template_decl);
    return qualified_name(general != NULL_TREE ? general : template_decl);
}

// An explicit specialization of a function template or a variable template:
// the route function-specialization for a function, and the route
// member-pointer-specialization when its template arguments hold a pointer to
// a member.  An explicit specialization of a member of an instance of a class
// template, such as `template <> void X<int>::f()`, is no specialization of a
// function template.
void check_decl_specialization(tree decl) {
    if (!VAR_OR_FUNCTION_DECL_P(decl) || DECL_LANG_SPECIFIC(decl) == nullptr || !DECL_TEMPLATE_SPECIALIZATION(decl)
        || DECL_TEMPLATE_INFO(decl) == NULL_TREE) {
        return;
    }
    tree template_decl = DECL_TI_TEMPLATE(decl);
    if (template_decl == NULL_TREE || TREE_CODE(template_decl) != TEMPLATE_DECL || !PRIMARY_TEMPLATE_P(template_decl)) {
        return;
    }
    location_t location = DECL_SOURCE_LOCATION(decl);
    std::string key = template_key(template_decl);
    if (TREE_CODE(decl) == FUNCTION_DECL) {
        record_route(Kind::route_function_specialization, location, key);
    }
    if (holds_member_pointer_in(DECL_TI_ARGS(decl))) {
        record_route(Kind::route_member_pointer_specialization, location, key);
    }
}

// The template decl of a class template instance or specialization TYPE, or
// null.
tree class_template_of(tree type) {
    if (!CLASS_TYPE_P(type) || CLASSTYPE_TEMPLATE_INFO(type) == NULL_TREE) {
        return NULL_TREE;
    }
    tree template_decl = CLASSTYPE_TI_TEMPLATE(type);
    return template_decl != NULL_TREE && TREE_CODE(template_decl) == TEMPLATE_DECL ? template_decl : NULL_TREE;
}

// An explicit specialization of a class template whose template arguments
// hold a pointer to a member.
void check_class_specialization(tree type) {
    if (!CLASSTYPE_TEMPLATE_SPECIALIZATION(type) || uses_template_parms(type)
        || !holds_member_pointer_in(CLASSTYPE_TI_ARGS(type))) {
        return;
    }
    if (tree template_decl = class_template_of(type)) {
        record_route(Kind::route_member_pointer_specialization, DECL_SOURCE_LOCATION(TYPE_MAIN_DECL(type)),
                     template_key(template_decl));
    }
}

// True when a parameter of the innermost template parameter list of
// TEMPLATE_DECL is no type, so that an argument can be a pointer to a member.
bool has_value_parameter(tree template_decl) {
    tree levels = DECL_TEMPLATE_PARMS(template_decl);
    tree inner = levels != NULL_TREE ? INNERMOST_TEMPLATE_PARMS(levels) : NULL_TREE;
    for (int index = 0; inner != NULL_TREE && index < TREE_VEC_LENGTH(inner); ++index) {
        tree parameter = TREE_VALUE(TREE_VEC_ELT(inner, index));
        if (parameter != NULL_TREE && TREE_CODE(parameter) == PARM_DECL) {
            return true;
        }
    }
    return false;
}

// The template friends of a class of include/: each class template that the
// class befriends, for the end of the unit.  The pattern of a class template
// with a parameter that is no type, for the end of the unit too.  A class with
// no friend and no template costs two tests.
void note_route_templates(tree type, location_t location) {
    if (CLASSTYPE_FRIEND_CLASSES(type) != NULL_TREE) {
        Place place = expansion_place(location);
        if (place.file != nullptr && has_prefix(place.file->relative, "include/")) {
            for (tree entry = CLASSTYPE_FRIEND_CLASSES(type); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
                tree befriended = TREE_VALUE(entry);
                if (befriended != NULL_TREE && TREE_CODE(befriended) == TEMPLATE_DECL
                    && route_templates.befriended_seen.insert(befriended).second) {
                    route_templates.befriended.push_back(befriended);
                }
            }
        }
    }
    tree template_decl = class_template_of(type);
    if (template_decl != NULL_TREE && PRIMARY_TEMPLATE_P(template_decl)
        && TREE_TYPE(DECL_TEMPLATE_RESULT(template_decl)) == type && has_value_parameter(template_decl)
        && route_templates.value_parameters_seen.insert(template_decl).second) {
        route_templates.value_parameters.push_back(template_decl);
    }
}

// True when TYPE names the class TARGET: TARGET itself, through a reference, a
// pointer, an array, a cv qualifier, or a template argument of a class, to
// kGateDepth levels.  A template type parameter names each class.  The walk
// reads each type of an argument pack, and the pattern of a pack expansion.
bool names_class(tree type, tree target, int depth) {
    if (type == NULL_TREE || type == error_mark_node || depth > kGateDepth) {
        return false;
    }
    while (TREE_CODE(type) == REFERENCE_TYPE || TREE_CODE(type) == POINTER_TYPE || TREE_CODE(type) == ARRAY_TYPE) {
        type = TREE_TYPE(type);
    }
    if (TREE_CODE(type) == TYPE_PACK_EXPANSION) {
        return names_class(PACK_EXPANSION_PATTERN(type), target, depth + 1);
    }
    if (TREE_CODE(type) == TEMPLATE_TYPE_PARM) {
        return true;
    }
    type = TYPE_MAIN_VARIANT(type);
    if (type == target) {
        return true;
    }
    if (!CLASS_TYPE_P(type)) {
        return false;
    }
    bool is_named = false;
    visit_type_arguments(type, [&](tree argument) { is_named = is_named || names_class(argument, target, depth + 1); });
    return is_named;
}

// True when the friend class BEFRIENDED can reach the class TARGET: through a
// field, a parameter of a member function, or a template argument of the
// friend.  A friend class that is a template parameter, a class template or
// an incomplete class can reach it, so the walk fails closed.
bool can_reach_class(tree befriended, tree target) {
    if (befriended == NULL_TREE || !TYPE_P(befriended) || TREE_CODE(befriended) == TEMPLATE_TYPE_PARM) {
        return true;
    }
    tree friend_type = TYPE_MAIN_VARIANT(befriended);
    if (!CLASS_TYPE_P(friend_type) || !COMPLETE_TYPE_P(friend_type) || names_class(friend_type, target, 1)) {
        return true;
    }
    for (tree member = TYPE_FIELDS(friend_type); member != NULL_TREE; member = DECL_CHAIN(member)) {
        if ((TREE_CODE(member) == FIELD_DECL || VAR_P(member)) && names_class(TREE_TYPE(member), target, 0)) {
            return true;
        }
        tree function = TREE_CODE(member) == TEMPLATE_DECL ? DECL_TEMPLATE_RESULT(member) : member;
        if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL) {
            continue;
        }
        for (tree parameter = TYPE_ARG_TYPES(TREE_TYPE(function));
             parameter != NULL_TREE && parameter != void_list_node; parameter = TREE_CHAIN(parameter)) {
            if (names_class(TREE_VALUE(parameter), target, 0)) {
                return true;
            }
        }
    }
    return false;
}

// Each friend function and each friend function template of a class that
// states synchronized{}, and each friend class that can reach the class: the
// route synchronized-friend (the proof routes).  A class with no friend costs
// one test.
void check_synchronized_friends(tree type, location_t location) {
    static tree const synchronized = get_identifier("synchronized");
    static tree const transfer = get_identifier("transfer");
    tree decl = TYPE_MAIN_DECL(type);
    if (decl == NULL_TREE || (DECL_FRIENDLIST(decl) == NULL_TREE && CLASSTYPE_FRIEND_CLASSES(type) == NULL_TREE)
        || !carries_base_annotation(TYPE_ATTRIBUTES(type), synchronized, transfer)) {
        return;
    }
    std::string const owner = qualified_name(decl);
    for (tree friends = DECL_FRIENDLIST(decl); friends != NULL_TREE; friends = TREE_CHAIN(friends)) {
        for (tree item = TREE_VALUE(friends); item != NULL_TREE; item = TREE_CHAIN(item)) {
            tree friend_decl = TREE_VALUE(item);
            if (friend_decl != NULL_TREE) {
                record_route(Kind::route_synchronized_friend, location,
                             owner + " befriends " + qualified_name(friend_decl));
            }
        }
    }
    tree target = TYPE_MAIN_VARIANT(type);
    for (tree entry = CLASSTYPE_FRIEND_CLASSES(type); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
        tree befriended = TREE_VALUE(entry);
        if (befriended == NULL_TREE || !can_reach_class(befriended, target)) {
            continue;
        }
        tree parameter_name = TREE_CODE(befriended) == TEMPLATE_TYPE_PARM && TYPE_NAME(befriended) != NULL_TREE
                                ? DECL_NAME(TYPE_NAME(befriended))
                                : NULL_TREE;
        std::string const name = parameter_name != NULL_TREE ? IDENTIFIER_POINTER(parameter_name)
                               : TYPE_P(befriended)          ? type_text(befriended)
                                                             : qualified_name(befriended);
        record_route(Kind::route_synchronized_friend, location, owner + " befriends class " + name);
    }
}

// The location that defines a class template: its pattern.
location_t pattern_location(tree template_decl) {
    tree result = DECL_TEMPLATE_RESULT(template_decl);
    return result != NULL_TREE && TREE_CODE(result) == TYPE_DECL && CLASS_TYPE_P(TREE_TYPE(result))
             ? DECL_SOURCE_LOCATION(TYPE_MAIN_DECL(TREE_TYPE(result)))
             : DECL_SOURCE_LOCATION(template_decl);
}

// Each explicit and each partial specialization of a befriended class
// template outside the file that defines the template with a body: the route
// friend-template-specialization.  A template with no definition in the unit
// has no defining file here, so each of its specializations counts.
void read_friend_specializations(tree befriended) {
    tree general = most_general_template(befriended);
    if (general == NULL_TREE) {
        general = befriended;
    }
    tree result = DECL_TEMPLATE_RESULT(general);
    if (result == NULL_TREE || TREE_CODE(result) != TYPE_DECL || !CLASS_TYPE_P(TREE_TYPE(result))) {
        return;
    }
    const FileEntry* home =
        COMPLETE_TYPE_P(TREE_TYPE(result)) ? expansion_place(pattern_location(general)).file : nullptr;
    std::string key = qualified_name(general);
    auto read_site = [&](location_t location) {
        if (expansion_place(location).file != home || home == nullptr) {
            record_route(Kind::route_friend_template_specialization, location, key);
        }
    };
    for (tree entry = DECL_TEMPLATE_SPECIALIZATIONS(general); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
        tree partial = TREE_VALUE(entry);
        if (partial != NULL_TREE && TREE_CODE(partial) == TEMPLATE_DECL) {
            read_site(pattern_location(partial));
        }
    }
    for (tree entry = DECL_TEMPLATE_INSTANTIATIONS(general); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
        tree specialization = TREE_VALUE(entry);
        if (specialization != NULL_TREE && CLASS_TYPE_P(specialization)
            && CLASSTYPE_TEMPLATE_SPECIALIZATION(specialization) && !uses_template_parms(specialization)) {
            read_site(DECL_SOURCE_LOCATION(TYPE_MAIN_DECL(specialization)));
        }
    }
}

// Each explicit specialization of a class template with a parameter that is
// no type, also one that the unit only declares (check_class_specialization).
void read_value_specializations(tree template_decl) {
    for (tree entry = DECL_TEMPLATE_INSTANTIATIONS(template_decl); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
        tree specialization = TREE_VALUE(entry);
        if (specialization != NULL_TREE && CLASS_TYPE_P(specialization)) {
            check_class_specialization(specialization);
        }
    }
}

// ── The refined parameters (the refined parameters) ─────────────────────

// The cite row of the predicate of a refinement type TYPE, or null.
const CiteRow* cite_of_refinement(tree type) {
    type = non_reference(type);
    if (type == NULL_TREE || !CLASS_TYPE_P(type) || CLASSTYPE_TEMPLATE_INFO(type) == NULL_TREE) {
        return nullptr;
    }
    tree main_type = TYPE_MAIN_VARIANT(type);
    tree template_decl = most_general_template(CLASSTYPE_TI_TEMPLATE(main_type));
    if (template_decl == NULL_TREE || DECL_NAME(template_decl) != names.refinement
        || qualified_name(template_decl) != "fixy::Refinement") {
        return nullptr;
    }
    tree arguments = INNERMOST_TEMPLATE_ARGS(CLASSTYPE_TI_ARGS(main_type));
    if (arguments == NULL_TREE || TREE_VEC_LENGTH(arguments) == 0) {
        return nullptr;
    }
    tree predicate = TREE_VEC_ELT(arguments, 0);
    tree predicate_type = predicate != NULL_TREE && TYPE_P(predicate) ? predicate
                        : predicate != NULL_TREE                      ? TREE_TYPE(predicate)
                                                                      : NULL_TREE;
    if (predicate_type == NULL_TREE || !CLASS_TYPE_P(predicate_type)) {
        return nullptr;
    }
    std::string name = qualified_name(TYPE_MAIN_DECL(TYPE_MAIN_VARIANT(predicate_type)));
    for (const CiteRow& cite : state.table.cites) {
        if (cite.predicate == name) {
            return &cite;
        }
    }
    return nullptr;
}

// The refined parameters of FUNCTION whose predicate has a cite row.
std::vector<RefinedParameter> refined_parameters_of(tree function) {
    std::vector<RefinedParameter> found;
    if (names.cited.empty()) {
        return found;
    }
    for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE; parameter = DECL_CHAIN(parameter)) {
        if (DECL_ARTIFICIAL(parameter) || TREE_CODE(parameter) != PARM_DECL) {
            continue;
        }
        if (const CiteRow* cite = cite_of_refinement(TREE_TYPE(parameter))) {
            found.push_back(RefinedParameter{parameter, cite});
        }
    }
    return found;
}

// True when a macro of the precondition family expands the token at
// LOCATION.  Complexity: O(depth of the macro expansion).
bool is_in_precondition(location_t location) {
    location_t current = location;
    for (int depth = 0; depth < kMacroDepth && linemap_location_from_macro_expansion_p(line_table, current); ++depth) {
        const line_map* map = linemap_lookup(line_table, current);
        cpp_hashnode* macro = MACRO_MAP_MACRO(linemap_check_macro(map));
        const char* name = macro != nullptr ? reinterpret_cast<const char*>(NODE_NAME(macro)) : "";
        if (std::strcmp(name, "CRUCIBLE_PRE") == 0 || std::strcmp(name, "CRUCIBLE_PRE_FAST") == 0
            || std::strcmp(name, "CRUCIBLE_PRE_MSG") == 0) {
            return true;
        }
        current = linemap_unwind_toward_expansion(line_table, current, &map);
    }
    return false;
}

tree find_parameter(tree* node_pointer, int*, void* data) {
    return *node_pointer == static_cast<tree>(data) ? *node_pointer : NULL_TREE;
}

// A call of a decide procedure that tests again the predicate of a refined
// parameter of the function of the walk.  The entity names the function by
// its qualified name, so two overloads of one name in a file share a row.
void check_retest(tree call, location_t location, const BodyWalk& walk) {
    tree procedure = NULL_TREE;
    for_each_function(callee_of(call), [&](tree function) {
        tree context = CP_DECL_CONTEXT(function);
        if (procedure == NULL_TREE && names.cited.count(DECL_NAME(function)) != 0 && context != NULL_TREE
            && TREE_CODE(context) == NAMESPACE_DECL && DECL_NAME(context) == names.decide) {
            procedure = DECL_NAME(function);
        }
    });
    if (procedure == NULL_TREE || !is_in_precondition(location)) {
        return;
    }
    for (const RefinedParameter& refined : walk.refined) {
        bool is_cited = false;
        for (const std::string& cited : refined.cite->procedures) {
            is_cited = is_cited || cited == IDENTIFIER_POINTER(procedure);
        }
        bool is_named = false;
        for (int index = 0; index < argument_count(call) && !is_named && is_cited; ++index) {
            tree argument = argument_at(call, index);
            is_named = argument != NULL_TREE
                    && cp_walk_tree_without_duplicates(&argument, find_parameter, refined.parameter) != NULL_TREE;
        }
        if (is_named) {
            record_in_unit(Kind::refined_retest, location,
                           qualified_name(walk.function) + ": " + simple_name(refined.parameter)
                               + ": decide::" + IDENTIFIER_POINTER(procedure));
        }
    }
}

// ── The grants (the grants) ─────────────────────────────────────────────

// One function that the code names: its name, the enumeration of the system
// calls is not known before the end of the unit.
struct NamedFunction {
    std::string name;
    location_t location = UNKNOWN_LOCATION;
    bool is_library = false;  // a function of the global namespace of a library header
};

// One call of syscall() or of the raw system call primitive: the number of
// syscall() when its first argument is a constant, the enumerator of the
// primitive, and the place.
struct SyscallCall {
    bool has_number = false;
    long long number = 0;
    std::string enumerator;  // the enumerator of a call of the primitive, or ""
    location_t location = UNKNOWN_LOCATION;
};

// The facts of the code of one body: the functions that it names, its calls
// of syscall() and of the primitive, and the functions of a door file that it
// calls.
struct BodyFacts {
    std::vector<NamedFunction> named;
    std::vector<SyscallCall> syscalls;
    std::vector<std::pair<tree, location_t>> doors;
};

// The facts of a grant file in this unit.  Each reader of the facts runs in
// the parse (the collections of plugin.h).
struct GrantUnit {
    bool is_seen = false;  // the unit walked a body or expanded a macro body of the grant file
    BodyFacts facts;
};

std::unordered_map<const GrantRow*, GrantUnit> grant_units;

// The grant row of the door file that holds FUNCTION, or null.
const GrantRow* door_row_of(tree function) {
    const char* file = DECL_SOURCE_FILE(function);
    return file != nullptr ? classify_file(file).grant_door : nullptr;
}

struct FactsWalk {
    BodyFacts* facts = nullptr;
    location_t last = UNKNOWN_LOCATION;
    hash_set<tree>* visited = nullptr;
};

tree collect_body_facts(tree* node_pointer, int* walk_subtrees, void* data);

// The initializer of a local of a pattern.  A template keeps it in
// DECL_INITIAL, and cp_walk_tree does not reach it outside template
// processing.
void collect_local_facts(tree decl, FactsWalk& walk) {
    if (decl != NULL_TREE && VAR_P(decl) && DECL_INITIAL(decl) != NULL_TREE) {
        cp_walk_tree(&DECL_INITIAL(decl), collect_body_facts, &walk, walk.visited);
    }
}

// The facts of one node of a body (the grants).  A function counts where the
// code names it: a call, an address or a candidate of a dependent call.
tree collect_body_facts(tree* node_pointer, int* walk_subtrees, void* data) {
    tree node = *node_pointer;
    FactsWalk& walk = *static_cast<FactsWalk*>(data);
    if (EXPR_P(node) && EXPR_HAS_LOCATION(node)) {
        walk.last = EXPR_LOCATION(node);
    }
    switch (TREE_CODE(node)) {
        case DECL_EXPR:
            collect_local_facts(DECL_EXPR_DECL(node), walk);
            return NULL_TREE;
        case BIND_EXPR:
            for (tree variable = BIND_EXPR_VARS(node); variable != NULL_TREE; variable = DECL_CHAIN(variable)) {
                collect_local_facts(variable, walk);
            }
            return NULL_TREE;
        case FUNCTION_DECL:
        case OVERLOAD:
        case TEMPLATE_DECL:
        case BASELINK:
            for_each_function(node, [&](tree function) {
                if (DECL_NAME(function) == NULL_TREE) {
                    return;
                }
                walk.facts->named.push_back(NamedFunction{IDENTIFIER_POINTER(DECL_NAME(function)), walk.last,
                                                          library_of(function) == Library::c_library});
                if (door_row_of(function) != nullptr) {
                    walk.facts->doors.emplace_back(function, walk.last);
                }
            });
            *walk_subtrees = 0;
            return NULL_TREE;
        case CALL_EXPR: {
            bool is_syscall = false;
            bool is_primitive = false;
            for_each_function(callee_of(node), [&](tree function) {
                is_syscall = is_syscall || is_library_function(function, names.syscall);
                is_primitive = is_primitive || is_primitive_row_function(function, names.primitive_last_names);
            });
            if (is_syscall || is_primitive) {
                SyscallCall call;
                if (is_primitive) {
                    call.enumerator = first_enumerator_name(node);
                } else {
                    call.has_number = syscall_number_of(node, call.number);
                }
                call.location = EXPR_HAS_LOCATION(node) ? EXPR_LOCATION(node) : walk.last;
                walk.facts->syscalls.push_back(std::move(call));
            }
            return NULL_TREE;
        }
        default:
            return NULL_TREE;
    }
}

// The facts of the body or the initializer BODY.  Complexity: O(nodes of the
// body).
void collect_facts(tree* body, location_t location, BodyFacts& facts) {
    if (body == nullptr || *body == NULL_TREE) {
        return;
    }
    hash_set<tree> visited;
    FactsWalk walk;
    walk.facts = &facts;
    walk.last = location;
    walk.visited = &visited;
    cp_walk_tree(body, collect_body_facts, &walk, &visited);
}

// Each file that the preprocessor enters (the grants).  A grant file gets its
// entry in grant_units when the unit enters the file, before the unit can
// expand a macro of the file.  So a macro body of the grant file gives its
// facts in each body and initializer that the unit walks after that point,
// in each order of the walks.
void on_enter_grant_file(void* gcc_data, void*) {
    const char* name = static_cast<const char*>(gcc_data);
    if (name == nullptr) {
        return;
    }
    if (const GrantRow* grant = classify_file(name).grant) {
        grant_units.try_emplace(grant);
    }
}

// The grant row of the grant file that holds LOCATION, or null.  A unit that
// entered no grant file pays one test.
const GrantRow* grant_row_at(location_t location) {
    if (grant_units.empty()) {
        return nullptr;
    }
    Place place = place_of(location, Scope::quarantine);
    return place.file != nullptr ? place.file->grant : nullptr;
}

// The facts of an expression NODE of a body outside a grant file, when a macro
// body of a grant file spells it at LOCATION (the grants).  The grant file
// issues such a call in each file that expands its macro, and the unit reads
// the grant file, also when it walks no body of the grant file.  A location
// that no macro expansion gives costs one test.
void collect_macro_facts(tree node, location_t location) {
    if (!linemap_location_from_macro_expansion_p(line_table, location)) {
        return;
    }
    const GrantRow* grant = grant_row_at(location);
    if (grant == nullptr) {
        return;
    }
    GrantUnit& unit = grant_units[grant];
    unit.is_seen = true;
    FactsWalk walk;
    walk.facts = &unit.facts;
    walk.last = location;
    int walk_subtrees = 1;
    if (TREE_CODE(node) == CALL_EXPR) {
        collect_body_facts(&node, &walk_subtrees, &walk);
    }
    for (int index = 0; index < TREE_OPERAND_LENGTH(node); ++index) {
        tree operand = TREE_OPERAND(node, index);
        if (operand == NULL_TREE) {
            continue;
        }
        switch (TREE_CODE(operand)) {
            case FUNCTION_DECL:
            case OVERLOAD:
            case TEMPLATE_DECL:
            case BASELINK:
                collect_body_facts(&operand, &walk_subtrees, &walk);
                break;
            default:
                break;
        }
    }
}

// ── The raw sizes (the rule quarantine) ─────────────────────────────────

// True when TYPE is a Quantity of foundation/core/Quantity.h whose unit is
// unit::Element or unit::Byte, such as ElementCount and ByteCount: a count of
// elements or of bytes (the raw sizes).  A class that is no instance of a
// template named Quantity costs one compare.
bool is_size_quantity(tree type) {
    type = type != NULL_TREE && TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
    if (type == NULL_TREE || !CLASS_TYPE_P(type) || CLASSTYPE_TEMPLATE_INFO(type) == NULL_TREE) {
        return false;
    }
    tree template_decl = CLASSTYPE_TI_TEMPLATE(type);
    tree arguments = INNERMOST_TEMPLATE_ARGS(CLASSTYPE_TI_ARGS(type));
    if (template_decl == NULL_TREE || DECL_NAME(template_decl) != names.quantity || arguments == NULL_TREE
        || TREE_VEC_LENGTH(arguments) < 1) {
        return false;
    }
    tree unit = TREE_VEC_ELT(arguments, 0);
    if (!TYPE_P(unit) || TYPE_NAME(unit) == NULL_TREE
        || qualified_name(template_decl) != "foundation::core::Quantity") {
        return false;
    }
    std::string const unit_name = qualified_name(TYPE_NAME(unit));
    return unit_name == "foundation::core::unit::Element" || unit_name == "foundation::core::unit::Byte";
}

// The entity of a finding of the kind raw-size-arithmetic at the number of a
// count of elements or of bytes of the type TYPE: the class and the operator.
std::string count_entity(tree type, const char* operation) {
    return qualified_name(TYPE_MAIN_DECL(TYPE_MAIN_VARIANT(type))) + " (" + operation + ")";
}

// The place of the size or index argument of FUNCTION, from 0 and with no
// object of a member function, or -1 when FUNCTION is no size door (the raw
// sizes).  The constructor of a count of elements or of bytes from its number
// is a size door, so each door that takes an ElementCount or a ByteCount
// reads its count there.  A
// function whose last name no size-door row has costs one lookup.
int size_argument_of(tree function) {
    if (DECL_CONSTRUCTOR_P(function) && is_size_quantity(DECL_CONTEXT(function))) {
        tree first = FUNCTION_FIRST_USER_PARM(function);
        return first != NULL_TREE && INTEGRAL_TYPE_P(TREE_TYPE(first)) ? 0 : -1;
    }
    if (names.size_door_last_names.count(DECL_NAME(function)) != 0) {
        std::string const name = qualified_name(function);
        for (const SizeDoorRow& row : state.table.size_doors) {
            if (row.function == name) {
                return row.position;
            }
        }
    }
    tree scope = DECL_CONTEXT(function);
    bool const is_subscript = DECL_LANG_SPECIFIC(function) != nullptr && DECL_OVERLOADED_OPERATOR_P(function)
                           && DECL_OVERLOADED_OPERATOR_IS(function, ARRAY_REF);
    if (is_subscript && scope != NULL_TREE && TYPE_P(scope)
        && place_of(DECL_SOURCE_LOCATION(function), Scope::quarantine).file_class == FileClass::base) {
        return 0;
    }
    return -1;
}

// NODE with no location wrapper and no conversion.  The pattern of a
// template keeps a static_cast and a functional cast of one operand as a
// node of its own.  Complexity: one step for each conversion.
tree without_conversions(tree node) {
    for (int depth = 0; node != NULL_TREE && depth < kTypeDepth; ++depth) {
        node = tree_strip_any_location_wrapper(node);
        tree_code const code = TREE_CODE(node);
        if (code == CAST_EXPR) {
            tree operands = TREE_OPERAND(node, 0);
            if (operands == NULL_TREE || TREE_CODE(operands) != TREE_LIST || TREE_CHAIN(operands) != NULL_TREE) {
                return node;
            }
            node = TREE_VALUE(operands);
            continue;
        }
        if (!CONVERT_EXPR_P(node) && code != NON_LVALUE_EXPR && code != VIEW_CONVERT_EXPR && code != IMPLICIT_CONV_EXPR
            && code != STATIC_CAST_EXPR) {
            return node;
        }
        node = TREE_OPERAND(node, 0);
    }
    return node;
}

// True when the variable NODE is const.  The pattern of a template marks
// the type of a const local, and the variable only in its instance.
bool is_const_variable(tree node) { return VAR_P(node) && (TREE_READONLY(node) || CP_TYPE_CONST_P(TREE_TYPE(node))); }

// True when the operand NODE has its value in the source: an integer
// constant, a variable of an integral type whose initializer is one, a
// parameter of a template and a sizeof or an alignof.  The front end folds
// such an operand outside a template, and the pattern of a template keeps
// it, so the two give the same answer.
bool is_constant_operand(tree node) {
    node = without_conversions(node);
    if (node == NULL_TREE) {
        return false;
    }
    switch (TREE_CODE(node)) {
        case INTEGER_CST:
        case TEMPLATE_PARM_INDEX:
        case SIZEOF_EXPR:
        case ALIGNOF_EXPR:
            return true;
        case VAR_DECL: {
            tree initial = DECL_INITIAL(node);
            return is_const_variable(node) && INTEGRAL_TYPE_P(TREE_TYPE(node)) && initial != NULL_TREE
                && TREE_CODE(without_conversions(initial)) == INTEGER_CST;
        }
        default:
            return false;
    }
}

// The initializer of the const local NODE of the walked body, or null.  The
// pattern of a template keeps it as the initial value, and the statement
// that initializes the local gives it in a body that is no template.
tree local_initializer_of(tree node, const BodyWalk& walk) {
    if (!is_const_variable(node) || TREE_STATIC(node) || !DECL_FUNCTION_SCOPE_P(node)) {
        return NULL_TREE;
    }
    if (DECL_INITIAL(node) != NULL_TREE) {
        return DECL_INITIAL(node);
    }
    auto found = walk.local_initializers.find(node);
    return found != walk.local_initializers.end() ? found->second : NULL_TREE;
}

// The operator of NODE when it is a sum or a product of an unsigned type of
// 64 bits with no constant operand, through the conversions of the argument
// and one const local of the function, or null (the raw sizes).  A sum or a
// product with one constant operand gives the operator of its other operand.
// So (a + b) * 4 counts, and so does a sum of products such as a * 8 + b * 4,
// which the front end folds to (a * 2 + b) * 4.  A size times a constant
// alone, such as a * 4, gives null.  Complexity: one step for each sum and
// product of the argument.
const char* raw_size_operation(tree node, const BodyWalk& walk, bool is_local_read) {
    node = without_conversions(node);
    if (node == NULL_TREE) {
        return nullptr;
    }
    if (tree initializer = !is_local_read ? local_initializer_of(node, walk) : NULL_TREE; initializer != NULL_TREE) {
        return raw_size_operation(initializer, walk, true);
    }
    tree_code const code = TREE_CODE(node);
    tree type = TREE_TYPE(node);
    if ((code != PLUS_EXPR && code != MULT_EXPR) || type == NULL_TREE || TREE_CODE(type) != INTEGER_TYPE
        || !TYPE_UNSIGNED(type) || TYPE_PRECISION(type) != 64) {
        return nullptr;
    }
    tree left = TREE_OPERAND(node, 0);
    tree right = TREE_OPERAND(node, 1);
    bool const is_left_constant = is_constant_operand(left);
    bool const is_right_constant = is_constant_operand(right);
    if (is_left_constant && is_right_constant) {
        return nullptr;
    }
    if (is_left_constant || is_right_constant) {
        return raw_size_operation(is_left_constant ? right : left, walk, is_local_read);
    }
    return code == PLUS_EXPR ? "+" : "*";
}

// A sum or a product of the kind raw-size-arithmetic as the size or index
// argument of a call of a size door, in a quarantined file (the raw sizes).
// A resolved call of a member function holds its object as the first
// argument.  The pattern of a template keeps the object in the callee, a
// member access, and not in the arguments.  A call of no size door costs one
// lookup for each function that its callee can name.
void check_raw_size(tree call, location_t location, const BodyWalk& walk) {
    tree door = NULL_TREE;
    int position = -1;
    tree callee = callee_of(call);
    for_each_function(callee, [&](tree function) {
        if (door == NULL_TREE) {
            position = size_argument_of(function);
            door = position >= 0 ? function : NULL_TREE;
        }
    });
    if (door == NULL_TREE) {
        return;
    }
    bool const is_object_member = DECL_LANG_SPECIFIC(door) != nullptr && DECL_OBJECT_MEMBER_FUNCTION_P(door);
    if (is_object_member && callee != NULL_TREE && TREE_CODE(callee) != COMPONENT_REF) {
        ++position;
    }
    if (position >= argument_count(call) || !is_quarantined(location)) {
        return;
    }
    if (const char* operation = raw_size_operation(argument_at(call, position), walk, false)) {
        bool const is_count = DECL_CONSTRUCTOR_P(door);
        record(Kind::raw_size_arithmetic, location,
               is_count ? count_entity(DECL_CONTEXT(door), operation) : qualified_name(door) + " (" + operation + ")");
    }
}

// A sum or a product of the kind raw-size-arithmetic as the one value of a
// functional cast to a count of elements or of bytes, in a quarantined file (the raw
// sizes).  The pattern of a template keeps ElementCount{a * b} with a
// dependent operand as a functional cast or as a braced list of the type, and
// a body that is no template holds a call of the constructor, which
// check_raw_size reads.
void check_raw_count(tree node, location_t location, const BodyWalk& walk) {
    if (!is_size_quantity(TREE_TYPE(node)) || !is_quarantined(location)) {
        return;
    }
    tree value = node;
    if (TREE_CODE(node) == CAST_EXPR) {
        tree operands = TREE_OPERAND(node, 0);
        value = operands != NULL_TREE && TREE_CODE(operands) == TREE_LIST && TREE_CHAIN(operands) == NULL_TREE
                  ? TREE_VALUE(operands)
                  : operands;
    }
    if (value != NULL_TREE && TREE_CODE(value) == CONSTRUCTOR) {
        value = CONSTRUCTOR_NELTS(value) == 1 ? CONSTRUCTOR_ELT(value, 0)->value : NULL_TREE;
    }
    if (value == NULL_TREE || TREE_CODE(value) == TREE_LIST) {
        return;
    }
    if (const char* operation = raw_size_operation(value, walk, false)) {
        record(Kind::raw_size_arithmetic, location, count_entity(TREE_TYPE(node), operation));
    }
}

// ── The routes of a call (the proof routes) ─────────────────────────────

// True when FUNCTION gives raw storage: an operator new or new[] of each
// scope, or a function with a name of names.allocators.
bool is_raw_allocator(tree function) {
    tree name = DECL_NAME(function);
    return name != NULL_TREE && (IDENTIFIER_NEW_OP_P(name) || names.allocators.count(name) != 0);
}

// True when the source range of RANGE holds the token at LOCATION.  Two
// tokens of one macro expansion compare by their position in the expansion.
bool range_holds(const source_range& range, location_t location) {
    return linemap_compare_locations(line_table, range.m_start, location) >= 0
        && linemap_compare_locations(line_table, location, range.m_finish) >= 0;
}

// A call of an allocation function whose source range holds the sizeof of a
// proof type: the route raw-allocation.  A call has one finding, with the
// first such sizeof of its range.  A unit with no sizeof of a proof type
// pays one test for each call.  Complexity: O(sizeofs of proof types) for
// each call of an allocation function.
void check_raw_allocation(tree call) {
    if (proof_sizes.empty() || !EXPR_HAS_LOCATION(call)) {
        return;
    }
    bool is_allocation = false;
    for_each_function(callee_of(call),
                      [&](tree function) { is_allocation = is_allocation || is_raw_allocator(function); });
    if (!is_allocation) {
        return;
    }
    location_t location = EXPR_LOCATION(call);
    source_range range = get_range_from_loc(line_table, location);
    for (const ProofSize& size : proof_sizes) {
        if (range_holds(range, size.location)) {
            record_route(Kind::route_raw_allocation, location, size.proof);
            return;
        }
    }
}

// A bit_cast, a call of a member of an allocator of a proof type, and a raw
// allocation with the size of a proof type.
void check_call_routes(tree call, location_t location) {
    check_raw_allocation(call);
    tree callee = callee_of(call);
    bool is_bit_cast = false;
    tree allocator = NULL_TREE;
    for_each_function(callee, [&](tree function) {
        is_bit_cast = is_bit_cast || DECL_NAME(function) == names.bit_cast;
        // A constructor builds the allocator of a default argument too, as in
        // std::vector<P>(count, value), and the source spells none.  A spelled
        // object of the class is a declaration or a temporary.
        tree context = DECL_CONTEXT(function);
        bool is_member_call = !DECL_CONSTRUCTOR_P(function) && !DECL_DESTRUCTOR_P(function);
        if (allocator == NULL_TREE && is_member_call && context != NULL_TREE && TYPE_P(context)) {
            allocator = allocator_proof_of(context, 0);
        }
    });
    if (allocator != NULL_TREE) {
        record_route(Kind::route_allocator, location, qualified_name(TYPE_MAIN_DECL(allocator)));
    }
    if (is_bit_cast) {
        tree target = TREE_TYPE(call);
        if (TREE_CODE(callee) == TEMPLATE_ID_EXPR || (TREE_CODE(callee) == ADDR_EXPR && target == NULL_TREE)) {
            tree arguments = TREE_CODE(callee) == TEMPLATE_ID_EXPR ? TREE_OPERAND(callee, 1) : NULL_TREE;
            target = arguments != NULL_TREE && TREE_CODE(arguments) == TREE_VEC && TREE_VEC_LENGTH(arguments) > 0
                       ? TREE_VEC_ELT(arguments, 0)
                       : target;
        }
        tree proof = target != NULL_TREE && TYPE_P(target) ? cast_target_proof(target) : NULL_TREE;
        if (proof != NULL_TREE) {
            record_route(Kind::route_pointer_cast, location, qualified_name(TYPE_MAIN_DECL(proof)));
        }
    }
}

// ── The walk of a body ──────────────────────────────────────────────────

void walk_expression(tree* expression, BodyWalk& walk);

// A new-expression.  Its entity is the operator, with no printed type
// (declaration.cpp, the entity of an object).  The call of an allocation
// function in owner.cpp gives the same entity.
void check_new_expression(tree expression, location_t location) {
    bool is_placement = TREE_OPERAND(expression, 0) != NULL_TREE;
    record(Kind::raw_new_delete, location, is_placement ? "placement new" : "new");
}

// A destructor call that the source spells, such as box.~Box().  The object
// has an owner that ends it later: the scope of a local, or the class of a
// member.  So a call by hand ends the object two times, and the storage that it
// owns goes back two times, as with a delete by hand.
//
// The front end makes the same call at the end of a scope and of a temporary, for
// each part of a class in its destructor, and for each part that a constructor
// built before an exception.  Such a call stands in a cleanup, or it has no
// location, or the location of one token.  A spelled call has a range that starts
// at the object, and its caret stands at the parenthesis after it.  The end of a
// temporary such as Owner{4} and the one of a delete-expression have such a range
// too, so the walk tells the calls of a cleanup and of a delete-expression apart
// by their place in the tree (walk_made_end).
//
// In a template, the front end keeps ~T of a dependent object as a BIT_NOT_EXPR
// of its type.  A call of a trivial destructor is a clobber and no call, so it
// gives no finding.
void check_spelled_end(tree call, const BodyWalk& walk) {
    location_t const place = EXPR_LOCATION(call);
    if (walk.is_in_made_end || place == UNKNOWN_LOCATION || get_start(place) == get_pure_location(place)) {
        return;
    }
    tree callee = callee_of(call);
    bool is_end = false;
    for_each_function(callee, [&](tree function) {
        is_end = is_end || (DECL_DESTRUCTOR_P(function) && !DECL_DELETING_DESTRUCTOR_P(function));
    });
    if (!is_end && walk.is_pattern && callee != NULL_TREE && TREE_CODE(callee) == COMPONENT_REF) {
        tree member = TREE_OPERAND(callee, 1);
        if (member != NULL_TREE && TREE_CODE(member) == SCOPE_REF) {
            member = TREE_OPERAND(member, 1);
        }
        is_end = member != NULL_TREE && TREE_CODE(member) == BIT_NOT_EXPR;
    }
    if (is_end) {
        record(Kind::raw_new_delete, walk.last, "destructor call");
    }
}

// An explicit temporary, such as one that the code passes to a template: a
// TARGET_EXPR that a constructor initializes, whose range starts at the name
// of its class (spells_class_at).  The source names the class there, and each
// library class that the class holds is a std-entity, as a functional cast in
// a template is.  An implicit list initialization has the flag
// TARGET_EXPR_LIST_INIT_P, and a call that returns a class calls no
// constructor, so neither is a finding.  A TARGET_EXPR with no location of
// its own is no finding either.  The allocator route of the class counts at
// the same place (the proof routes).
void check_temporary(tree target) {
    if (TARGET_EXPR_LIST_INIT_P(target) || TARGET_EXPR_INITIAL(target) == NULL_TREE || !EXPR_HAS_LOCATION(target)) {
        return;
    }
    location_t location = EXPR_LOCATION(target);
    tree callee = cp_get_callee_fndecl_nofold(TARGET_EXPR_INITIAL(target));
    if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL || !DECL_CONSTRUCTOR_P(callee)) {
        return;
    }
    note_walked_type(TREE_TYPE(target), location, false);
    if (allocator_proof_of(TREE_TYPE(target), 0) != NULL_TREE && spells_class_at(location, TREE_TYPE(target))) {
        check_allocator_type(TREE_TYPE(target), location);
    }
    const FileEntry* language = nullptr;
    LibraryClasses classes = library_classes_at(TREE_TYPE(target), location, Use::other, language);
    bool is_refused = is_standard_class(classes.refused);
    if ((!is_refused && classes.pending == NULL_TREE) || (language == nullptr && !is_quarantined(location))
        || !spells_class_at(location, TREE_TYPE(target))) {
        return;
    }
    if (is_refused) {
        record_library(Kind::std_entity, location, qualified_name(TYPE_MAIN_DECL(classes.refused)));
    }
    record_pending_class(classes, location);
}

// The closure type TYPE of a generic lambda: the pattern of its call operator.
// Outside a template, the body holds the closure object and no LAMBDA_EXPR at
// PLUGIN_PRE_GENERICIZE.  The call operator of a generic lambda is a template,
// and no PLUGIN_PRE_GENERICIZE reads a template, so the walk reads its pattern
// from the type of the closure.  The call operator of a lambda that is not
// generic has its own PLUGIN_PRE_GENERICIZE.  walk_body reads each function
// one time, also when many nodes have the type of one closure.
void check_closure(tree type) {
    if (type == NULL_TREE || !LAMBDA_TYPE_P(type)) {
        return;
    }
    tree call_operator = lambda_function(type);
    if (call_operator != NULL_TREE && generic_lambda_fn_p(call_operator)) {
        walk_body(call_operator, true);
    }
}

void check_local_decl(tree decl, BodyWalk& walk) {
    if (decl == NULL_TREE || state.walked.count(decl) != 0) {
        return;
    }
    state.walked.insert(decl);
    if (VAR_P(decl)) {
        bool is_binding = DECL_DECOMPOSITION_P(decl) && !DECL_DECOMP_IS_BASE(decl);
        bool is_proxy = DECL_HAS_VALUE_EXPR_P(decl) && !DECL_DECOMPOSITION_P(decl);
        bool is_artificial = DECL_ARTIFICIAL(decl) && !DECL_DECOMPOSITION_P(decl);
        if (!is_binding && !is_proxy && !is_artificial) {
            check_object(decl, Role::variable);
            check_foreign_declaration(decl);
            check_allocator_type(TREE_TYPE(decl), DECL_SOURCE_LOCATION(decl));
        }
        check_closure(TREE_TYPE(decl));
        // A template keeps the initializer of a local in DECL_INITIAL, and
        // cp_walk_tree does not reach it outside template processing.
        if (walk.is_pattern && DECL_INITIAL(decl) != NULL_TREE) {
            location_t saved = walk.last;
            walk.last = DECL_SOURCE_LOCATION(decl);
            walk_expression(&DECL_INITIAL(decl), walk);
            walk.last = saved;
        }
        return;
    }
    if (TREE_CODE(decl) == USING_DECL) {
        check_using(decl);
        return;
    }
    if (TREE_CODE(decl) == TYPE_DECL && !DECL_ARTIFICIAL(decl)) {
        check_alias(decl);
        check_allocator_type(DECL_ORIGINAL_TYPE(decl), DECL_SOURCE_LOCATION(decl));
        return;
    }
    if (TREE_CODE(decl) == TYPE_DECL && DECL_IMPLICIT_TYPEDEF_P(decl) && CLASS_TYPE_P(TREE_TYPE(decl))) {
        walk_class(TREE_TYPE(decl), walk.is_pattern);
    }
}

void check_lambda(tree lambda, BodyWalk& walk) {
    tree closure = LAMBDA_EXPR_CLOSURE(lambda);
    if (closure == NULL_TREE || !LAMBDA_TYPE_P(closure)) {
        return;
    }
    tree call_operator = lambda_function(closure);
    if (call_operator == NULL_TREE) {
        return;
    }
    // The call operator of a lambda that is not generic and not in a template
    // has its own PLUGIN_PRE_GENERICIZE.
    if (walk.is_pattern || generic_lambda_fn_p(call_operator)) {
        walk_body(call_operator, true);
    }
}

tree find_immediate_call(tree* node_pointer, int*, void*) {
    tree node = *node_pointer;
    if (TREE_CODE(node) == CALL_EXPR || TREE_CODE(node) == AGGR_INIT_EXPR) {
        tree callee = cp_get_callee_fndecl_nofold(node);
        if (callee != NULL_TREE && DECL_LANG_SPECIFIC(callee) != nullptr && DECL_IMMEDIATE_FUNCTION_P(callee)) {
            return node;
        }
    }
    return NULL_TREE;
}

bool holds_immediate_call(tree expression) {
    return expression != NULL_TREE
        && cp_walk_tree_without_duplicates(&expression, find_immediate_call, nullptr) != NULL_TREE;
}

// True when a parameter of FUNCTION has a default argument.  A call site asks
// for each call, so the answer is cached for each function.
bool has_default_argument(tree function) {
    auto cached = state.default_argument_of.find(function);
    if (cached != state.default_argument_of.end()) {
        return cached->second;
    }
    bool is_found = false;
    for (tree parameter = TYPE_ARG_TYPES(TREE_TYPE(function)); parameter != NULL_TREE && !is_found;
         parameter = TREE_CHAIN(parameter)) {
        is_found = TREE_PURPOSE(parameter) != NULL_TREE;
    }
    state.default_argument_of.emplace(function, is_found);
    return is_found;
}

// DR 2631: the compiler copies a default argument that holds an immediate
// invocation, such as std::source_location::current(), into each call, with
// the location of the call.  The declaration spells that default, and the call
// does not.  So the walk skips the argument of a parameter with a default when
// the argument holds an immediate invocation.  The default of an instantiated
// template can stay in its template form, so the test reads the argument, not
// the default.  Returns true when the callee has a default argument; the
// function then walks the operands of the call itself.
bool walk_call_without_immediate_defaults(tree call, BodyWalk& walk) {
    tree callee = cp_get_callee_fndecl_nofold(call);
    if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL || !has_default_argument(callee)) {
        return false;
    }
    bool is_aggregate = TREE_CODE(call) == AGGR_INIT_EXPR;
    walk_expression(is_aggregate ? &AGGR_INIT_EXPR_FN(call) : &CALL_EXPR_FN(call), walk);
    walk_expression(is_aggregate ? &AGGR_INIT_EXPR_SLOT(call) : &CALL_EXPR_STATIC_CHAIN(call), walk);
    int count = is_aggregate ? aggr_init_expr_nargs(call) : call_expr_nargs(call);
    tree parameter = TYPE_ARG_TYPES(TREE_TYPE(callee));
    for (int index = 0; index < count; ++index) {
        tree* argument = is_aggregate ? &AGGR_INIT_EXPR_ARG(call, index) : &CALL_EXPR_ARG(call, index);
        bool is_copied_default =
            parameter != NULL_TREE && TREE_PURPOSE(parameter) != NULL_TREE && holds_immediate_call(*argument);
        if (!is_copied_default) {
            walk_expression(argument, walk);
        }
        if (parameter != NULL_TREE) {
            parameter = TREE_CHAIN(parameter);
        }
    }
    return true;
}

// A type that the code names in an expression: the uses of the family owner,
// and the allocator route (the proof routes).
void check_named_type(tree type, location_t location) {
    check_type_use(type, location);
    check_allocator_type(type, location);
}

// Each declaration among the operands of NODE.  A list and a braced
// initializer hold operands too.
void check_named_operands(tree node, location_t location) {
    // A type is one shared node too.  The source names it in a cast, in a
    // compound literal and in an explicit template argument.
    switch (TREE_CODE(node)) {
        case CAST_EXPR:
        case STATIC_CAST_EXPR:
        case REINTERPRET_CAST_EXPR:
        case CONST_CAST_EXPR:
        case DYNAMIC_CAST_EXPR:
        case BIT_CAST_EXPR:
            check_named_type(TREE_TYPE(node), location);
            break;
        case CONSTRUCTOR:
            if (COMPOUND_LITERAL_P(node)) {
                check_named_type(TREE_TYPE(node), location);
            }
            break;
        case TEMPLATE_ID_EXPR:
            if (tree arguments = TREE_OPERAND(node, 1); arguments != NULL_TREE && TREE_CODE(arguments) == TREE_VEC) {
                for (int index = 0; index < TREE_VEC_LENGTH(arguments); ++index) {
                    if (tree argument = TREE_VEC_ELT(arguments, index); argument != NULL_TREE && TYPE_P(argument)) {
                        check_named_type(argument, location);
                    }
                }
            }
            break;
        default:
            break;
    }
    // A builtin that a call names counts at the location of the call: the
    // front end can give the address of the callee the location of the next
    // token.
    if (TREE_CODE(node) == CALL_EXPR) {
        tree called = cp_get_callee_fndecl_nofold(node);
        if (called != NULL_TREE && DECL_IS_UNDECLARED_BUILTIN(called) && fndecl_built_in_p(called)) {
            check_builtin_use(called, location);
        }
    }
    if (EXPR_P(node)) {
        tree callee = TREE_CODE(node) == CALL_EXPR ? CALL_EXPR_FN(node) : NULL_TREE;
        int arguments = callee != NULL_TREE ? call_expr_nargs(node) : -1;
        tree explicit_arguments = TREE_CODE(node) == TEMPLATE_ID_EXPR ? TREE_OPERAND(node, 1) : NULL_TREE;
        for (int index = 0; index < TREE_OPERAND_LENGTH(node); ++index) {
            if (tree operand = TREE_OPERAND(node, index)) {
                check_named(operand, location, operand == callee ? arguments : -1,
                            index == 0 ? explicit_arguments : NULL_TREE);
            }
        }
    } else if (TREE_CODE(node) == TREE_LIST) {
        if (TREE_VALUE(node) != NULL_TREE) {
            check_named(TREE_VALUE(node), location);
        }
    } else if (TREE_CODE(node) == CONSTRUCTOR) {
        vec<constructor_elt, va_gc>* elements = CONSTRUCTOR_ELTS(node);
        for (unsigned index = 0; index < vec_safe_length(elements); ++index) {
            if (tree value = (*elements)[index].value) {
                check_named(value, location);
            }
        }
    }
}

// The expression shapes of the rules of the proof routes and the refined
// parameters at one node.
void check_expression_rules(tree node, BodyWalk& walk) {
    if (TREE_CODE(node) == CAST_EXPR || TREE_CODE(node) == CONSTRUCTOR) {
        check_raw_count(node, EXPR_P(node) && EXPR_HAS_LOCATION(node) ? EXPR_LOCATION(node) : walk.last, walk);
    }
    switch (TREE_CODE(node)) {
        case NOP_EXPR:
        case CONVERT_EXPR:
        case FIX_TRUNC_EXPR:
        case NON_LVALUE_EXPR:
        case CAST_EXPR:
            check_enum_cast(node, EXPR_HAS_LOCATION(node) ? EXPR_LOCATION(node) : walk.last);
            break;
        default:
            if (!walk.is_pattern) {
                check_empty_braces(node, EXPR_P(node) && EXPR_HAS_LOCATION(node) ? EXPR_LOCATION(node) : walk.last);
            }
            break;
    }
    if (!walk.is_pattern) {
        check_downcast(node, walk.last, walk.casts);
    }
    switch (TREE_CODE(node)) {
        case NOP_EXPR:
        case CONVERT_EXPR:
        case VIEW_CONVERT_EXPR:
        case COND_EXPR:
        case POINTER_PLUS_EXPR:
            if (!walk.is_pattern && EXPR_HAS_LOCATION(node)) {
                check_cast(node, EXPR_LOCATION(node), false);
            } else if (!walk.is_pattern && (TREE_CODE(node) == NOP_EXPR || TREE_CODE(node) == CONVERT_EXPR)) {
                // A cast in the initializer of a variable or of a data
                // member counts at the place of that object.  The walk of a
                // block reads each initializer before the statements, so the
                // last place of the walk is not near the cast there.
                check_unlocated_cast(node,
                                     walk.casts.initialized != UNKNOWN_LOCATION ? walk.casts.initialized : walk.last);
            }
            break;
        case STATIC_CAST_EXPR:
            check_enum_cast(node, walk.last);
            check_cast(node, walk.last, true);
            break;
        case REINTERPRET_CAST_EXPR:
            check_cast(node, walk.last, true);
            break;
        case BIT_CAST_EXPR:
            if (tree proof = cast_target_proof(TREE_TYPE(node))) {
                record_route(Kind::route_pointer_cast, walk.last, qualified_name(TYPE_MAIN_DECL(proof)));
            }
            break;
        case CALL_EXPR:
        case AGGR_INIT_EXPR: {
            location_t location = EXPR_HAS_LOCATION(node) ? EXPR_LOCATION(node) : walk.last;
            check_call_routes(node, location);
            check_raw_size(node, location, walk);
            if (!walk.refined.empty()) {
                check_retest(node, location, walk);
            }
            break;
        }
        // The statement that initializes a local of a body that is no
        // template, which a call of a later size door can read (the raw
        // sizes).
        case INIT_EXPR:
            if (tree target = TREE_OPERAND(node, 0); is_const_variable(target) && DECL_FUNCTION_SCOPE_P(target)) {
                walk.local_initializers.emplace(target, TREE_OPERAND(node, 1));
            }
            break;
        default:
            break;
    }
}

// The object of a destructor registration that the front end makes for a
// variable with static or thread storage, or null.  Such a call is
// __cxa_atexit (DESTRUCTOR, &OBJECT, HANDLE) or __cxa_thread_atexit with the
// same arguments, and the front end declares the callee, so the callee is
// artificial.  The front end builds the address of the callee one time for
// the unit, and each registration takes the place of that first use, such as
// a guarded static of a header.  So a walk gives the nodes of the call the
// place of the object.  No plant pins the name __cxa_thread_atexit: the
// registration of a thread_local object of a library class gives no line of
// its own.
tree registered_object(tree call) {
    if (TREE_CODE(call) != CALL_EXPR || call_expr_nargs(call) != 3) {
        return NULL_TREE;
    }
    tree callee = get_callee_fndecl(call);
    if (callee == NULL_TREE || !DECL_ARTIFICIAL(callee) || DECL_NAME(callee) == NULL_TREE) {
        return NULL_TREE;
    }
    std::string name = identifier_text(DECL_NAME(callee));
    if (name != "__cxa_atexit" && name != "__cxa_thread_atexit") {
        return NULL_TREE;
    }
    tree object = CALL_EXPR_ARG(call, 1);
    STRIP_NOPS(object);
    if (TREE_CODE(object) != ADDR_EXPR) {
        return NULL_TREE;
    }
    object = TREE_OPERAND(object, 0);
    return VAR_P(object) ? object : NULL_TREE;
}

// Walks a part that the front end made to end an object: the cleanup of a scope
// or of a temporary, or the first part of a delete-expression.  The source spells
// no destructor call there (check_spelled_end).  The walk goes on from the place
// that it had before.
void walk_made_end(tree* expression, BodyWalk& walk) {
    bool const is_in_outer = std::exchange(walk.is_in_made_end, true);
    location_t const last = walk.last;
    walk_expression(expression, walk);
    walk.last = last;
    walk.is_in_made_end = is_in_outer;
}

tree visit_body_node(tree* node_pointer, int* walk_subtrees, void* data) {
    tree node = *node_pointer;
    BodyWalk& walk = *static_cast<BodyWalk*>(data);
    if (node == NULL_TREE) {
        return NULL_TREE;
    }
    if (tree object = !walk.is_place_pinned ? registered_object(node) : NULL_TREE; object != NULL_TREE) {
        walk.last = DECL_SOURCE_LOCATION(object);
        walk.is_place_pinned = true;
        for (int index = 0; index < call_expr_nargs(node); ++index) {
            walk_expression(&CALL_EXPR_ARG(node, index), walk);
        }
        walk.is_place_pinned = false;
        *walk_subtrees = 0;
        return NULL_TREE;
    }
    if (!walk.is_place_pinned && EXPR_P(node) && EXPR_HAS_LOCATION(node)) {
        walk.last = EXPR_LOCATION(node);
    }
    check_pointer_pair(node, walk.last, walk.unevaluated);
    if (EXPR_P(node) || TREE_CODE(node) == CONSTRUCTOR) {
        check_closure(TREE_TYPE(node));
    }
    // An expression of type long double: a literal with the suffix L, a cast
    // and each operation on such a value.  A constant has no location, so the
    // place is the last place of the walk.
    if ((EXPR_P(node) || CONSTANT_CLASS_P(node)) && is_long_double(TREE_TYPE(node))) {
        record(Kind::long_double, walk.last, "long double");
    }
    switch (TREE_CODE(node)) {
        // An unevaluated operand makes no object and calls nothing, but each
        // library name in it is a use of that name.  cp_walk_tree walks the
        // operand of a sizeof, an alignof, a noexcept, a type trait, a
        // requires-expression and a static_assert, so the walk continues.  A
        // sizeof of a type outside a template keeps the type only as the type
        // of its operand.
        case SIZEOF_EXPR:
            if (SIZEOF_EXPR_TYPE_P(node)) {
                check_named_type(TREE_TYPE(TREE_OPERAND(node, 0)), walk.last);
                *walk_subtrees = 0;
                return NULL_TREE;
            }
            break;
        // The operand of a decltype is an expression, and cp_walk_tree walks it.
        case DECLTYPE_TYPE:
            return NULL_TREE;
        // A reflection is the operand of a query of <meta>.  A query that the
        // front end folds also gives a reflection, of an entity that the
        // source does not spell, so the walk reads the query and not its
        // operand.
        case REFLECT_EXPR:
            *walk_subtrees = 0;
            return NULL_TREE;
        // The type of an implicit conversion is not a name in the source.
        case IMPLICIT_CONV_EXPR:
            check_named_operands(node, walk.last);
            check_owned_node(node, walk.last, walk.function);
            walk_expression(&TREE_OPERAND(node, 0), walk);
            *walk_subtrees = 0;
            return NULL_TREE;
        // A using-directive in a function body names its namespace.  The front
        // end also keeps a USING_STMT for each target of a using-declaration
        // that is no template, for the debug information, and check_using
        // reads the using-declaration itself.
        case USING_STMT:
            if (tree used = USING_STMT_NAMESPACE(node); used != NULL_TREE && TREE_CODE(used) == NAMESPACE_DECL) {
                note_project_reference(used, walk.last);
                record_namespace_name(used, std::string{}, walk.last);
            }
            *walk_subtrees = 0;
            return NULL_TREE;
        // A declaration is read where an expression names it as an operand.
        case FUNCTION_DECL:
        case VAR_DECL:
        case TEMPLATE_DECL:
        case OVERLOAD:
        case BASELINK:
            *walk_subtrees = 0;
            return NULL_TREE;
        default:
            break;
    }
    check_named_operands(node, walk.last);
    check_expression_rules(node, walk);
    check_owned_node(node, walk.last, walk.function);
    if (walk.grant == nullptr && !grant_units.empty() && EXPR_P(node)) {
        collect_macro_facts(node, walk.last);
    }
    switch (TREE_CODE(node)) {
        case DECL_EXPR:
            check_local_decl(DECL_EXPR_DECL(node), walk);
            // The front end walks the type of an artificial local.  The type
            // of a capture proxy is the type that the compiler makes for the
            // capture, such as std::tuple_element<I, R>::type& for a captured
            // binding of a Record, and the source spells no type there.
            if (is_capture_proxy(DECL_EXPR_DECL(node))) {
                *walk_subtrees = 0;
            } else if (!walk.is_pattern) {
                walk_initializers(node, walk, visit_body_node);
            }
            return NULL_TREE;
        case BIND_EXPR:
            for (tree variable = BIND_EXPR_VARS(node); variable != NULL_TREE; variable = DECL_CHAIN(variable)) {
                check_local_decl(variable, walk);
            }
            if (!walk.is_pattern) {
                walk_initializers(node, walk, visit_body_node);
            }
            return NULL_TREE;
        case INIT_EXPR:
            if (!walk.is_pattern) {
                walk_initializers(node, walk, visit_body_node);
            }
            return NULL_TREE;
        case LAMBDA_EXPR:
            check_lambda(node, walk);
            return NULL_TREE;
        case CALL_EXPR:
            check_spelled_end(node, walk);
            [[fallthrough]];
        case AGGR_INIT_EXPR:
            if (!walk.is_pattern && walk_call_without_immediate_defaults(node, walk)) {
                *walk_subtrees = 0;
            }
            return NULL_TREE;
        // A delete-expression outside a template: the first operand ends the
        // object, and the second one gives the storage back.
        case TRY_FINALLY_EXPR:
            walk_made_end(&TREE_OPERAND(node, 0), walk);
            walk_expression(&TREE_OPERAND(node, 1), walk);
            *walk_subtrees = 0;
            return NULL_TREE;
        // The walk visits each node one time, so it passes the cleanup after this.
        case CLEANUP_STMT:
            walk_made_end(&CLEANUP_EXPR(node), walk);
            return NULL_TREE;
        case NEW_EXPR:
        case VEC_NEW_EXPR:
            check_new_expression(node, walk.last);
            return NULL_TREE;
        case TARGET_EXPR:
            check_temporary(node);
            walk_made_end(&TARGET_EXPR_CLEANUP(node), walk);
            return NULL_TREE;
        case DELETE_EXPR:
        case VEC_DELETE_EXPR:
            record(Kind::raw_new_delete, walk.last, "delete");
            return NULL_TREE;
        // Only the keyword __builtin_bit_cast, the macro va_arg and an asm
        // statement make these trees.
        case BIT_CAST_EXPR:
            record(Kind::compiler_builtin, walk.last, "__builtin_bit_cast");
            return NULL_TREE;
        case VA_ARG_EXPR:
            record(Kind::compiler_builtin, walk.last, "__builtin_va_arg");
            return NULL_TREE;
        case ASM_EXPR:
            record(Kind::inline_asm, walk.last, "asm");
            return NULL_TREE;
        case SCOPE_REF:
            check_scope_use(node, walk.last);
            *walk_subtrees = 0;
            return NULL_TREE;
        default:
            break;
    }
    if (TYPE_P(node)) {
        check_named_type(node, walk.last);
        *walk_subtrees = 0;
    }
    return NULL_TREE;
}

void walk_expression(tree* expression, BodyWalk& walk) {
    if (expression != nullptr && *expression != NULL_TREE) {
        check_named(*expression, walk.last);
        cp_walk_tree(expression, visit_body_node, &walk, walk.visited);
    }
}

// One walk of a body or an initializer, with its own set of visited nodes.
// The code of a grant file also gives its facts (the grants).
void walk_root_of(tree* root, location_t location, bool is_pattern, tree function,
                  std::vector<RefinedParameter> refined, const GrantRow* grant) {
    hash_set<tree> visited;
    BodyWalk walk;
    walk.last = location;
    walk.is_pattern = is_pattern;
    walk.visited = &visited;
    walk.function = function;
    walk.refined = std::move(refined);
    walk.grant = grant;
    walk_expression(root, walk);
    if (grant != nullptr) {
        collect_facts(root, location, grant_units[grant].facts);
    }
}

// The function that the front end makes for the dynamic initializers of the
// variables of a namespace, of the static data members and of each
// thread_local.  Its body holds each initializer with the location that the
// source gives it.  The test compares the names that GCC gives the two
// functions.  The plant plant-static-registration of the rule quarantine pins
// the two names, and the name __cxa_atexit of registered_object: a change of
// one of them in GCC moves a line of the plant.
bool is_static_initializer(tree function) {
    tree name = DECL_NAME(function);
    if (!DECL_ARTIFICIAL(function) || name == NULL_TREE) {
        return false;
    }
    std::string text = identifier_text(name);
    return text.rfind("__static_initialization_and_destruction_", 0) == 0 || text == "__tls_init";
}

void on_pre_genericize(void* gcc_data, void*) {
    tree function = static_cast<tree>(gcc_data);
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL) {
        return;
    }
    check_defaulted_operator(function);
    if (is_in_instantiation(function)) {
        check_instantiation(function);
        check_instance_enum_casts(function);
        return;
    }
    walk_body(function, false);
}

// ── The end of a unit (the grants) ──────────────────────────────────────

// The declaration that the qualified name QUALIFIED names, through each
// namespace, or null.
tree lookup_qualified(const std::string& qualified) {
    tree scope = global_namespace;
    std::size_t start = 0;
    while (true) {
        std::size_t end = qualified.find("::", start);
        std::string part = qualified.substr(start, end == std::string::npos ? std::string::npos : end - start);
        tree found = lookup_qualified_name(scope, get_identifier(part.c_str()), LOOK_want::NORMAL, false);
        if (found == NULL_TREE || found == error_mark_node) {
            return NULL_TREE;
        }
        if (end == std::string::npos) {
            return found;
        }
        if (TREE_CODE(found) != NAMESPACE_DECL) {
            return NULL_TREE;
        }
        scope = found;
        start = end + 2;
    }
}

// The enumerators of ENUMERATION that TYPE names: each constant of a
// template argument, through each template argument.  Complexity: O(nodes
// of the type tree).
void collect_granted(tree type, tree enumeration, std::unordered_map<std::string, bool>& granted, int depth) {
    if (type == NULL_TREE || depth > kTypeDepth || !TYPE_P(type)) {
        return;
    }
    tree main_type = TYPE_MAIN_VARIANT(type);
    if (!CLASS_TYPE_P(main_type) || CLASSTYPE_TEMPLATE_INFO(main_type) == NULL_TREE) {
        return;
    }
    tree arguments = INNERMOST_TEMPLATE_ARGS(CLASSTYPE_TI_ARGS(main_type));
    std::vector<tree> pending;
    for (int index = 0; arguments != NULL_TREE && index < TREE_VEC_LENGTH(arguments); ++index) {
        pending.push_back(TREE_VEC_ELT(arguments, index));
    }
    for (std::size_t index = 0; index < pending.size(); ++index) {
        tree argument = pending[index];
        if (argument == NULL_TREE) {
            continue;
        }
        if (ARGUMENT_PACK_P(argument)) {
            tree packed = ARGUMENT_PACK_ARGS(argument);
            for (int item = 0; item < TREE_VEC_LENGTH(packed); ++item) {
                pending.push_back(TREE_VEC_ELT(packed, item));
            }
        } else if (TYPE_P(argument)) {
            collect_granted(argument, enumeration, granted, depth + 1);
        } else if (TREE_CODE(argument) == INTEGER_CST && TYPE_MAIN_VARIANT(TREE_TYPE(argument)) == enumeration) {
            for (tree value = TYPE_VALUES(enumeration); value != NULL_TREE; value = TREE_CHAIN(value)) {
                tree constant = TREE_VALUE(value);
                tree initial = TREE_CODE(constant) == CONST_DECL ? DECL_INITIAL(constant) : constant;
                if (initial != NULL_TREE && tree_int_cst_equal(initial, argument)) {
                    granted[IDENTIFIER_POINTER(TREE_PURPOSE(value))] = true;
                }
            }
        }
    }
}

// True when TYPE is a grant key: a specialization of the class template
// GrantKey of the namespace fixy (fixy/os/GrantKey.h).
bool is_grant_key_type(tree type) {
    if (type == NULL_TREE || !CLASS_TYPE_P(type) || CLASSTYPE_TEMPLATE_INFO(TYPE_MAIN_VARIANT(type)) == NULL_TREE) {
        return false;
    }
    tree key_template = CLASSTYPE_TI_TEMPLATE(TYPE_MAIN_VARIANT(type));
    tree scope = CP_DECL_CONTEXT(key_template);
    return DECL_NAME(key_template) != NULL_TREE
        && std::strcmp(IDENTIFIER_POINTER(DECL_NAME(key_template)), "GrantKey") == 0
        && TREE_CODE(scope) == NAMESPACE_DECL && DECL_NAME(scope) != NULL_TREE
        && std::strcmp(IDENTIFIER_POINTER(DECL_NAME(scope)), "fixy") == 0 && CP_DECL_CONTEXT(scope) == global_namespace;
}

// Calls VISIT with the system call of each grant key among the types of the
// parameters of FUNCTION, an enumerator of ENUMERATION.  A key whose call a
// template parameter gives names no enumerator.  Complexity: O(parameters).
template <class Visit>
void for_each_key_call(tree function, tree enumeration, Visit&& visit) {
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL) {
        return;
    }
    for (tree parameter = TYPE_ARG_TYPES(TREE_TYPE(function)); parameter != NULL_TREE && parameter != void_list_node;
         parameter = TREE_CHAIN(parameter)) {
        tree type = non_reference(TREE_VALUE(parameter));
        if (!is_grant_key_type(type)) {
            continue;
        }
        std::unordered_map<std::string, bool> named;
        collect_granted(type, enumeration, named, 0);
        for (const auto& [name, unused] : named) {
            visit(name);
        }
    }
}

// The comparison of one grant row in a unit that read its grant file.
void finish_grant(const GrantRow& row, GrantUnit& unit) {
    const FileEntry* file = nullptr;
    for (const auto& [real, entry] : state.entries) {
        if (entry.grant == &row) {
            file = &entry;
        }
    }
    if (file == nullptr) {
        return;
    }
    Place head;
    head.file_class = file->file_class;
    head.file = file;
    head.line = 1;
    head.column = 1;
    tree alias = lookup_qualified(row.alias);
    tree enumeration_decl = lookup_qualified(row.enumeration);
    tree enumeration = enumeration_decl != NULL_TREE && TREE_CODE(enumeration_decl) == TYPE_DECL
                         ? TYPE_MAIN_VARIANT(TREE_TYPE(enumeration_decl))
                         : NULL_TREE;
    if (alias == NULL_TREE || TREE_CODE(alias) != TYPE_DECL || enumeration == NULL_TREE
        || TREE_CODE(enumeration) != ENUMERAL_TYPE) {
        add_finding(Kind::grant_unread, nullptr, head,
                    alias == NULL_TREE ? "no alias " + row.alias : "no enumeration " + row.enumeration);
        return;
    }
    Place alias_place = place_of(DECL_SOURCE_LOCATION(alias), Scope::quarantine);
    if (alias_place.file != file) {
        alias_place = head;
    }
    std::unordered_map<std::string, bool> catalog;
    std::unordered_map<long long, std::string> numbers;
    for (tree value = TYPE_VALUES(enumeration); value != NULL_TREE; value = TREE_CHAIN(value)) {
        std::string name = IDENTIFIER_POINTER(TREE_PURPOSE(value));
        catalog[name] = true;
        long long number = 0;
        if (macro_number("SYS_" + name, 0, number)) {
            numbers[number] = name;
        }
    }
    std::unordered_map<std::string, bool> granted;
    collect_granted(DECL_ORIGINAL_TYPE(alias) != NULL_TREE ? DECL_ORIGINAL_TYPE(alias) : TREE_TYPE(alias), enumeration,
                    granted, 0);
    // The system calls that the code issues, with the place of the first
    // site, in the order of the sites.
    std::vector<std::pair<std::string, location_t>> issued;
    std::unordered_map<std::string, bool> is_issued;
    auto issue = [&](const std::string& name, location_t location) {
        if (!is_issued[name]) {
            is_issued[name] = true;
            issued.emplace_back(name, location);
        }
    };
    // The system call of a call of syscall() or of the primitive, or "" for a
    // number that no macro SYS_NAME has and for an argument that names no
    // enumerator.
    auto call_name = [&](const SyscallCall& call) -> std::string {
        if (!call.enumerator.empty()) {
            return call.enumerator;
        }
        auto named = call.has_number ? numbers.find(call.number) : numbers.end();
        return named != numbers.end() ? named->second : std::string{};
    };
    // The calls of the code of the grant file itself: a function of the C
    // library, syscall() and the primitive.
    for (const NamedFunction& named : unit.facts.named) {
        if (named.is_library && catalog.count(named.name) != 0) {
            issue(named.name, named.location);
        }
    }
    for (const SyscallCall& call : unit.facts.syscalls) {
        std::string name = call_name(call);
        if (catalog.count(name) != 0) {
            issue(name, call.location);
        }
    }
    // Each call of a function of a door file from the grant file issues the
    // system call of each grant key among the types of its parameters.
    for (const auto& [door, location] : unit.facts.doors) {
        for_each_key_call(door, enumeration, [&](const std::string& name) { issue(name, location); });
    }
    if (granted.empty() || issued.empty()) {
        add_finding(Kind::grant_unread, nullptr, alias_place, granted.empty() ? "no grant" : "no call");
        return;
    }
    for (const auto& [name, location] : issued) {
        if (granted.count(name) == 0) {
            Place place = place_of(location, Scope::quarantine);
            add_finding(Kind::grant_not_granted, nullptr, place.file != nullptr ? place : alias_place, name);
        }
    }
    std::vector<std::string> sorted_grants;
    for (const auto& [name, unused] : granted) {
        sorted_grants.push_back(name);
    }
    std::sort(sorted_grants.begin(), sorted_grants.end());
    for (const std::string& name : sorted_grants) {
        if (is_issued.count(name) == 0) {
            add_finding(Kind::grant_not_issued, nullptr, alias_place, name);
        }
    }
    add_finding(Kind::grant_compared, nullptr, alias_place,
                std::to_string(issued.size()) + " issued, " + std::to_string(granted.size()) + " granted");
}

// ── The declarations and the types of the family (the proof routes) ─────

// PLUGIN_FINISH_TYPE gives each class that the source defines, also a local
// one, an anonymous one, the pattern of a template and an explicit or partial
// specialization, and no implicit instantiation.  Each union definition is a
// route.  The bases and the member aliases of a class can hold an allocator.
// A class of include/ can befriend a class template, and a class template can
// have a parameter that is no type.  A class that states synchronized{} can
// befriend a function.
void on_finish_route_type(void* gcc_data, void*) {
    tree type = static_cast<tree>(gcc_data);
    if (type == NULL_TREE || type == error_mark_node || !CLASS_TYPE_P(type)) {
        return;
    }
    tree decl = TYPE_MAIN_DECL(type);
    location_t location = decl != NULL_TREE ? DECL_SOURCE_LOCATION(decl) : input_location;
    if (TREE_CODE(type) == UNION_TYPE) {
        tree name = decl != NULL_TREE ? DECL_NAME(decl) : NULL_TREE;
        bool is_named = name != NULL_TREE && TREE_CODE(name) == IDENTIFIER_NODE && !IDENTIFIER_ANON_P(name);
        record_route(Kind::route_union, location, is_named ? IDENTIFIER_POINTER(name) : "<anonymous>");
        return;
    }
    if (tree binfo = TYPE_BINFO(type)) {
        for (unsigned index = 0; index < BINFO_N_BASE_BINFOS(binfo); ++index) {
            check_allocator_type(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)), location);
        }
    }
    for (tree member = TYPE_FIELDS(type); member != NULL_TREE; member = DECL_CHAIN(member)) {
        if (TREE_CODE(member) == TYPE_DECL && !DECL_ARTIFICIAL(member) && DECL_ORIGINAL_TYPE(member) != NULL_TREE) {
            check_allocator_type(DECL_ORIGINAL_TYPE(member), DECL_SOURCE_LOCATION(member));
        }
    }
    note_route_templates(type, location);
    check_class_specialization(type);
    check_synchronized_friends(type, location);
}

// PLUGIN_FINISH_DECL gives each declaration that cp_finish_decl finishes: a
// variable, a data member and a declaration of a function.  cp_finish_decl
// returns before the hook for an alias declaration, and check_route_alias
// reads an alias from the walk of the declarations.  The allocator route of
// its type, and an explicit specialization of a function template or a
// variable template.  A type that holds no class template instance costs two
// tests.
void on_finish_route_decl(void* gcc_data, void*) {
    tree decl = static_cast<tree>(gcc_data);
    if (decl == NULL_TREE || decl == error_mark_node || !DECL_P(decl) || DECL_ARTIFICIAL(decl)) {
        return;
    }
    switch (TREE_CODE(decl)) {
        case VAR_DECL:
        case FIELD_DECL:
            check_allocator_type(TREE_TYPE(decl), DECL_SOURCE_LOCATION(decl));
            break;
        case FUNCTION_DECL:
            check_allocator_signature(TREE_TYPE(decl), DECL_SOURCE_LOCATION(decl));
            break;
        default:
            break;
    }
    check_decl_specialization(decl);
}

// PLUGIN_FINISH_PARSE_FUNCTION gives each function definition: an explicit
// specialization of a function template.
void on_finish_route_function(void* gcc_data, void*) {
    tree function = static_cast<tree>(gcc_data);
    if (function != NULL_TREE && TREE_CODE(function) == FUNCTION_DECL) {
        check_decl_specialization(function);
    }
}

void on_route_collection(void*, void*) {
    caches.proof_class.clear();
    caches.held_proof.clear();
    caches.allocator_proof.clear();
    caches.held_proof_open.clear();
    caches.held_proof_low = kNoOpenRead;
}

// The key of an explicit instantiation: the instantiated class, or the
// instantiated function or variable with its scope and each of its template
// arguments (library.cpp, the text of a key).
std::string instantiation_key(tree entity) {
    return TYPE_P(entity) ? type_text(TYPE_MAIN_VARIANT(entity)) : declaration_text(entity);
}

// PLUGIN_EXPLICIT_INSTANTIATION gives each explicit instantiation directive
// that the parser reads, with the place of its first token: the route
// explicit-instantiation.
void on_explicit_instantiation(void* gcc_data, void*) {
    const auto* data = static_cast<const plugin_explicit_instantiation_data*>(gcc_data);
    if (data == nullptr || data->entity == NULL_TREE || data->entity == error_mark_node) {
        return;
    }
    record_route(Kind::route_explicit_instantiation, data->location, instantiation_key(data->entity));
}

// PLUGIN_SIZEOF_OR_ALIGNOF gives each sizeof and alignof that the parser
// reads, before GCC folds it.  The plugin keeps the place of each sizeof of a
// type that holds a proof type, for check_raw_allocation.  The operand is a
// type, or an expression with a type.  A sizeof that the parser reads one
// more time, when it parses tentatively, adds one more place of the same
// tokens, and a call has one finding.  Complexity: the cached type walk of
// held_proof_of for each sizeof.
void on_sizeof_or_alignof(void* gcc_data, void*) {
    const auto* data = static_cast<const plugin_sizeof_or_alignof_data*>(gcc_data);
    if (data == nullptr || data->code != SIZEOF_EXPR || data->operand == NULL_TREE
        || data->operand == error_mark_node) {
        return;
    }
    tree operand = data->operand;
    tree type = TYPE_P(operand) ? operand : TREE_TYPE(tree_strip_any_location_wrapper(operand));
    if (type == NULL_TREE || !TYPE_P(type)) {
        return;
    }
    if (tree proof = held_proof_of(type, 0)) {
        proof_sizes.push_back(ProofSize{data->location, qualified_name(TYPE_MAIN_DECL(proof))});
    }
}

}  // namespace

// An alias of a namespace or of a class that the walk of the declarations
// reads (check_alias in declaration.cpp): the allocator route of the type
// that it names.  The census keeps one finding for the member alias that
// PLUGIN_FINISH_TYPE also reads.
void check_route_alias(tree decl) {
    if (decl != NULL_TREE && TREE_CODE(decl) == TYPE_DECL && !DECL_ARTIFICIAL(decl)) {
        check_allocator_type(DECL_ORIGINAL_TYPE(decl), DECL_SOURCE_LOCATION(decl));
    }
}

// One walk of a body or an initializer, with its own set of visited nodes.
void walk_root(tree* root, location_t location, bool is_pattern) {
    walk_root_of(root, location, is_pattern, NULL_TREE, {}, grant_row_at(location));
}

// The signature, and the body when IS_PATTERN or when the plugin reads it
// from PLUGIN_PRE_GENERICIZE.  The body of a static initializer has places in
// each file, so it gets no location gate.
void walk_body(tree function, bool is_pattern) {
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL || state.walked.count(function) != 0) {
        return;
    }
    state.walked.insert(function);
    if (is_static_initializer(function)) {
        if (DECL_SAVED_TREE(function) != NULL_TREE) {
            walk_root(&DECL_SAVED_TREE(function), DECL_SOURCE_LOCATION(function), false);
        }
        return;
    }
    location_t location = DECL_SOURCE_LOCATION(function);
    Place place = place_of(location, Scope::quarantine);
    if (!is_worth_a_walk_at(place, location)) {
        return;
    }
    if (DECL_ARTIFICIAL(function) && !LAMBDA_FUNCTION_P(function)) {
        return;
    }
    check_allocator_signature(TREE_TYPE(function), location);
    check_signature(function, is_pattern);
    if (is_pattern) {
        walk_constraints(function);
    }
    if (DECL_LANG_SPECIFIC(function) != nullptr && DECL_DEFAULTED_FN(function)) {
        return;
    }
    tree body = DECL_SAVED_TREE(function);
    if (body != NULL_TREE) {
        const GrantRow* grant = place.file != nullptr ? place.file->grant : nullptr;
        if (grant != nullptr) {
            grant_units[grant].is_seen = true;
        }
        walk_root_of(&body, location, is_pattern, function, refined_parameters_of(function), grant);
    }
}

// The comparison of each grant row whose grant file the unit read (the
// grants), and the specializations of the templates that the proof routes
// noted.  Complexity: O(specializations of the noted templates).
void finish_expression_rules() {
    for (const GrantRow& row : state.table.grants) {
        auto unit = grant_units.find(&row);
        if (unit != grant_units.end() && unit->second.is_seen) {
            finish_grant(row, unit->second);
        }
    }
    for (tree befriended : route_templates.befriended) {
        read_friend_specializations(befriended);
    }
    for (tree template_decl : route_templates.value_parameters) {
        read_value_specializations(template_decl);
    }
}

// Registers the walk of each function body and the hooks of the proof routes.
void register_expressions(const char* plugin_name) {
    names.refinement = get_identifier("Refinement");
    names.decide = get_identifier("decide");
    names.syscall = get_identifier("syscall");
    names.quantity = get_identifier("Quantity");
    for (const CiteRow& cite : state.table.cites) {
        for (const std::string& procedure : cite.procedures) {
            names.cited.insert(get_identifier(procedure.c_str()));
        }
    }
    names.bit_cast = get_identifier("bit_cast");
    names.allocator = get_identifier("allocator");
    names.allocator_traits = get_identifier("allocator_traits");
    names.polymorphic_allocator = get_identifier("polymorphic_allocator");
    names.foundation = get_identifier("foundation");
    names.fixy = get_identifier("fixy");
    names.static_cast_keyword = get_identifier("static_cast");
    names.reinterpret_cast_keyword = get_identifier("reinterpret_cast");
    for (const char* allocator : {"malloc", "calloc", "realloc", "aligned_alloc"}) {
        names.allocators.insert(get_identifier(allocator));
    }
    for (const SizeDoorRow& row : state.table.size_doors) {
        std::size_t last = row.function.rfind("::");
        names.size_door_last_names.insert(
            get_identifier(last == std::string::npos ? row.function.c_str() : row.function.c_str() + last + 2));
    }
    for (const std::string& primitive : state.table.primitives) {
        std::size_t last = primitive.rfind("::");
        names.primitive_last_names.insert(
            get_identifier(last == std::string::npos ? primitive.c_str() : primitive.c_str() + last + 2));
    }
    register_callback(plugin_name, PLUGIN_PRE_GENERICIZE, on_pre_genericize, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_TYPE, on_finish_route_type, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_DECL, on_finish_route_decl, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_PARSE_FUNCTION, on_finish_route_function, nullptr);
    register_callback(plugin_name, PLUGIN_GGC_START, on_route_collection, nullptr);
    register_callback(plugin_name, PLUGIN_EXPLICIT_INSTANTIATION, on_explicit_instantiation, nullptr);
    register_callback(plugin_name, PLUGIN_SIZEOF_OR_ALIGNOF, on_sizeof_or_alignof, nullptr);
    register_callback(plugin_name, PLUGIN_FOLDED_INITIALIZER, on_folded_enum_cast, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_DECL, on_finish_enum_decl, nullptr);
    register_callback(plugin_name, PLUGIN_INCLUDE_FILE, on_enter_grant_file, nullptr);
}

}  // namespace crucible_plugin

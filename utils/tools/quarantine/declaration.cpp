// The family declaration property: the walk of the declarations.  The type of
// each variable, data member, parameter and return type, each base, alias and
// default template argument, each foreign symbol and each allocation function
// gets its finding where the code declares it.  One walk of every namespace
// reads the declarations at the end of the parse (the hooks of the unit of
// plugin.cpp), and the types that an instantiation deduces get their finding
// at PLUGIN_PRE_GENERICIZE.
//
// Family
//     The rules of the family read one property of a declaration, and each
//     rule is one predicate of this file.  Their kinds are in plugin.h (the
//     rules and the kinds), and the module utils/assay/guard/engines/plugin/
//     RULE.py of each rule judges its findings against utils/ledgers/RULE.txt.
//
// Scope
//     A rule of the family reads a declaration of a quarantined file in each
//     unit that includes the file.  It reads a declaration of a base file only
//     in one unit: the unit that compiles the file, or the unit whose argument
//     sentinel names the file.  test/layer gives each header of the base one
//     such unit, so each base header costs one walk in each build.  The place
//     of a finding is the expansion point of the declaration
//     (property_place), so a declaration that a macro writes counts in the
//     file that expands the macro.  The rules escape-doors and witness-roster
//     hold the base, and they read only a declaration of a base file
//     (base_place).  The module of a rule keeps the findings in the scope
//     of its row of utils/registry.txt.
//
// Walk
//     DeclarationWalk reads each namespace at the end of the parse, for the
//     reader of the quarantine rule, the reader of the family (FamilyReader)
//     and the contract rule (contract.cpp): each class, the pattern of each
//     template and each explicit specialization.  In a namespace that a
//     library file opens, such as std, the family reads only the
//     declarations of the files under the root and the specializations of
//     each class template.  At that point the body of a function that is not
//     a template is GENERIC, so PLUGIN_PRE_GENERICIZE keeps the facts of each
//     body that a rule reads, by DECL_UID.  A template pattern keeps its
//     body.
//
// Entity of an object
//     The rule quarantine counts the same finding line from two objects one
//     time (the findings of utils/assay/guard/engines/plugin/quarantine.py),
//     and `guard list` prints the entity of each finding.  GCC prints a type with
//     the template arguments and the parameter names of the first
//     specialization that the unit made with the same arguments.  One
//     declaration of a header then gave std::span<unsigned char> in one unit
//     and std::span<unsigned char, 18446744073709551615> in a different unit.
//     A pattern and its instantiation also print one declaration in two
//     forms.  Because of this, the entity of an object finding holds no
//     printed type:
//         std-object, c-library-object   the library class with no template
//                                        argument, such as std::span
//         raw-pointer-object,
//         raw-function-pointer,
//         c-array-object                 the name of the declaration
//         raw-new-delete                 the operator (expression.cpp)
//     One declaration then gives one finding line in each unit.
//     record_library_object and record_raw_object give each such entity.
//
// Rule mint (misc/GUIDE.md section XXI)
//     A mint is a function whose name starts with mint_ and does not end with
//     an underscore, which is not deleted.  A function that only a friend
//     declaration declares is no mint: its definition is the mint.  Each mint
//     gets one record line of the kind mint, and one finding for each axis
//     that it does not meet.  The entity of a record is the entity of the mint
//     and then its facts:
//
//       ENTITY | name=NAME static=0|1 shape=ctx|token|member template=0|1
//                nodiscard=0|1 constexpr=0|1 noexcept=0|1 constrained=0|1
//                gated=0|1 projection=0|1 defined=0|1 class=NAME|-
//                owner=CLASS|-
//
//     defined is 1 when the unit holds the body of the mint.  A declaration in
//     one header and the definition in a different header give two records,
//     and the module of the rule keeps the record with the body.  class is
//     the name of the class of a member with no namespace, and owner is its
//     qualified name.  The owner is the last fact, because the name of a class
//     can hold a space.  Each alias and each typedef of a class with a member
//     mint, also of a specialization of a class template, in a file of
//     include/, gets one record of the kind mint-alias:
//
//       ALIAS | alias=NAME owner=CLASS
//
//     A fixture can name a member mint through such an alias.  The inventory
//     of the mints and the module of the rule count the fixtures of the mints
//     of include/ only, so an alias of a different file gets no record.  The
//     axes:
//       nodiscard     the attribute [[nodiscard]] on a declaration
//       noexcept      a noexcept specification that is not noexcept(false)
//       constraint    a mint that is a template has a constraint: a concept
//                     on a template parameter, or a requires-clause
//       context fit   a mint that takes a context first has a constraint
//                     that names that context.  The concept IsCtx on the
//                     parameter is its shape, and no gate
//     The facts constexpr and projection are no axis.  constexpr is 1 for
//     constexpr or consteval, and projection is 1 when the body is a borrow
//     projection: one return that calls mint_view with this.  A mint that
//     allocates or reads runtime state has no constexpr, and
//     -Winvalid-constexpr refuses an incorrect constexpr (section XXI).
//     The shape of a mint is member for a member function that is not static,
//     ctx when its first parameter is a reference to a const context (a
//     template parameter that the constraints of the mint require to satisfy
//     IsCtx, directly or through the definition of a concept), and token
//     otherwise.  The entity of each line is the qualified name of the mint
//     with the types of its parameters (function_signature).
//
// Rule permission-storage (misc/GUIDE.md section IX)
//     A data member whose type names the class template Permission, also
//     through a template argument, with no [[no_unique_address]], and each
//     static data member whose type names it.  A pointer or a reference member
//     holds no token, and it is none.  The entity is the qualified name of
//     the member.
//
// Rule escape-doors (misc/GUIDE.md section XVI)
//     A public function of a base file that returns a reference or a raw
//     pointer is a door.  A return of decltype(auto), of a dependent decltype
//     or of a member type of a template that names a reference or a pointer
//     can be one, and it is a door too.  An operator other than a conversion
//     is an accessor.  So is a getter with a name of kAccessors whose return
//     statements each give a part of the object that it reads: its own object,
//     or for a function with no object a parameter that is a reference to a
//     class (is_part_getter).  A getter with such a name and no body in the
//     unit is a door.  A mint is a door of its own rule.  A hatch of kHatches is the kind hatch, and each other door is
//     the kind bare-door.  A deleted function, a friend with no body, a
//     private or protected member, and a function that is no member and
//     whose name ends with an underscore are no door.  A public member whose
//     name ends with an underscore is a door.  The entity is the
//     function_signature of the door.
//
// Surface
//     A caller names each member of the surface of a class through the
//     class: its public members, the public members of each public base at
//     each depth, and the targets of each public using-declaration.  A class
//     guards its storage when it is no aggregate, or when it declares a
//     public member function that hands out a raw reference or pointer to
//     something other than the class itself or a public subobject of it.  A
//     function gives a public subobject when each of its return statements
//     names one: a chain of casts to the class or a base and of member
//     accesses of public data members, from *this.  The body of a template
//     gives that fact at the walk, and each other body before cp_genericize.
//     An aggregate with no other such function is a named record, and its
//     parts are its interface.  For each class of a base file:
//       public-member    a public data member on the surface of a class that
//                        guards its storage.  A caller takes its address, and
//                        no door names it.  A data member of a public
//                        anonymous member counts
//       bare-door, hatch a door of a public base outside the base files, and a
//                        door that a public using-declaration gives when its
//                        target is not a public function of a base file.  The
//                        rule reads each other door at its own declaration
//       unread-surface   a public base, or the scope of a public
//                        using-declaration, whose members the rule cannot
//                        read, such as a template parameter, and a public
//                        base of a class kSurfaceDepth links away
//     A dependent base or scope is read through the pattern of its template
//     and of each specialization of it (member_classes).  The entity of a
//     member of the class itself is its qualified name.  The entity of a
//     member that a base or a using-declaration gives is CLASS via ENTITY,
//     at the class or at the using-declaration.  The entity of an unread base
//     is CLASS : TYPE, and of an unread using-declaration CLASS using NAME.
//
// Rule stub-discipline (misc/GUIDE.md section XVIII)
//     An honesty marker is a constexpr bool with the value false whose name
//     ends with _implemented, _attached or _ready.  A stub deprecation is the
//     attribute deprecated with a reason that starts with CRUCIBLE_STUB:.  A
//     file with a marker and no deprecation gets one finding at its first
//     marker, and a file with a deprecation and no marker gets one finding at
//     its first deprecation.  The walk reads each declaration of a file, so
//     the pair holds in the file.
//
// Rule process-wide-state (misc/GUIDE.md section XV)
//     An object is a variable with static or thread storage duration that
//     can change: not constexpr, not const and no reference, and a definition.
//     A constexpr or const variable whose type holds a mutable data member, in
//     a member or a base at each depth, can change through that member, so it
//     is an object too.  The macro CRUCIBLE_PROCESS_WIDE gives the attribute
//     quarantine::process_wide, which this plugin registers.  The marker is on
//     the variable, or on the function that holds the object as a static
//     local.  An object with no marker is the kind unmarked-static.  A marked
//     object of a template is marker-in-template, one in an anonymous
//     namespace is marker-internal-linkage (GCC refuses each other marked
//     declaration with internal linkage through -Wattributes), and one whose
//     variable or function is not inline is marker-not-inline.  A marked
//     declaration that holds no object is marker-without-object.  The rule
//     reads the files of include/, src/ and vessel/, whose code goes into the
//     libraries (kLibraryDirectories).
//     A test or a bench program holds one copy of each of its objects.  The
//     walk reads each variable at namespace scope and each static data
//     member, also of a template.  The static
//     locals of a function are in the blocks of its body, and
//     PLUGIN_FINISH_PARSE_FUNCTION reads them, for a template too.  The entity
//     is the qualified name of the variable, and FUNCTION()::NAME for a static
//     local.  The function of a static local of a lambda is the function that
//     holds the lambda: it gives the entity, and its marker covers the static
//     local.
//
// Thread-bound statics (the rule process-wide-state)
//     A class that states thread_bound{} of foundation/Transfer.h belongs to
//     one owner thread, and only the doors of foundation/Transfer.h move a
//     value between threads.  Each thread reaches an object with static
//     storage duration, so such an object moves a value to another thread
//     with no door, as a parked session handle in a global does.  So a
//     variable with static storage duration whose type holds such a class is
//     the kind thread-bound-static, as Rust asks Sync of a static: a variable
//     at namespace scope, a static data member and a static local, also a
//     const one and a reference.  A type holds the class when it is the
//     class, or through a reference to it, an element of an array, a base, a
//     data member, a type argument that a class owns (by_arguments), or the
//     first type argument of a class that states payload_cell{}, refers{},
//     refers_unique{} or refers_deep{}, at each depth.  The type arguments
//     count as rules 5, 6 and 8 of foundation/Transfer.h count them: each type
//     argument of a specialization that states none of these marks, and of a
//     class outside the base that states by_arguments, because such a class
//     can keep a value of each argument in its bytes, unless the class states
//     sendable{} or not_sendable{}, which state its move.  not_sendable{}
//     states that the class does not move, not that a static of it is safe:
//     a class that states it and keeps its type argument in raw bytes with
//     no statement of an owner hides a bound object from the line.  Outside
//     the base such storage is a finding of the rule quarantine.  A pointer
//     holds nothing, so the walk does not read its target.  A thread_local
//     object belongs to one thread, so it can hold such a class.  The rule
//     reads each file of the family (the scope), so a test can hold no such
//     global either.  A variable of a type that depends on a template
//     parameter is read in no instance.
//
//     A class that states no_static_storage{} counts as one that states
//     thread_bound{} here, and the rule is the only reader of that mark.  Each
//     thread can hold an object of such a class, as a source of a context, so the
//     class is no proof of one thread.  A body that captures nothing reaches a
//     static object, and the door that reads the captures of the body does not
//     see it.
//
// Loan-key statics (the rule process-wide-state)
//     A loan key of foundation/core/Frame.h opens the frames of the keyed
//     owners of its brand one at a time, because the gate of each keyed door
//     refuses a body that reaches a key of the brand.  The gate reads what the
//     body captures.  A body with no capture reaches each object of static or
//     thread storage duration, so such an object that reaches a key or a keyed
//     owner would let a body open a second frame of an owner.  So a variable
//     with static or thread storage duration whose type reaches a class with
//     the annotation loan_key_mark{} through a path that is not const is the
//     kind loan-key-static: a variable at namespace scope, a static data member
//     and a static local, also a thread_local one.  The walk of the
//     thread-bound statics reads the parts, and this walk goes on through a
//     reference and a pointer too, because a reference to a holder reaches the
//     keys of the holder.  A const part ends the path: a const key moves into
//     no door, and a const owner lends no writer.  The const of a pointer and
//     of a borrow of the base, a class that states refers, refers_unique or
//     refers_deep of foundation/Transfer.h such as a Ref, is shallow: a const
//     Ref still writes its target.  So the path goes on through such a part
//     to its target, which keeps its own const.  A const object also writes
//     each mutable data member, and the target of each pointer and reference
//     member of a class outside the base, so the path goes on through them
//     in a const part too (reaches_through_const).  A class of the base keeps
//     its storage behind its own pointers, and a const part does not follow
//     them.
//
// Owner statics (the rule process-wide-state)
//     An owner of the base with an end is a class of the namespace foundation
//     or fixy whose end runs code: it frees its storage, ends its elements or
//     releases a resource.  A body with no capture reaches each object of
//     static or thread storage duration, so a function that the body calls can
//     end or replace such an owner while a frame of the owner lends it.  So a
//     variable with static or thread storage duration whose type reaches such
//     an owner through a path that is not const is the kind loan-key-static
//     too, in a file outside the base.  The walk is the walk of the keys, so
//     a const part reaches such an owner only through a part that a const
//     object still writes.  A holder of elements with no end, such as a
//     FixedArray of int, frees nothing when the code replaces it, so it is no
//     such owner.
//     An object that the marker CRUCIBLE_PROCESS_WIDE states in a file of the
//     libraries is no line: the marker claims that no function that a body can
//     call ends or replaces its owner while a frame lends it
//     (include/foundation/Platform.h).  The base holds its own process-wide
//     owners, and only the run-time order of foundation/core/Owner.h guards
//     them.  A static of an instance of a template outside the base, which the
//     walk of the pattern cannot read, comes at PLUGIN_FINISH_DECL
//     (check_instance_static), for the keys and for the owners.
//
// Statics of a linear sum (the rule must-consume)
//     The same walk of the statics gives each such variable to the rule
//     must-consume, which refuses one whose type is or holds a linear sum
//     (check_static_linear_sum, the sum holders of linear.cpp).
//
// Statics of a linear value (the rule must-consume)
//     The same walk gives each such variable to the kind static-linear of the
//     rule must-consume, which refuses one whose type is or holds a linear
//     value and holds no sum, such as a token, a session handle or a holder
//     of one (check_static_linear_value, the sum holders of linear.cpp).
//
// Rule lifetime-twin (misc/GUIDE.md section XVI)
//     The macro CRUCIBLE_LIFETIMEBOUND gives the attribute
//     quarantine::lifetimebound, which this plugin registers on a parameter.
//     Its handler notes the place of each marked parameter, and a marker on
//     each other declaration is an error.  A parameter at index I of a
//     function F with N parameters needs a deleted overload of F, in the
//     scope of F and in the file of the parameter, that takes N parameters or
//     ends with a pack, and that takes at index I an rvalue reference to the
//     type of the parameter, or to a template parameter.  A pack takes each
//     index from its own index on, as Rest&&... does.  A definition keeps
//     the attributes of an earlier declaration of its parameters, so only the
//     noted places count.  A parameter that an earlier declaration marks makes
//     no claim, as in a definition of a source file that spells the mark of its
//     header (the kind mark-mismatch): the claim and its deleted twin stay at
//     the earlier declaration.  A declaration that is no template gives its
//     parameters at PLUGIN_FINISH_DECL.  The definition of a template gives
//     the parameters of an earlier declaration at PLUGIN_START_PARSE_FUNCTION,
//     before GCC merges the two.  A definition gives its own parameters at
//     PLUGIN_FINISH_PARSE_FUNCTION, and the walk gives the parameters of the
//     pattern of each template.  The entity is the function_signature of F
//     and the number of the parameter.  A marked parameter by value, as a View,
//     copies its argument, and a temporary argument names a live object, so
//     it needs no twin.
//
// Marks of the declarations (the rule lifetime-twin, the kind mark-mismatch)
//     A caller with no body of a function reads the marks of the declaration
//     that it sees (the verified mark of live.cpp).  So a definition of a
//     function that is no template spells the marks of its earlier
//     declaration.  The end of each declaration keeps its spelled marks by the
//     DECL_UID of the function: PLUGIN_FINISH_DECL, and PLUGIN_FINISH_TYPE for
//     each member function of a class.  The end of the parse of the definition
//     compares them, and each parameter that differs is a finding.
//
// Borrowed parameters (the rule lifetime-twin, the kind missing-mark)
//     A temporary binds a parameter by a const reference, and it ends with the
//     full expression of the call.  A result that borrows such a parameter
//     then names an ended object.  The walk of the returns of escape.cpp
//     gives each parameter by a const reference that an origin of a return
//     names: the borrow comes from a door of the base, as list.view() does.
//     Such a parameter needs the mark CRUCIBLE_LIFETIMEBOUND, and then the
//     kind missing-twin asks for the deleted twin that refuses a temporary.
//     An overload of the function that takes an rvalue at the same index
//     takes the temporary already, as the deleted twin of to() and the
//     rvalue get of a Record do, so such a parameter needs no mark.  The
//     overloads are the overload set of the scope of the function, and the
//     friends of the class of a hidden friend.  The rule reads an instance
//     of a template too, because the borrow of a deduced result shows only
//     there.  A claim keeps one place, the place of the parameter in its
//     pattern, and the entity is the qualified name of the function and the
//     number of the parameter.
//     A deduced T& of a template, as the parameter of to(T&), binds no
//     temporary that is not const, so its const instance is no claim.  The
//     rule does not read a closure, whose call operator has no overload set,
//     a borrow that a function of the tree outside the base makes, or a
//     parameter by an rvalue reference.
//     A function pointer has no parameter that can carry a mark, and a closure
//     has none that the rule asks for.  So a call through one of them borrows
//     each argument that its result can name, and a function that gives its
//     parameter to such a call and returns the result needs the mark.  The units
//     unknown_callees of the plant plant-borrows and of the control
//     control-borrows-guarded pin these forms.
//     A View and a Ref with a lifetime parameter, as a borrow of Rust has,
//     would tie the result to the argument in the type, and the type check
//     would refuse a temporary.  C++ has no such parameter, so this kind
//     holds the fact until a type of the base can.
//
// Rule witness-roster (misc/GUIDE.md section XXI)
//     A class of a base file with a door shape attests to a fact that it
//     cannot see, and a witness row of the rule table names it.  A class with
//     a door shape and no witness row is the kind unrostered-witness.  A
//     strong shape makes a door:
//       - the class befriends a function whose name starts with mint_
//       - the name of the class ends with _key or Key, as a passkey does
//       - the first parameter of a constructor has a passkey type, which is
//         not the class: lowercase letters and underscores that end with
//         _key, or letters and underscores that end with Key
//       - a static member function returns Result<CLASS, ...> or
//         expected<CLASS, ...>, also as a template argument of its return type
//     A weak shape makes a door only with a closed constructor: a private or
//     protected constructor that the code declares, which is no copy, no move
//     and not deleted.  The weak shapes:
//       - the class befriends a named function that is no operator and no
//         swap
//       - the class befriends a type with a different name.  A template that
//         befriends its other specializations befriends its own name
//     The name of a type is the name that the code spells, through a pointer,
//     a reference and an alias.  A union is no door.  The walk of the family
//     reads each class, and PLUGIN_FINISH_TYPE gives each local class.  The
//     entity is the full name of the class with no template arguments, and
//     the function of a local class is no part of it.  A class in a
//     preprocessor arm that no build selects gives no finding (decision 5 of
//     misc/01_10_2026_quarantine.md).
//
// Rule padded-list (misc/GUIDE.md section XV, "Compile time", rule 7)
//     With -ftrivial-auto-var-init=zero, GCC writes one store for each
//     padding hole of each element of a fixed list in an automatic object,
//     with no loop.  A fixed list is an array of a class or a union, or such
//     an array that a specialization of a class template or a class with no
//     name holds, at each depth.  The array of std::array is one.  The count
//     of a list of lists is the product of the counts.  The value bits of a
//     type are the bit ranges of its scalar members, its named bit-fields, its
//     bases and its pointer to the virtual table.  The other bits are padding.
//     A floating-point type holds the bits of its precision, and the 80-bit
//     long double of x86-64 then has padding.  A complex type holds the value
//     bits of its two parts, each at its place.  A std::nullptr_t holds no
//     value bit, because its value is its type and no read takes its bytes.
//     __builtin_clear_padding of GCC agrees.  A union holds the union of the
//     bit ranges of its members.  When the members have more than kMostRanges
//     ranges, the union holds the value bits of its largest member, and the
//     rule then fails closed.  The rule reads the type of each alias,
//     variable and data member, and the return type and each parameter that a
//     function takes by value, in code that no template holds.  It reads the
//     files of the base: include/foundation/, include/fixy/, src/foundation/
//     and src/fixy/ (kPaddedListDirectories).  Each list template of the base
//     refuses a longer list in its body (PaddedListFits of
//     foundation/core/Scalar.h), and outside the base the rule quarantine
//     refuses a C array and a list of std.  So the rule reads the C arrays and
//     the lists of std of the base, which no C++ form reaches.  The argument
//     padded-list-limit gives the threshold: the error threshold of the row
//     padded-list of utils/registry.txt.  For each element type that has a
//     padding bit, the longest list in the declared type is a line of the
//     kind padded-alias, padded-member, padded-return or padded-parameter,
//     when it has more elements than the threshold.  A list of fewer or the
//     same number of elements gives no line, and in the mode error no error.
//     The module of the rule keeps one finding for each declaration and
//     element type, and the longest list then decides it.  The entity is
//     DECLARATION: ELEMENT, and then " | count=N holes=H": the element count
//     and the padding bits of one element.  DECLARATION is the qualified name
//     of an alias, a variable or a member, the function_signature of a
//     function, and for a parameter the function_signature and
//     " parameter I", the index from 1.  The rule reads a list only in a type
//     that the unit completes.  An alias of a specialization that the unit
//     only names, and a function that the unit only declares, give no line,
//     because GCC does not instantiate the class.  A unit with no object of
//     the list writes no store for it (decision 5 of
//     misc/01_10_2026_quarantine.md).
//     A base file gives its line only in its sentinel unit (the scope).

#include "plugin.h"

namespace crucible_plugin {

namespace {

// The finding of the declaration DECL, whose type is a raw pointer, a member
// pointer or a C array.  Its entity is the name of the declaration (the entity
// of an object).
void record_raw_object(Kind kind, tree decl) { record(kind, DECL_SOURCE_LOCATION(decl), simple_name(decl)); }

// The raw pointer, the pointer to a member and the C array that TYPE, the
// declared type of DECL in ROLE, holds at its outer level, and a long double
// through each of them, in a quarantined file.  A return type counts as each other declared type.  A reference to a
// C array refers to a C array object, also as a parameter or a return type.
// A parameter of an array type is a pointer, so the rule of the pointer finds
// it.  An allocation function returns a pointer by the rules of the language,
// and its declaration is a finding of the kind raw-new-delete.
void record_raw_type(tree type, tree decl, Role role) {
    if (role == Role::return_value && DECL_IS_OPERATOR_NEW_P(decl)) {
        return;
    }
    if (TREE_CODE(type) == POINTER_TYPE) {
        record_raw_object(
            FUNC_OR_METHOD_TYPE_P(TREE_TYPE(type)) ? Kind::raw_function_pointer : Kind::raw_pointer_object, decl);
    } else if (TYPE_PTRMEM_P(type)) {
        record_raw_object(Kind::raw_function_pointer, decl);
    }
    tree target = TREE_CODE(type) == REFERENCE_TYPE ? TREE_TYPE(type) : type;
    if (target != NULL_TREE && TREE_CODE(target) == ARRAY_TYPE && (role != Role::parameter || target != type)) {
        record_raw_object(Kind::c_array_object, decl);
    }
    if (holds_long_double(type)) {
        record_raw_object(Kind::long_double, decl);
    }
}

// The finding of a declaration at LOCATION whose type holds REFUSED, a
// library class that no admit row admits.  Its entity is the class with no
// template argument (the entity of an object).  LANGUAGE is null in a
// quarantined file.  In a file of language_of, LANGUAGE names that file.
void record_library_object(tree refused, location_t location, const FileEntry* language) {
    Kind kind = library_of(TYPE_MAIN_DECL(refused)) == Library::c_library ? Kind::c_library_object : Kind::std_object;
    if (kind == Kind::c_library_object && is_door_admitted(location, TYPE_MAIN_DECL(refused))) {
        return;
    }
    record_declared(kind, location, qualified_name(refused), language);
}

// The type that an instantiation deduces for a declaration whose template
// spells a placeholder, such as `auto held = make(value);` with a dependent
// initializer.  The code holds an object of that type, as it holds one that a
// placeholder declares outside a template.  The entity is the entity of the
// declaration in the pattern (the entity of an object).  Each instantiation
// and the pattern then give one finding.  The walk of a quarantined file only
// calls it.
void check_deduced_object(tree decl, Role role) {
    tree type = role == Role::return_value ? TREE_TYPE(TREE_TYPE(decl)) : TREE_TYPE(decl);
    if (type == NULL_TREE || type == error_mark_node || type_uses_auto(type) != NULL_TREE) {
        return;
    }
    location_t location = DECL_SOURCE_LOCATION(decl);
    record_raw_type(type, decl, role);
    LibraryClasses classes = library_class_in(type, 0, Use::other);
    if (classes.refused != NULL_TREE && !classes.is_refused_name) {
        record_library_object(classes.refused, location, nullptr);
    }
    record_pending_class(classes, location);
}

bool has_lang_template_info(tree decl) {
    return DECL_LANG_SPECIFIC(decl) != nullptr && DECL_TEMPLATE_INFO(decl) != NULL_TREE;
}

// A declaration of an allocation function in a quarantined file, such as a
// replacement of the global operator new.  Each new-expression of the program
// can then call it, so it is a raw-new-delete.  A deleted allocation function
// allocates nothing.
void check_allocation_function(tree decl) {
    if (TREE_CODE(decl) != FUNCTION_DECL || DECL_ARTIFICIAL(decl)
        || !(DECL_IS_OPERATOR_NEW_P(decl) || DECL_IS_OPERATOR_DELETE_P(decl))
        || (DECL_LANG_SPECIFIC(decl) != nullptr && DECL_DELETED_FN(decl))) {
        return;
    }
    record(Kind::raw_new_delete, DECL_SOURCE_LOCATION(decl),
           std::string("declaration of ") + (DECL_IS_OPERATOR_NEW_P(decl) ? "operator new" : "operator delete"));
}

// DECL, a function definition or any declaration, when it defines a function
// or a variable of C language linkage.  PLUGIN_FINISH_DECL also sees a
// function that the code only declares, so a function counts only from
// PLUGIN_FINISH_PARSE_FUNCTION, which IS_FUNCTION_DEFINITION marks.
void note_c_definition(tree decl, bool is_function_definition) {
    if (decl == NULL_TREE) {
        return;
    }
    bool is_definition =
        is_function_definition ? TREE_CODE(decl) == FUNCTION_DECL : VAR_P(decl) && !DECL_EXTERNAL(decl);
    if (is_definition && has_c_linkage(decl)) {
        state.defined_c_symbols.insert(DECL_UID(decl));
    }
}

// The definition DECL of a static data member outside its class, in a walked
// file, when the class is in a file that no walk reads in this unit.  The walk
// of a class reads its members only where it reads the class, so the type of
// this definition gets its finding here, in each unit that compiles the
// definition.  The definition moves the location of the member to itself.  An
// instantiation gets no finding, because a template parameter gives its type.
void check_member_definition(tree decl) {
    if (decl == NULL_TREE || !VAR_P(decl) || !DECL_CLASS_SCOPE_P(decl) || DECL_EXTERNAL(decl)
        || is_in_instantiation(decl)) {
        return;
    }
    tree class_decl = TYPE_MAIN_DECL(DECL_CONTEXT(decl));
    if (class_decl == NULL_TREE || is_worth_a_walk(DECL_SOURCE_LOCATION(class_decl))
        || !is_walked_file(place_of(DECL_SOURCE_LOCATION(decl), Scope::quarantine))) {
        return;
    }
    check_object(decl, Role::variable);
}

// Each definition of a function or a variable of C language linkage, for the
// foreign symbols, and each definition of a static data member outside its
// class.  PLUGIN_FINISH_DECL sees each variable definition, and
// PLUGIN_FINISH_PARSE_FUNCTION sees each function definition.
void on_finish_variable(void* gcc_data, void*) {
    tree decl = static_cast<tree>(gcc_data);
    note_c_definition(decl, false);
    check_member_definition(decl);
}

void on_finish_function(void* gcc_data, void*) { note_c_definition(static_cast<tree>(gcc_data), true); }

void walk_initializer(tree decl, bool is_pattern) {
    tree initial = DECL_INITIAL(decl);
    if (initial == NULL_TREE || initial == error_mark_node || !is_worth_a_walk(DECL_SOURCE_LOCATION(decl))) {
        return;
    }
    walk_root(&DECL_INITIAL(decl), DECL_SOURCE_LOCATION(decl), is_pattern);
}

void check_member_function(tree function, bool is_pattern) {
    if (DECL_ARTIFICIAL(function) && !LAMBDA_FUNCTION_P(function)) {
        return;
    }
    if (is_pattern) {
        walk_body(function, true);
    } else if (is_worth_a_walk(DECL_SOURCE_LOCATION(function))) {
        check_signature(function, false);
    }
}

// A default template argument is spelled where the template is declared.
void check_template_defaults(tree template_decl) {
    tree levels = DECL_TEMPLATE_PARMS(template_decl);
    if (levels == NULL_TREE) {
        return;
    }
    tree parameters = INNERMOST_TEMPLATE_PARMS(levels);
    if (parameters == NULL_TREE || TREE_CODE(parameters) != TREE_VEC) {
        return;
    }
    for (int index = 0; index < TREE_VEC_LENGTH(parameters); ++index) {
        tree parameter = TREE_VEC_ELT(parameters, index);
        if (parameter == NULL_TREE || parameter == error_mark_node || TREE_PURPOSE(parameter) == NULL_TREE
            || TREE_VALUE(parameter) == NULL_TREE || !DECL_P(TREE_VALUE(parameter))) {
            continue;
        }
        tree default_argument = TREE_PURPOSE(parameter);
        location_t location = DECL_SOURCE_LOCATION(TREE_VALUE(parameter));
        const FileEntry* language = language_file_of(location);
        if (TYPE_P(default_argument)) {
            note_walked_type(default_argument, location, false);
        } else if (TREE_CODE(default_argument) == TEMPLATE_DECL) {
            note_walked_decl(default_argument, location);
        }
        LibraryClasses classes = library_class_in_argument(default_argument, 0, language);
        if (classes.refused != NULL_TREE) {
            if (is_standard_class(classes.refused)) {
                record_declared(Kind::std_entity, location, qualified_name(classes.refused), language);
            }
        } else if (tree named =
                       TYPE_P(default_argument) ? library_type_name_in(default_argument, 0, language) : NULL_TREE) {
            record_standard_use(named, location, qualified_name(named), Use::other, NULL_TREE, language);
        }
        record_pending_class(classes, location);
        // The default of a non-type parameter is an expression, such as
        // &std::strlen, and the walk of a body reads it.
        if (!TYPE_P(default_argument) && TREE_CODE(default_argument) != TEMPLATE_DECL
            && is_walked_file(place_of(location, Scope::quarantine))) {
            walk_root(&TREE_PURPOSE(parameter), location, true);
        }
    }
}

// ── The reader of the quarantine rule ───────────────────────────────────

// The reader of the quarantine rule reads the declared types, the
// initializers, the bodies of the templates and the foreign symbols of the
// declarations that the walk of the declarations meets (DeclarationWalk).

// A namespace alias that names a namespace of the standard library.
void read_namespace_alias(tree decl) {
    tree target = ORIGINAL_NAMESPACE(decl);
    if (target != NULL_TREE && top_namespace(target) == std_node) {
        record(Kind::std_entity, DECL_SOURCE_LOCATION(decl), qualified_name(target));
    }
}

// The template TEMPLATE_DECL whose result RESULT is no class: its default
// template arguments and its constraints, and the body of a function, the
// type and the initializer of a variable, the aliased type of an alias
// template, or the definition of a concept.  walk_body reads the constraints
// of a function.  The definition of a concept is a constraint, an
// unevaluated operand.
void read_template(tree template_decl, tree result) {
    check_template_defaults(template_decl);
    switch (TREE_CODE(result)) {
        case TYPE_DECL:
            walk_constraints(result);
            check_alias(result);
            break;
        case FUNCTION_DECL:
            walk_body(result, true);
            break;
        case VAR_DECL:
            walk_constraints(result);
            check_object(result, Role::variable);
            walk_initializer(result, true);
            break;
        case CONCEPT_DECL:
            walk_root(&DECL_INITIAL(result), DECL_SOURCE_LOCATION(result), true);
            break;
        default:
            break;
    }
}

// The head of the class template TEMPLATE_DECL, before the walk reads its
// pattern RESULT: its default template arguments and its constraints.
void read_class_template(tree template_decl, tree result) {
    check_template_defaults(template_decl);
    walk_constraints(result);
}

// A function of a namespace or of a class.  IS_PATTERN is true in the pattern
// of a template.
void read_function(tree function, bool is_pattern) {
    check_member_function(function, is_pattern);
    check_foreign_declaration(function);
    check_allocation_function(function);
}

// A variable of a namespace or a static data member.
void read_variable(tree decl, bool is_pattern) {
    check_object(decl, Role::variable);
    check_foreign_declaration(decl);
    walk_initializer(decl, is_pattern);
}

// A data member that is no anonymous member.
void read_field(tree decl, bool is_pattern) {
    check_object(decl, Role::member);
    walk_initializer(decl, is_pattern);
}

// Each base of the class MAIN_TYPE, at the location of the class.
void read_bases(tree main_type, location_t class_location) {
    const FileEntry* language = language_file_of(class_location);
    tree binfo = TYPE_BINFO(main_type);
    for (unsigned index = 0; binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        tree base = BINFO_TYPE(BINFO_BASE_BINFO(binfo, index));
        note_walked_type(base, class_location, false);
        LibraryClasses classes = library_class_in(base, 0, Use::other, language);
        if (is_standard_class(classes.refused)) {
            record_declared(Kind::std_entity, class_location, qualified_name(classes.refused), language);
        }
        record_pending_class(classes, class_location);
    }
}

// The list of the declarations of the class template pattern MAIN_TYPE: the
// body of each friend function that the class template defines, which is no
// member, and the condition of each static_assert, an unevaluated operand.
void read_class_list(tree main_type) {
    for (tree entry = CLASSTYPE_DECL_LIST(main_type); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
        tree befriended = TREE_VALUE(entry);
        if (befriended != NULL_TREE && TREE_CODE(befriended) == STATIC_ASSERT) {
            walk_root(&STATIC_ASSERT_CONDITION(befriended), STATIC_ASSERT_SOURCE_LOCATION(befriended), true);
            continue;
        }
        if (TREE_PURPOSE(entry) != NULL_TREE || befriended == NULL_TREE) {
            continue;
        }
        if (TREE_CODE(befriended) == TEMPLATE_DECL) {
            befriended = DECL_TEMPLATE_RESULT(befriended);
        }
        if (befriended != NULL_TREE && TREE_CODE(befriended) == FUNCTION_DECL) {
            walk_body(befriended, true);
        }
    }
}

// ── The types that an instantiation deduces ─────────────────────────────

tree find_placeholder_local(tree* node_pointer, int*, void* data) {
    tree node = *node_pointer;
    if (TREE_CODE(node) == DECL_EXPR && VAR_P(DECL_EXPR_DECL(node))
        && type_uses_auto(TREE_TYPE(DECL_EXPR_DECL(node))) != NULL_TREE) {
        static_cast<std::unordered_set<location_t>*>(data)->insert(DECL_SOURCE_LOCATION(DECL_EXPR_DECL(node)));
    }
    return NULL_TREE;
}

// The locations of the local variables of the function pattern PATTERN whose
// declared type uses a placeholder.  A pattern keeps the placeholder when the
// initializer is dependent, and an instantiation gives its local the location
// of the local of the pattern.  The answer is kept for each pattern.
// Complexity: O(nodes of the body of the pattern), one time for each pattern.
std::unordered_set<location_t>& placeholder_locals_of(tree pattern) {
    auto cached = state.placeholder_locals.find(pattern);
    if (cached != state.placeholder_locals.end()) {
        return cached->second;
    }
    std::unordered_set<location_t>& locals = state.placeholder_locals[pattern];
    if (tree body = DECL_SAVED_TREE(pattern)) {
        cp_walk_tree_without_duplicates(&body, find_placeholder_local, &locals);
    }
    return locals;
}

tree check_deduced_local(tree* node_pointer, int*, void* data) {
    tree node = *node_pointer;
    tree decl = TREE_CODE(node) == DECL_EXPR ? DECL_EXPR_DECL(node) : NULL_TREE;
    const auto& placeholders = *static_cast<const std::unordered_set<location_t>*>(data);
    if (decl != NULL_TREE && VAR_P(decl) && placeholders.count(DECL_SOURCE_LOCATION(decl)) != 0
        && !(DECL_DECOMPOSITION_P(decl) && !DECL_DECOMP_IS_BASE(decl))) {
        check_deduced_object(decl, Role::variable);
    }
    return NULL_TREE;
}

// The test of a function or a variable on the chain of the scopes of a
// declaration (is_held_by_instance).
enum class InstanceTest : std::uint8_t {
    // DECL_TEMPLOID_INSTANTIATION of a function: an instance, and also each
    // function whose template information names a template, such as a
    // pattern, a member of a class template and a friend that a class
    // template defines.
    temploid_function,
    // DECL_TEMPLATE_INSTANTIATION of a function or a variable: an implicit
    // or an explicit instance only.
    instance,
};

// True when DECL, or a function or a class that holds it, comes from a
// template instantiation: a class of an implicit or an explicit
// instantiation, or a function or a variable that TEST names.  The walk goes
// up the scopes to the first namespace.  Complexity: O(depth of the scopes),
// at most kTypeDepth.
bool is_held_by_instance(tree decl, InstanceTest test) {
    tree current = decl;
    for (int depth = 0; current != NULL_TREE && current != global_namespace && depth < kTypeDepth; ++depth) {
        if (TREE_CODE(current) == NAMESPACE_DECL) {
            return false;
        }
        if (TYPE_P(current)) {
            tree main_type = TYPE_MAIN_VARIANT(current);
            if (CLASS_TYPE_P(main_type) && CLASSTYPE_TEMPLATE_INSTANTIATION(main_type)) {
                return true;
            }
            current = CP_TYPE_CONTEXT(main_type);
            continue;
        }
        if (!DECL_P(current)) {
            return false;
        }
        bool const has_information = DECL_LANG_SPECIFIC(current) != nullptr;
        bool const is_instance =
            test == InstanceTest::temploid_function
                ? TREE_CODE(current) == FUNCTION_DECL && has_information && DECL_TEMPLOID_INSTANTIATION(current)
                : VAR_OR_FUNCTION_DECL_P(current) && has_information && DECL_TEMPLATE_INSTANTIATION(current);
        if (is_instance) {
            return true;
        }
        current = CP_DECL_CONTEXT(current);
    }
    return false;
}

}  // namespace

// The expression of a decltype that TYPE spells at its outer level, through
// pointers, references and arrays, as a template keeps it.  The expression
// is an unevaluated operand, and the walk reads its names as a pattern.
void walk_decltype(tree type, location_t location) {
    for (int depth = 0; type != NULL_TREE && depth < kTypeDepth; ++depth) {
        if (TREE_CODE(type) != POINTER_TYPE && TREE_CODE(type) != REFERENCE_TYPE && TREE_CODE(type) != ARRAY_TYPE) {
            break;
        }
        type = TREE_TYPE(type);
    }
    if (type != NULL_TREE && TREE_CODE(type) == DECLTYPE_TYPE) {
        walk_root(&DECLTYPE_TYPE_EXPR(type), location, true);
    }
}

// The type of a declaration.  In a quarantined file, each rule of the type
// applies.  In a file of language_of, only the rule of the library types
// applies: the base holds the raw pointers and the arrays of its families.
void check_object(tree decl, Role role) {
    tree type = role == Role::return_value ? TREE_TYPE(TREE_TYPE(decl)) : TREE_TYPE(decl);
    if (type == NULL_TREE || type == error_mark_node) {
        return;
    }
    location_t location = DECL_SOURCE_LOCATION(decl);
    const FileEntry* language = language_file_of(location);
    if (language == nullptr && !is_quarantined(location)) {
        return;
    }
    note_walked_type(type, location, true);
    walk_decltype(type, location);
    if (language == nullptr) {
        record_raw_type(type, decl, role);
    }
    Use use = role == Role::parameter ? Use::parameter : Use::other;
    LibraryClasses classes = library_class_in(type, 0, use, language);
    if (tree found = classes.refused) {
        // A class of a function type is a name: std-entity for a class of the
        // standard library, and nothing for a struct of the C library, whose
        // objects get their findings where the code declares them.
        if (!classes.is_refused_name) {
            record_library_object(found, location, language);
        } else if (is_standard_class(found)) {
            record_declared(Kind::std_entity, location, qualified_name(found), language);
        }
    } else if (tree named = library_type_name_in(type, 0, language)) {
        record_standard_use(named, location, qualified_name(named), use, NULL_TREE, language);
    }
    record_pending_class(classes, location);
}

void check_alias(tree decl) {
    check_route_alias(decl);
    tree aliased = DECL_ORIGINAL_TYPE(decl);
    location_t location = DECL_SOURCE_LOCATION(decl);
    const FileEntry* language = language_file_of(location);
    if (aliased == NULL_TREE || (language == nullptr && !is_quarantined(location))) {
        return;
    }
    walk_decltype(aliased, location);
    record_named_entities(aliased, location, language);
}

// True when DECL, or a function or class that holds it, comes from a template
// instantiation, or is a function whose template information names a
// template (InstanceTest::temploid_function).
bool is_in_instantiation(tree decl) { return is_held_by_instance(decl, InstanceTest::temploid_function); }

// The declaration DECL of a foreign symbol in a quarantined file: an asm
// label, the attribute weakref, or C language linkage with no definition in
// the unit.  The walk of declarations runs after the last definition of the
// unit.  A variable in a register that an asm label names is inline-asm.
void check_foreign_declaration(tree decl) {
    location_t location = DECL_SOURCE_LOCATION(decl);
    if (!is_quarantined(location)) {
        return;
    }
    if (VAR_P(decl) && DECL_HARD_REGISTER(decl)) {
        record(Kind::inline_asm, location, "asm register " + simple_name(decl));
        return;
    }
    std::string binding = foreign_binding_of(decl);
    if (binding.empty() && has_c_linkage(decl) && state.defined_c_symbols.count(DECL_UID(decl)) == 0) {
        binding = "C linkage";
    }
    if (!binding.empty()) {
        record(Kind::foreign_symbol, location, qualified_name(decl) + " (" + binding + ")");
    }
}

// The return type, each parameter and each default argument of FUNCTION.  A
// default argument that a walked file spells is a use there, also when no
// call uses it (is_walked_file).  A call copies a default with its own place,
// so the place of a finding stays the same.  IS_PATTERN is true for a template
// pattern.
void check_signature(tree function, bool is_pattern) {
    if (!DECL_CONSTRUCTOR_P(function) && !DECL_DESTRUCTOR_P(function)) {
        check_object(function, Role::return_value);
    }
    for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE; parameter = DECL_CHAIN(parameter)) {
        if (!DECL_ARTIFICIAL(parameter)) {
            check_object(parameter, Role::parameter);
        }
    }
    location_t location = DECL_SOURCE_LOCATION(function);
    if (!is_walked_file(place_of(location, Scope::quarantine))) {
        return;
    }
    for (tree type = TYPE_ARG_TYPES(TREE_TYPE(function)); type != NULL_TREE; type = TREE_CHAIN(type)) {
        if (TREE_PURPOSE(type) != NULL_TREE && TREE_CODE(TREE_PURPOSE(type)) != DEFERRED_PARSE) {
            walk_root(&TREE_PURPOSE(type), location, is_pattern);
        }
    }
}

// The constraints of the templated entity DECL: the requires-clause of its
// template head, with each constraint of a template parameter, and its
// trailing requires-clause.  A constraint is an unevaluated operand, and the
// walk reads its names as a pattern.
void walk_constraints(tree decl) {
    tree info = get_constraints(decl);
    if (info == NULL_TREE || TREE_CODE(info) != CONSTRAINT_INFO) {
        return;
    }
    walk_root(&CI_TEMPLATE_REQS(info), DECL_SOURCE_LOCATION(decl), true);
    walk_root(&CI_DECLARATOR_REQS(info), DECL_SOURCE_LOCATION(decl), true);
}

// The instantiation FUNCTION of a template of a quarantined file: its return
// type and each local variable whose declaration in the template spells a
// placeholder get the type that the instantiation deduces.  The walk of the
// pattern reads each other part, so the rest of the instantiation stays
// unread: a type that a template parameter gives is spelled where the code
// names the template.
void check_instantiation(tree function) {
    if (DECL_LANG_SPECIFIC(function) == nullptr || DECL_TEMPLATE_INFO(function) == NULL_TREE
        || TREE_CODE(DECL_TI_TEMPLATE(function)) != TEMPLATE_DECL || !is_quarantined(DECL_SOURCE_LOCATION(function))) {
        return;
    }
    tree template_decl = template_for_substitution(function);
    tree pattern = template_decl != NULL_TREE && TREE_CODE(template_decl) == TEMPLATE_DECL
                     ? DECL_TEMPLATE_RESULT(template_decl)
                     : NULL_TREE;
    if (pattern == NULL_TREE || TREE_CODE(pattern) != FUNCTION_DECL) {
        return;
    }
    if (!DECL_CONSTRUCTOR_P(function) && !DECL_DESTRUCTOR_P(function)
        && type_uses_auto(TREE_TYPE(TREE_TYPE(pattern))) != NULL_TREE) {
        check_deduced_object(function, Role::return_value);
    }
    std::unordered_set<location_t>& placeholders = placeholder_locals_of(pattern);
    if (!placeholders.empty() && DECL_SAVED_TREE(function) != NULL_TREE) {
        tree body = DECL_SAVED_TREE(function);
        cp_walk_tree_without_duplicates(&body, check_deduced_local, &placeholders);
    }
}

// The qualified name of FUNCTION with the types of its parameters and its
// qualifiers, such as fixy::Holder::mint_view(const Carrier&) const.  type_text
// prints each template argument, also a default one, and it names each
// template parameter by its depth and its position, such as T0_1 (library.cpp,
// the text of a key).  So each unit gives one text for one function.
// Complexity: O(parameters).
std::string function_signature(tree function) {
    std::string text = qualified_name(function) + '(';
    bool is_first = true;
    tree types = FUNCTION_FIRST_USER_PARMTYPE(function);
    for (; types != NULL_TREE && types != void_list_node; types = TREE_CHAIN(types)) {
        if (!is_first) {
            text += ", ";
        }
        text += type_text(TREE_VALUE(types));
        is_first = false;
    }
    if (types == NULL_TREE && !is_first) {
        text += ", ...";
    }
    text += ')';
    tree type = TREE_TYPE(function);
    if (TREE_CODE(type) == METHOD_TYPE) {
        int qualifiers = type_memfn_quals(type);
        if ((qualifiers & TYPE_QUAL_CONST) != 0) {
            text += " const";
        }
        if ((qualifiers & TYPE_QUAL_VOLATILE) != 0) {
            text += " volatile";
        }
    }
    if (FUNCTION_REF_QUALIFIED(type)) {
        text += FUNCTION_RVALUE_QUALIFIED(type) ? " &&" : " &";
    }
    return text;
}

namespace {

// ── The family: the scope and the place ─────────────────────────────────

// True when the family reads FILE in this unit (the scope).
bool is_property_file(const FileEntry* file) {
    return file != nullptr && (file->file_class == FileClass::quarantined || file->is_sentinel);
}

// The place of the declaration at LOCATION (the scope), or an empty place
// when the family does not read its file in this unit.  The place is the
// expansion point, and its spelling stays LOCATION.
Place property_place(location_t location) {
    Place place = expansion_place(location);
    if (!is_property_file(place.file)) {
        return Place{};
    }
    place.spelling = location;
    return place;
}

// A finding of a rule of the family at PLACE, when the family reads its file.
void record_property(Kind kind, const Place& place, const std::string& entity) {
    if (place.file != nullptr) {
        add_finding(kind, nullptr, place, entity);
    }
}

// The place of a declaration of a base file at LOCATION, or an empty place
// (the scope): the rules escape-doors and witness-roster hold the base.
Place base_place(location_t location) {
    Place place = property_place(location);
    return place.file_class == FileClass::base ? place : Place{};
}

// The place at LOCATION when the family reads its file and one of DIRECTORIES
// holds the file, or an empty place.
template <std::size_t Count>
Place place_under(location_t location, const char* const (&directories)[Count]) {
    Place place = property_place(location);
    if (place.file == nullptr) {
        return place;
    }
    for (const char* directory : directories) {
        if (place.file->relative.compare(0, std::strlen(directory), directory) == 0) {
            return place;
        }
    }
    return Place{};
}

// ── The facts of a body ─────────────────────────────────────────────────

// The name of the function that the callee of a call names, in GENERIC or in
// a template pattern, or an empty text.
std::string callee_name(tree callee) {
    for (int depth = 0; callee != NULL_TREE && depth < kTypeDepth; ++depth) {
        switch (TREE_CODE(callee)) {
            case ADDR_EXPR:
            case TEMPLATE_ID_EXPR:
            case COMPONENT_REF:
                callee = TREE_OPERAND(callee, TREE_CODE(callee) == COMPONENT_REF ? 1 : 0);
                continue;
            case BASELINK:
                callee = BASELINK_FUNCTIONS(callee);
                continue;
            case OVERLOAD:
                callee = OVL_FIRST(callee);
                continue;
            case IDENTIFIER_NODE:
                return identifier_text(callee);
            default:
                return DECL_P(callee) ? identifier_text(DECL_NAME(callee)) : std::string{};
        }
    }
    return {};
}

// True when ARGUMENT is the object of the function itself: this or *this, under
// conversions and address operations.  A member of the object, such as
// this->value, is no such argument.
bool is_own_object(tree argument) {
    for (int depth = 0; argument != NULL_TREE && depth < kTypeDepth; ++depth) {
        switch (TREE_CODE(argument)) {
            case NOP_EXPR:
            case CONVERT_EXPR:
            case VIEW_CONVERT_EXPR:
            case NON_LVALUE_EXPR:
            case ADDR_EXPR:
            case INDIRECT_REF:
                argument = TREE_OPERAND(argument, 0);
                continue;
            case PARM_DECL:
                return is_this_parameter(argument);
            default:
                return false;
        }
    }
    return false;
}

tree find_view_of_this(tree* node_pointer, int*, void*) {
    tree node = *node_pointer;
    bool is_call = TREE_CODE(node) == CALL_EXPR || TREE_CODE(node) == AGGR_INIT_EXPR;
    tree callee = TREE_CODE(node) == CALL_EXPR      ? CALL_EXPR_FN(node)
                : TREE_CODE(node) == AGGR_INIT_EXPR ? AGGR_INIT_EXPR_FN(node)
                                                    : NULL_TREE;
    if (!is_call || callee_name(callee) != "mint_view") {
        return NULL_TREE;
    }
    // The arguments of a CALL_EXPR and of an AGGR_INIT_EXPR start at operand
    // 3, after the count, the callee and the chain or the slot.
    for (int index = 3; index < TREE_OPERAND_LENGTH(node); ++index) {
        if (is_own_object(TREE_OPERAND(node, index))) {
            return node;
        }
    }
    return NULL_TREE;
}

struct ReturnScan {
    int returns = 0;
    bool calls_view_of_this = false;
};

tree scan_return(tree* node_pointer, int*, void* data) {
    tree node = *node_pointer;
    if (TREE_CODE(node) != RETURN_EXPR) {
        return NULL_TREE;
    }
    auto& scan = *static_cast<ReturnScan*>(data);
    ++scan.returns;
    tree value = TREE_OPERAND(node, 0);
    if (value != NULL_TREE && cp_walk_tree_without_duplicates(&value, find_view_of_this, nullptr) != NULL_TREE) {
        scan.calls_view_of_this = true;
    }
    return NULL_TREE;
}

// True when BODY is a borrow projection: one return, and that return calls
// mint_view with the object of the function as an argument.  Such a mint hands
// out a view of its own object and can never be constant evaluated.
// Complexity: O(nodes of the body).
bool is_borrow_projection(tree body) {
    if (body == NULL_TREE) {
        return false;
    }
    ReturnScan scan;
    cp_walk_tree_without_duplicates(&body, scan_return, &scan);
    return scan.returns == 1 && scan.calls_view_of_this;
}

// ── The rule mint ───────────────────────────────────────────────────────

constexpr const char* kContextConcept = "IsCtx";

// True when FUNCTION is a mint: a function named mint_ and more, with no
// trailing underscore, that is not deleted.  A function that only a friend
// declaration declares is no mint, because the definition elsewhere is the
// mint.
bool is_mint(tree function) {
    if (TREE_CODE(function) != FUNCTION_DECL || DECL_ARTIFICIAL(function) || DECL_CONSTRUCTOR_P(function)) {
        return false;
    }
    if (DECL_LANG_SPECIFIC(function) != nullptr && (DECL_DELETED_FN(function) || DECL_UNIQUE_FRIEND_P(function))) {
        return false;
    }
    tree name = DECL_NAME(function);
    if (name == NULL_TREE || TREE_CODE(name) != IDENTIFIER_NODE) {
        return false;
    }
    // The walk asks each function of the unit, so the test reads the bytes of
    // the identifier and makes no string.
    const char* text = IDENTIFIER_POINTER(name);
    std::size_t length = IDENTIFIER_LENGTH(name);
    return length > 5 && std::memcmp(text, "mint_", 5) == 0 && text[length - 1] != '_';
}

// The template parameter lists of the function template whose pattern is
// FUNCTION, or NULL when FUNCTION has no template head of its own.
tree own_template_parameters(tree function) {
    if (DECL_LANG_SPECIFIC(function) == nullptr || DECL_TEMPLATE_INFO(function) == NULL_TREE) {
        return NULL_TREE;
    }
    tree template_decl = DECL_TI_TEMPLATE(function);
    if (TREE_CODE(template_decl) != TEMPLATE_DECL || !PRIMARY_TEMPLATE_P(template_decl)
        || DECL_TEMPLATE_RESULT(template_decl) != function) {
        return NULL_TREE;
    }
    return DECL_TEMPLATE_PARMS(template_decl);
}

// True when the type of FUNCTION has a noexcept specification that is not
// noexcept(false).  A pattern can keep a dependent noexcept(expression), and
// that is a noexcept specification too.
bool has_noexcept(tree function) {
    tree spec = TYPE_RAISES_EXCEPTIONS(TREE_TYPE(function));
    if (spec == NULL_TREE || spec == noexcept_false_spec) {
        return false;
    }
    if (spec == noexcept_true_spec || spec == empty_except_spec || DEFERRED_NOEXCEPT_SPEC_P(spec)) {
        return true;
    }
    tree purpose = TREE_PURPOSE(spec);
    return purpose != NULL_TREE && purpose != boolean_false_node;
}

// The name of the concept of the constraint CONSTRAINT, such as IsCtx for
// the check IsCtx<CtxT>, or an empty text.
std::string concept_name(tree constraint) {
    if (constraint == NULL_TREE || TREE_CODE(constraint) != TEMPLATE_ID_EXPR) {
        return {};
    }
    tree target = TREE_OPERAND(constraint, 0);
    if (target != NULL_TREE && TREE_CODE(target) == OVERLOAD) {
        target = OVL_FIRST(target);
    }
    return target != NULL_TREE && DECL_P(target) ? identifier_text(DECL_NAME(target)) : std::string{};
}

// The entry of the innermost list PARAMETERS whose type is the template type
// parameter TYPE, or NULL.
tree parameter_entry(tree parameters, tree type) {
    if (parameters == NULL_TREE || type == NULL_TREE || TREE_CODE(type) != TEMPLATE_TYPE_PARM) {
        return NULL_TREE;
    }
    tree innermost = INNERMOST_TEMPLATE_PARMS(parameters);
    for (int index = 0; innermost != NULL_TREE && index < TREE_VEC_LENGTH(innermost); ++index) {
        tree entry = TREE_VEC_ELT(innermost, index);
        tree parameter = entry != NULL_TREE && entry != error_mark_node ? TREE_VALUE(entry) : NULL_TREE;
        if (parameter != NULL_TREE && TREE_CODE(parameter) == TYPE_DECL && TREE_TYPE(parameter) != NULL_TREE
            && TREE_CODE(TREE_TYPE(parameter)) == TEMPLATE_TYPE_PARM
            && TEMPLATE_TYPE_IDX(TREE_TYPE(parameter)) == TEMPLATE_TYPE_IDX(type)
            && TEMPLATE_TYPE_LEVEL(TREE_TYPE(parameter)) == TEMPLATE_TYPE_LEVEL(type)) {
            return entry;
        }
    }
    return NULL_TREE;
}

// True when ARGUMENT is the template type parameter PARAMETER: the same
// index at the same level.
bool is_same_parameter(tree argument, tree parameter) {
    return argument != NULL_TREE && parameter != NULL_TREE && TREE_CODE(argument) == TEMPLATE_TYPE_PARM
        && TREE_CODE(parameter) == TEMPLATE_TYPE_PARM && TEMPLATE_TYPE_IDX(argument) == TEMPLATE_TYPE_IDX(parameter)
        && TEMPLATE_TYPE_LEVEL(argument) == TEMPLATE_TYPE_LEVEL(parameter);
}

// The bound on the depth of the concepts that requires_context reads.  A
// concept that reaches the context deeper than this gives no shape.
constexpr int kContextConceptDepth = 16;

// True when each type that satisfies CONSTRAINT for PARAMETER satisfies the
// concept IsCtx: CONSTRAINT holds IsCtx<PARAMETER> as a conjunct, or holds a
// concept-id that passes PARAMETER to a concept whose definition does, to
// the depth DEPTH.  A disjunction, a requires-expression and an argument
// other than the bare parameter give no answer, so the walk reads them as
// false.  Complexity: linear in the size of the definitions that it reads.
bool requires_context(tree constraint, tree parameter, int depth) {
    if (constraint == NULL_TREE || constraint == error_mark_node || depth > kContextConceptDepth) {
        return false;
    }
    constraint = tree_strip_any_location_wrapper(constraint);
    if (TREE_CODE(constraint) == TRUTH_ANDIF_EXPR) {
        return requires_context(TREE_OPERAND(constraint, 0), parameter, depth)
            || requires_context(TREE_OPERAND(constraint, 1), parameter, depth);
    }
    if (TREE_CODE(constraint) != TEMPLATE_ID_EXPR) {
        return false;
    }
    tree target = TREE_OPERAND(constraint, 0);
    if (target != NULL_TREE && TREE_CODE(target) == OVERLOAD) {
        target = OVL_FIRST(target);
    }
    tree arguments = TREE_OPERAND(constraint, 1);
    if (target == NULL_TREE || TREE_CODE(target) != TEMPLATE_DECL || arguments == NULL_TREE
        || TREE_CODE(arguments) != TREE_VEC) {
        return false;
    }
    tree definition = DECL_TEMPLATE_RESULT(target);
    if (definition == NULL_TREE || TREE_CODE(definition) != CONCEPT_DECL) {
        return false;
    }
    if (identifier_text(DECL_NAME(target)) == kContextConcept) {
        return TREE_VEC_LENGTH(arguments) > 0 && is_same_parameter(TREE_VEC_ELT(arguments, 0), parameter);
    }
    tree own = INNERMOST_TEMPLATE_PARMS(DECL_TEMPLATE_PARMS(target));
    for (int index = 0; index < TREE_VEC_LENGTH(arguments) && own != NULL_TREE && index < TREE_VEC_LENGTH(own);
         ++index) {
        if (!is_same_parameter(TREE_VEC_ELT(arguments, index), parameter)) {
            continue;
        }
        tree entry = TREE_VEC_ELT(own, index);
        tree declared = entry != NULL_TREE && entry != error_mark_node ? TREE_VALUE(entry) : NULL_TREE;
        if (declared == NULL_TREE || TREE_CODE(declared) != TYPE_DECL) {
            continue;
        }
        if (requires_context(DECL_INITIAL(definition), TREE_TYPE(declared), depth + 1)) {
            return true;
        }
    }
    return false;
}

// The context type of a mint whose first parameter is a reference to a const
// context, or NULL (the rulemint).  The first parameter is a context when its
// type is a template parameter that the constraints of the mint require to
// satisfy IsCtx: a shorthand constraint, a requires-clause of the template
// head, or a trailing requires-clause.  The type of the function gives the
// parameter, and each declaration of the function shares that type.
tree context_type(tree function, tree parameters) {
    tree first = FUNCTION_FIRST_USER_PARMTYPE(function);
    tree type = first != NULL_TREE && first != void_list_node ? TREE_VALUE(first) : NULL_TREE;
    if (type == NULL_TREE || TREE_CODE(type) != REFERENCE_TYPE || TYPE_REF_IS_RVALUE(type)
        || !CP_TYPE_CONST_P(TREE_TYPE(type))) {
        return NULL_TREE;
    }
    tree context = TYPE_MAIN_VARIANT(TREE_TYPE(type));
    if (parameter_entry(parameters, context) == NULL_TREE) {
        return NULL_TREE;
    }
    tree info = get_constraints(function);
    bool is_context = parameters != NULL_TREE && requires_context(TEMPLATE_PARMS_CONSTRAINTS(parameters), context, 0);
    if (!is_context && info != NULL_TREE && TREE_CODE(info) == CONSTRAINT_INFO) {
        is_context = requires_context(CI_DECLARATOR_REQS(info), context, 0);
    }
    return is_context ? context : NULL_TREE;
}

tree find_type(tree* node_pointer, int*, void* data) {
    tree node = *node_pointer;
    tree wanted = static_cast<tree>(data);
    if (!TYPE_P(node)) {
        return NULL_TREE;
    }
    tree main_type = TYPE_MAIN_VARIANT(node);
    if (main_type == wanted) {
        return node;
    }
    bool is_same_parameter = TREE_CODE(main_type) == TEMPLATE_TYPE_PARM && TREE_CODE(wanted) == TEMPLATE_TYPE_PARM
                          && TEMPLATE_TYPE_IDX(main_type) == TEMPLATE_TYPE_IDX(wanted)
                          && TEMPLATE_TYPE_LEVEL(main_type) == TEMPLATE_TYPE_LEVEL(wanted);
    return is_same_parameter ? node : NULL_TREE;
}

bool mentions_type(tree expression, tree type) {
    return expression != NULL_TREE && cp_walk_tree_without_duplicates(&expression, find_type, type) != NULL_TREE;
}

// Each conjunct of CONSTRAINT that is no shorthand constraint of a template
// parameter.  GCC joins the shorthand constraints and the requires-clause of a
// template head with an && of no location, and each shorthand constraint
// stays the tree of its parameter.
void clause_conjuncts(tree constraint, const std::unordered_set<tree>& shorthands, std::vector<tree>& clauses) {
    if (constraint == NULL_TREE || shorthands.count(constraint) != 0) {
        return;
    }
    if (TREE_CODE(constraint) == TRUTH_ANDIF_EXPR && EXPR_LOCATION(constraint) == UNKNOWN_LOCATION) {
        clause_conjuncts(TREE_OPERAND(constraint, 0), shorthands, clauses);
        clause_conjuncts(TREE_OPERAND(constraint, 1), shorthands, clauses);
        return;
    }
    clauses.push_back(constraint);
}

// True when a constraint of the mint FUNCTION gates its CONTEXT: a concept
// other than IsCtx on the context parameter, or a requires-clause that
// names the context.
bool is_context_gated(tree function, tree parameters, tree context) {
    tree entry = parameter_entry(parameters, context);
    if (entry != NULL_TREE) {
        std::string constraint_concept = concept_name(TEMPLATE_PARM_CONSTRAINTS(entry));
        if (!constraint_concept.empty() && constraint_concept != kContextConcept) {
            return true;
        }
    }
    std::vector<tree> clauses;
    if (parameters != NULL_TREE) {
        std::unordered_set<tree> shorthands;
        tree innermost = INNERMOST_TEMPLATE_PARMS(parameters);
        for (int index = 0; innermost != NULL_TREE && index < TREE_VEC_LENGTH(innermost); ++index) {
            tree item = TREE_VEC_ELT(innermost, index);
            if (item != NULL_TREE && item != error_mark_node && TEMPLATE_PARM_CONSTRAINTS(item) != NULL_TREE) {
                shorthands.insert(TEMPLATE_PARM_CONSTRAINTS(item));
            }
        }
        clause_conjuncts(TEMPLATE_PARMS_CONSTRAINTS(parameters), shorthands, clauses);
    }
    tree info = get_constraints(function);
    if (info != NULL_TREE && TREE_CODE(info) == CONSTRAINT_INFO) {
        clauses.push_back(CI_DECLARATOR_REQS(info));
    }
    for (tree clause : clauses) {
        if (mentions_type(clause, context)) {
            return true;
        }
    }
    return false;
}

// The record and the findings of the mint FUNCTION (the rulemint).
// IS_PATTERN is true for the pattern of a template, whose body the unit
// keeps.
void check_mint(tree function, bool is_pattern) {
    if (!is_mint(function)) {
        return;
    }
    Place place = property_place(DECL_SOURCE_LOCATION(function));
    if (place.file == nullptr) {
        return;
    }
    tree parameters = own_template_parameters(function);
    bool is_template = parameters != NULL_TREE;
    bool is_member = DECL_OBJECT_MEMBER_FUNCTION_P(function);
    tree context = is_member ? NULL_TREE : context_type(function, parameters);
    const char* shape = is_member ? "member" : context != NULL_TREE ? "ctx" : "token";
    bool is_nodiscard = lookup_attribute("nodiscard", DECL_ATTRIBUTES(function)) != NULL_TREE;
    bool is_constexpr = DECL_DECLARED_CONSTEXPR_P(function) || DECL_IMMEDIATE_FUNCTION_P(function);
    bool is_noexcept = has_noexcept(function);
    tree info = get_constraints(function);
    bool is_constrained = info != NULL_TREE && TREE_CODE(info) == CONSTRAINT_INFO
                       && (CI_TEMPLATE_REQS(info) != NULL_TREE || CI_DECLARATOR_REQS(info) != NULL_TREE);
    bool is_gated = context != NULL_TREE && is_context_gated(function, parameters, context);
    bool is_projection = is_pattern ? is_borrow_projection(DECL_SAVED_TREE(function))
                                    : state.projection_bodies.count(DECL_UID(function)) != 0;
    bool is_defined =
        is_pattern ? DECL_SAVED_TREE(function) != NULL_TREE : state.defined_functions.count(DECL_UID(function)) != 0;
    tree owner = DECL_CLASS_SCOPE_P(function) ? DECL_CONTEXT(function) : NULL_TREE;
    tree owner_decl = owner != NULL_TREE ? TYPE_NAME(TYPE_MAIN_VARIANT(owner)) : NULL_TREE;
    std::string entity = function_signature(function);
    auto flag = [](bool value) { return value ? "1" : "0"; };
    std::string facts = std::string(" | name=") + identifier_text(DECL_NAME(function)) + " static="
                      + flag(owner != NULL_TREE && !is_member) + " shape=" + shape + " template=" + flag(is_template)
                      + " nodiscard=" + flag(is_nodiscard) + " constexpr=" + flag(is_constexpr) + " noexcept="
                      + flag(is_noexcept) + " constrained=" + flag(is_constrained) + " gated=" + flag(is_gated)
                      + " projection=" + flag(is_projection) + " defined=" + flag(is_defined) + " class="
                      + (owner_decl != NULL_TREE && TREE_CODE(owner_decl) == TYPE_DECL ? simple_name(owner_decl) : "-")
                      + " owner=" + (owner != NULL_TREE ? qualified_name(owner) : std::string("-"));
    record_property(Kind::mint_record, place, entity + facts);
    if (!is_nodiscard) {
        record_property(Kind::mint_not_nodiscard, place, entity);
    }
    if (!is_noexcept) {
        record_property(Kind::mint_not_noexcept, place, entity);
    }
    if (is_template && !is_constrained) {
        record_property(Kind::mint_unconstrained, place, entity);
    }
    if (context != NULL_TREE && !is_gated) {
        record_property(Kind::mint_unfit_context, place, entity);
    }
}

// The class that the alias or the typedef DECL names, when a member function
// of the class is a mint, or NULL (the rulemint).  The class of a
// specialization of a class template is the class of the most general
// template, which holds the member declarations.  A member class template of
// an instance of a class template holds no member of its own.  MINT_CLASSES
// keeps the answer of each class.
tree aliased_mint_class(tree decl, std::unordered_map<tree, bool>& mint_classes) {
    tree type = TREE_TYPE(decl);
    if (type == NULL_TREE || !CLASS_TYPE_P(type)) {
        return NULL_TREE;
    }
    tree main_type = TYPE_MAIN_VARIANT(type);
    if (tree general = general_template_of(main_type)) {
        tree pattern = TREE_TYPE(DECL_TEMPLATE_RESULT(general));
        if (pattern != NULL_TREE && CLASS_TYPE_P(pattern)) {
            main_type = TYPE_MAIN_VARIANT(pattern);
        }
    }
    auto [entry, is_new] = mint_classes.try_emplace(main_type, false);
    if (is_new) {
        for (tree member = TYPE_FIELDS(main_type); member != NULL_TREE; member = DECL_CHAIN(member)) {
            tree function = TREE_CODE(member) == TEMPLATE_DECL ? DECL_TEMPLATE_RESULT(member) : member;
            if (function != NULL_TREE && is_mint(function)) {
                entry->second = true;
                break;
            }
        }
    }
    return entry->second ? main_type : NULL_TREE;
}

// The directories of the aliases of the rule mint.  The inventory of the mints
// and the module of the rule count the fixtures of the mints of include/, the
// scope of the row of mint in utils/registry.txt, and an alias in a different
// file names no mint that they count.
constexpr const char* kMintAliasDirectories[] = {"include/"};

// The record of the alias or the typedef DECL of a class with a member mint,
// in a file of kMintAliasDirectories (the rulemint).  A fixture can
// name the mint through the alias.
void check_mint_alias(tree decl, std::unordered_map<tree, bool>& mint_classes) {
    tree owner = aliased_mint_class(decl, mint_classes);
    if (owner == NULL_TREE) {
        return;
    }
    Place place = place_under(DECL_SOURCE_LOCATION(decl), kMintAliasDirectories);
    if (place.file == nullptr) {
        return;
    }
    record_property(Kind::mint_alias, place,
                    qualified_name(decl) + " | alias=" + simple_name(decl) + " owner=" + qualified_name(owner));
}

// ── The rule permission-storage ─────────────────────────────────────────

// True when TYPE holds a specialization of a class template that TEST
// accepts: the type itself, the type that a pointer, a reference or an array
// holds, or a type argument of such a specialization, at each depth.  The walk
// reads each type of an argument pack, and the pattern of a pack expansion.
// TEST takes the main variant of the class and its template information.
// Complexity: O(nodes of the type), to the depth kTypeDepth.
template <class Test>
bool holds_specialization(tree type, const Test& test, int depth) {
    if (type == NULL_TREE || depth > kTypeDepth) {
        return false;
    }
    switch (TREE_CODE(type)) {
        case POINTER_TYPE:
        case REFERENCE_TYPE:
        case ARRAY_TYPE:
            return holds_specialization(TREE_TYPE(type), test, depth + 1);
        case TYPE_PACK_EXPANSION:
            return holds_specialization(PACK_EXPANSION_PATTERN(type), test, depth + 1);
        case RECORD_TYPE:
        case UNION_TYPE:
            break;
        default:
            return false;
    }
    tree main_type = TYPE_MAIN_VARIANT(type);
    tree info = CLASS_TYPE_P(main_type) ? CLASSTYPE_TEMPLATE_INFO(main_type) : NULL_TREE;
    if (info == NULL_TREE || TI_TEMPLATE(info) == NULL_TREE || !DECL_P(TI_TEMPLATE(info))) {
        return false;
    }
    if (test(main_type, info)) {
        return true;
    }
    bool is_held = false;
    visit_type_arguments(main_type,
                         [&](tree argument) { is_held = is_held || holds_specialization(argument, test, depth + 1); });
    return is_held;
}

// True when TYPE names a class template named Permission, also through a
// template argument, a pointer, a reference or an array in an argument
// (holds_specialization).
bool names_permission(tree type) {
    return holds_specialization(
        type, [](tree, tree info) { return identifier_text(DECL_NAME(TI_TEMPLATE(info))) == "Permission"; }, 0);
}

// A member whose type names a Permission (the rulepermission-storage).  A
// pointer or a reference member holds no token of its own.  A data member
// with [[no_unique_address]] is the handle shape, and a static member never
// is.
void check_permission_member(tree decl) {
    tree type = TREE_TYPE(decl);
    if (type == NULL_TREE || TREE_CODE(type) == POINTER_TYPE || TREE_CODE(type) == REFERENCE_TYPE
        || !names_permission(type)) {
        return;
    }
    bool is_static = VAR_P(decl);
    if (!is_static && lookup_attribute("no_unique_address", DECL_ATTRIBUTES(decl)) != NULL_TREE) {
        return;
    }
    record_property(is_static ? Kind::static_permission : Kind::permission_member,
                    property_place(DECL_SOURCE_LOCATION(decl)), qualified_name(decl));
}

// ── The rule escape-doors ───────────────────────────────────────────────

// The names of a getter whose provenance is the object that it reads.  A name
// alone frees no function: the returns of the body must give a part of that
// object (is_part_getter).  Each name is the name of a member function of the
// base that hands out a raw reference or pointer, and the self-test
// tests.guard.engines.plugin.test_accessor_names refuses a name that no class of
// the base has.
constexpr const char* kAccessors[] = {
    "data",      "data_mut", "begin",   "end",    "front", "back",  "at",      "get",     "peek",    "peek_mut",
    "value",     "resource", "ctx",     "in",     "out",   "input", "output",  "stage",   "machine", "state",
    "state_mut", "current",  "carrier", "handle", "pin",   "c_str", "observe", "consume", "graded",  "cap",
};

// The explicit doors of the C boundary and of the hand-off of ownership.
constexpr const char* kHatches[] = {"from_raw", "release", "declassify"};

bool is_one_of(const std::string& name, const char* const* names, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        if (name == names[index]) {
            return true;
        }
    }
    return false;
}

// The most links of a chain of member types, bases and using-declarations
// that the rule follows (the surface).  A longer chain is unread.
constexpr int kSurfaceDepth = 64;

// The classes whose members a caller names through TYPE (the surface): TYPE
// when it names no template parameter, or else the pattern of its template,
// of each partial specialization and of each explicit specialization.  A pack
// expansion gives its pattern, and a typename type gives the member type of
// that name in the classes of its scope.  An empty list tells that the rule
// cannot read the members, as for a template parameter.
// Complexity: O(specializations of the template), times the links of a chain.
std::vector<tree> member_classes(tree type, int depth) {
    std::vector<tree> classes;
    if (type != NULL_TREE && TREE_CODE(type) == TYPE_PACK_EXPANSION) {
        type = PACK_EXPANSION_PATTERN(type);
    }
    if (type == NULL_TREE || depth > kSurfaceDepth) {
        return classes;
    }
    if (TREE_CODE(type) == TYPENAME_TYPE) {
        for (tree scope : member_classes(TYPE_CONTEXT(type), depth + 1)) {
            for (tree member = TYPE_FIELDS(scope); member != NULL_TREE; member = DECL_CHAIN(member)) {
                if (TREE_CODE(member) == TYPE_DECL && DECL_NAME(member) == TYPE_IDENTIFIER(type)) {
                    std::vector<tree> named = member_classes(TREE_TYPE(member), depth + 1);
                    classes.insert(classes.end(), named.begin(), named.end());
                }
            }
        }
        return classes;
    }
    if (!CLASS_TYPE_P(type)) {
        return classes;
    }
    type = TYPE_MAIN_VARIANT(type);
    tree general = general_template_of(type);
    if (!uses_template_parms(type) || general == NULL_TREE || TREE_CODE(general) != TEMPLATE_DECL) {
        if (COMPLETE_TYPE_P(type)) {
            classes.push_back(type);
        }
        return classes;
    }
    auto add = [&classes](tree pattern) {
        if (pattern != NULL_TREE && CLASS_TYPE_P(pattern) && COMPLETE_TYPE_P(pattern)) {
            classes.push_back(TYPE_MAIN_VARIANT(pattern));
        }
    };
    add(TREE_TYPE(DECL_TEMPLATE_RESULT(general)));
    for (tree entry = DECL_TEMPLATE_SPECIALIZATIONS(general); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
        tree partial = TREE_VALUE(entry);
        if (partial != NULL_TREE && TREE_CODE(partial) == TEMPLATE_DECL) {
            add(TREE_TYPE(DECL_TEMPLATE_RESULT(partial)));
        }
    }
    for (tree entry = DECL_TEMPLATE_INSTANTIATIONS(general); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
        tree specialization = TREE_VALUE(entry);
        if (specialization != NULL_TREE && CLASS_TYPE_P(specialization)
            && CLASSTYPE_TEMPLATE_SPECIALIZATION(specialization)) {
            add(specialization);
        }
    }
    return classes;
}

// True when TYPE can name a reference or a raw pointer: a reference or a
// pointer type, a dependent decltype of an expression, or a typename type
// whose member type of that name can, in a class of its scope.  A decltype
// of a name with no parentheses names the declared type of the name.  A type
// that only an argument of the template gives, such as T or typename
// T::type, cannot, because the argument decides it.
// Complexity: O(members of the classes on the chain).
bool can_name_raw(tree type, int depth) {
    if (type == NULL_TREE || depth > kSurfaceDepth) {
        return false;
    }
    switch (TREE_CODE(type)) {
        case REFERENCE_TYPE:
        case POINTER_TYPE:
            return true;
        case DECLTYPE_TYPE: {
            tree expression = DECLTYPE_TYPE_EXPR(type);
            if (!DECLTYPE_TYPE_ID_EXPR_OR_MEMBER_ACCESS_P(type) || expression == NULL_TREE) {
                return true;
            }
            if (TREE_CODE(expression) == COMPONENT_REF) {
                expression = TREE_OPERAND(expression, 1);
            }
            return TREE_TYPE(expression) != NULL_TREE && can_name_raw(TREE_TYPE(expression), depth + 1);
        }
        case TYPENAME_TYPE:
            break;
        default:
            return false;
    }
    for (tree scope : member_classes(TYPE_CONTEXT(type), depth + 1)) {
        for (tree member = TYPE_FIELDS(scope); member != NULL_TREE; member = DECL_CHAIN(member)) {
            if (TREE_CODE(member) == TYPE_DECL && DECL_NAME(member) == TYPE_IDENTIFIER(type)
                && can_name_raw(TREE_TYPE(member), depth + 1)) {
                return true;
            }
        }
    }
    return false;
}

// True when FUNCTION returns a reference or a raw pointer, or can through
// decltype(auto), a dependent decltype or a member type of a template.
bool returns_raw(tree function) {
    tree type = TREE_TYPE(TREE_TYPE(function));
    if (type == NULL_TREE) {
        return false;
    }
    if (can_name_raw(type, 0)) {
        return true;
    }
    if (is_auto(type) && AUTO_IS_DECLTYPE(type)) {
        return true;
    }
    tree saved = DECL_LANG_SPECIFIC(function) != nullptr && FNDECL_USED_AUTO(function)
                   ? DECL_SAVED_AUTO_RETURN_TYPE(function)
                   : NULL_TREE;
    return saved != NULL_TREE && is_auto(saved) && AUTO_IS_DECLTYPE(saved);
}

// True when FUNCTION can hand out a raw reference or pointer: it returns
// one, and it is no constructor, no destructor, no deleted function and no
// function that the compiler declares.
bool can_hand_out(tree function) {
    return !DECL_ARTIFICIAL(function) && !DECL_CONSTRUCTOR_P(function) && !DECL_DESTRUCTOR_P(function)
        && (DECL_LANG_SPECIFIC(function) == nullptr || !DECL_DELETED_FN(function)) && returns_raw(function);
}

bool is_part_getter(tree function);

// The kind and the entity of a door.  An empty entity tells that the function
// is no door.
struct Door {
    Kind kind = Kind::bare_door;
    std::string entity;
};

// The door of FUNCTION, which can hand out a raw reference or pointer (the
// rule escape-doors).  An operator other than a conversion, a mint, a getter
// whose name kAccessors holds and whose returns each give a part of the
// object that it reads (is_part_getter), and a function that is no member and
// whose name ends with an underscore are no door.  A member that a caller
// names through a class is part of the surface of the class, whatever its
// name, so a member whose name ends with an underscore is a door.  A hatch of
// kHatches is the kind hatch.
Door door_of(tree function) {
    Door door;
    if (DECL_CONV_FN_P(function)) {
        tree owner = DECL_CONTEXT(function);
        door.entity = (owner != NULL_TREE ? qualified_name(owner) + "::" : std::string{}) + "operator "
                    + type_text(TREE_TYPE(TREE_TYPE(function))) + "()";
        return door;
    }
    if (DECL_OVERLOADED_OPERATOR_P(function) || is_mint(function)) {
        return door;
    }
    std::string name = identifier_text(DECL_NAME(function));
    bool is_internal_helper = !name.empty() && name.back() == '_' && !DECL_FUNCTION_MEMBER_P(function);
    bool is_accessor =
        is_one_of(name, kAccessors, sizeof(kAccessors) / sizeof(kAccessors[0])) && is_part_getter(function);
    if (name.empty() || is_internal_helper || is_accessor) {
        return door;
    }
    if (is_one_of(name, kHatches, sizeof(kHatches) / sizeof(kHatches[0]))) {
        door.kind = Kind::hatch;
    }
    door.entity = function_signature(function);
    return door;
}

// A public function that hands out a raw reference or pointer (the rule
// escape-doors).  A private or protected member and a friend with no body
// are no door.
void check_escape(tree function, bool is_defined) {
    if (!can_hand_out(function) || TREE_PRIVATE(function) || TREE_PROTECTED(function)) {
        return;
    }
    if (DECL_LANG_SPECIFIC(function) != nullptr && DECL_UNIQUE_FRIEND_P(function) && !is_defined) {
        return;
    }
    Place place = base_place(DECL_SOURCE_LOCATION(function));
    Door door = door_of(function);
    if (place.file != nullptr && !door.entity.empty()) {
        record_property(door.kind, place, door.entity);
    }
}

bool is_public_member(tree decl) { return !TREE_PRIVATE(decl) && !TREE_PROTECTED(decl); }

// True when a base file holds the declaration DECL.  The rule reads each
// public function of a class of a base file at its own declaration.
bool in_base_file(tree decl) {
    return decl != NULL_TREE && expansion_place(DECL_SOURCE_LOCATION(decl)).file_class == FileClass::base;
}

// The function of the member MEMBER when it is a function or a function
// template, or null.
tree member_function(tree member) {
    if (member != NULL_TREE && TREE_CODE(member) == TEMPLATE_DECL) {
        member = DECL_TEMPLATE_RESULT(member);
    }
    return member != NULL_TREE && TREE_CODE(member) == FUNCTION_DECL ? member : NULL_TREE;
}

// Adds CLASS_TYPE and each base of it at each depth to FOUND.  A dependent
// base gives the classes of member_classes.  Complexity: O(bases on the
// chains), with each class one time.
void collect_self_and_bases(tree class_type, std::vector<tree>& found, int depth) {
    if (class_type == NULL_TREE || depth > kSurfaceDepth) {
        return;
    }
    class_type = TYPE_MAIN_VARIANT(class_type);
    if (std::find(found.begin(), found.end(), class_type) != found.end()) {
        return;
    }
    found.push_back(class_type);
    tree binfo = TYPE_BINFO(class_type);
    for (unsigned index = 0; binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        for (tree holder : member_classes(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)), depth + 1)) {
            collect_self_and_bases(holder, found, depth + 1);
        }
    }
}

// True when a cast of *this to a reference or a pointer to TARGET reaches a
// subobject: TARGET is one of BASES, the class and its bases, or a
// specialization of the template of one of them.
bool is_self_or_base(tree target, const std::vector<tree>& bases) {
    if (target == NULL_TREE || !CLASS_TYPE_P(target)) {
        return false;
    }
    tree main_target = TYPE_MAIN_VARIANT(target);
    tree target_template = general_template_of(main_target);
    for (tree base : bases) {
        if (base == main_target || (target_template != NULL_TREE && general_template_of(base) == target_template)) {
            return true;
        }
    }
    return false;
}

// True when MEMBER, a data member, is a public subobject: public, and of no
// reference type.  A base subobject counts.
bool is_public_subobject(tree member) {
    return TREE_CODE(member) == FIELD_DECL
        && (DECL_FIELD_IS_BASE(member)
            || (is_public_member(member) && TREE_TYPE(member) != NULL_TREE && !TYPE_REF_P(TREE_TYPE(member))));
}

// True when each class whose members a caller names through OBJECT_TYPE has
// a data member NAME that is a public subobject.  A dependent member access
// of a template names its member by an identifier.
bool names_public_subobject(tree object_type, tree name) {
    if (object_type != NULL_TREE && TYPE_REF_P(object_type)) {
        object_type = TREE_TYPE(object_type);
    }
    std::vector<tree> classes = member_classes(object_type, 0);
    if (classes.empty()) {
        return false;
    }
    for (tree holder : classes) {
        bool has_member = false;
        for (tree member = TYPE_FIELDS(holder); member != NULL_TREE && !has_member; member = DECL_CHAIN(member)) {
            has_member = DECL_NAME(member) == name && is_public_subobject(member);
        }
        if (!has_member) {
            return false;
        }
    }
    return true;
}

// True when a cast of the class type CAST_TYPE, or of a reference or a pointer
// to it, keeps the walk in the class or a base of BASES.  A cast to a type that
// is no class and no indirection to a class, such as a cast that adds const,
// keeps it too.
bool keeps_subobject(tree cast_type, const std::vector<tree>& bases) {
    if (cast_type == NULL_TREE) {
        return true;
    }
    tree target = INDIRECT_TYPE_P(cast_type) ? TREE_TYPE(cast_type) : cast_type;
    return target == NULL_TREE || !CLASS_TYPE_P(target) || is_self_or_base(target, bases);
}

// True when the expression NODE gives a public subobject of *this (the
// surface).  The walk reads the tree of a body before cp_genericize, or the
// tree of a template.  An address names the subobject at a member access and
// *this, through the casts to the class or a base: the address of the object
// parameter, or the address of an lvalue.  An lvalue is a member access of a
// public subobject of such an lvalue, a dereference of such an address, or a
// cast of such an lvalue.  A call, a subscript and a dereference of a member
// give no such subobject.  OBJECT is the object parameter of the function,
// and BASES the class and its bases.  Complexity: linear in the chain.
bool reaches_public_subobject(tree node, tree object, const std::vector<tree>& bases) {
    node = node != NULL_TREE ? tree_strip_any_location_wrapper(node) : node;
    bool is_address =
        node != NULL_TREE
        && ((TREE_TYPE(node) != NULL_TREE && INDIRECT_TYPE_P(TREE_TYPE(node))) || TREE_CODE(node) == ADDR_EXPR);
    for (int depth = 0; node != NULL_TREE && depth < kSurfaceDepth; ++depth) {
        node = tree_strip_any_location_wrapper(node);
        tree_code code = TREE_CODE(node);
        if (code == NON_LVALUE_EXPR || code == VIEW_CONVERT_EXPR || code == PAREN_EXPR) {
            node = TREE_OPERAND(node, 0);
            continue;
        }
        if (code == NOP_EXPR || code == CONVERT_EXPR || code == STATIC_CAST_EXPR) {
            if (!keeps_subobject(TREE_TYPE(node), bases)) {
                return false;
            }
            // A static_cast of a template to a reference takes the lvalue as
            // the source spells it.
            if (code == STATIC_CAST_EXPR && TREE_TYPE(node) != NULL_TREE && TYPE_REF_P(TREE_TYPE(node))) {
                is_address = false;
            }
            node = TREE_OPERAND(node, 0);
            continue;
        }
        if (is_address) {
            if (code == ADDR_EXPR) {
                is_address = false;
                node = TREE_OPERAND(node, 0);
                continue;
            }
            return code == PARM_DECL && node == object;
        }
        if (code == COMPONENT_REF) {
            tree member = TREE_OPERAND(node, 1);
            bool is_public = TREE_CODE(member) == IDENTIFIER_NODE
                               ? names_public_subobject(TREE_TYPE(TREE_OPERAND(node, 0)), member)
                               : is_public_subobject(member);
            if (!is_public) {
                return false;
            }
            node = TREE_OPERAND(node, 0);
            continue;
        }
        if (code == INDIRECT_REF) {
            is_address = true;
            node = TREE_OPERAND(node, 0);
            continue;
        }
        return false;
    }
    return false;
}

// The state of the walk of the return statements of a member function.
struct SubobjectReturns {
    tree object = NULL_TREE;
    const std::vector<tree>* bases = nullptr;
    bool saw_return = false;
    bool is_each_subobject = true;
};

tree walk_subobject_returns(tree* node_pointer, int* walk_subtrees, void* data) {
    tree node = *node_pointer;
    if (node == NULL_TREE || TYPE_P(node) || TREE_CODE(node) == LAMBDA_EXPR) {
        *walk_subtrees = 0;
        return NULL_TREE;
    }
    if (TREE_CODE(node) != RETURN_EXPR) {
        return NULL_TREE;
    }
    auto& walk = *static_cast<SubobjectReturns*>(data);
    tree value = TREE_OPERAND(node, 0);
    if (value != NULL_TREE && TREE_CODE(value) == INIT_EXPR) {
        value = TREE_OPERAND(value, 1);
    }
    walk.saw_return = true;
    walk.is_each_subobject = walk.is_each_subobject && reaches_public_subobject(value, walk.object, *walk.bases);
    return NULL_TREE;
}

// The DECL_UID of each member function that is not a template whose return
// statements each give a public subobject of *this, from its body before
// cp_genericize (the surface).  The walk of the end of the unit reads a
// lowered body, which a sanitizer changes, so the fact comes from
// PLUGIN_PRE_GENERICIZE.  No collection reuses a DECL_UID.
std::unordered_set<int> subobject_getters;

// True when each return statement of the member function FUNCTION of
// CLASS_TYPE gives a public subobject of *this (the surface).  A function with
// no body or no return statement gives no such fact.  Complexity: linear in
// the body and in the bases of the class.
bool returns_only_public_subobjects(tree function, tree class_type) {
    tree body = DECL_SAVED_TREE(function);
    if (body == NULL_TREE || !DECL_IOBJ_MEMBER_FUNCTION_P(function)) {
        return false;
    }
    std::vector<tree> bases;
    collect_self_and_bases(class_type, bases, 0);
    SubobjectReturns walk;
    walk.object = DECL_ARGUMENTS(function);
    walk.bases = &bases;
    cp_walk_tree_without_duplicates(&body, walk_subobject_returns, &walk);
    return walk.saw_return && walk.is_each_subobject;
}

// ── The getters of an accessor name ─────────────────────────────────────

// The roots of the walk of a getter: the objects whose parts the getter can
// give.  A member function with an object has one root, its object parameter.
// A function with no object, a static member function or a function that is
// no member, has each parameter that is a reference to a class as a root, as
// the get of a Record has its Record.
// CALLEES collects each member function that a return calls on a part and
// that is no getter by its name: the return gives a part only when each
// return of that function gives a part of its own object (is_part_function).
struct PartRoots {
    bool has_object = false;
    std::vector<tree> callees;
};

// True when the parameter PARAMETER is a root of ROOTS.  The test reads the
// parameter itself and no list of the function, because the body of a friend
// that a class template defines names the parameters of its pattern, also in
// the function of an instance of the class.  A lambda is no part of the walk,
// so each parameter that a return names is a parameter of the getter.
bool is_root_parameter(tree parameter, const PartRoots& roots) {
    if (roots.has_object) {
        tree const holder = DECL_CONTEXT(parameter);
        bool const is_explicit_object = holder != NULL_TREE && TREE_CODE(holder) == FUNCTION_DECL
                                     && DECL_LANG_SPECIFIC(holder) != nullptr && DECL_XOBJ_MEMBER_FUNCTION_P(holder)
                                     && DECL_ARGUMENTS(holder) == parameter;
        return is_this_parameter(parameter) || is_explicit_object;
    }
    tree const type = TREE_TYPE(parameter);
    return type != NULL_TREE && TYPE_REF_P(type) && CLASS_TYPE_P(TYPE_MAIN_VARIANT(TREE_TYPE(type)));
}

// The declaration that the callee CALLEE of a call names, in GENERIC or in a
// template pattern: the function, or the first function of a set of
// overloads.  Null for a name that names no declaration yet.
tree callee_declaration(tree callee) {
    for (int depth = 0; callee != NULL_TREE && depth < kTypeDepth; ++depth) {
        switch (TREE_CODE(callee)) {
            case ADDR_EXPR:
            case TEMPLATE_ID_EXPR:
            case COMPONENT_REF:
                callee = TREE_OPERAND(callee, TREE_CODE(callee) == COMPONENT_REF ? 1 : 0);
                continue;
            case BASELINK:
                callee = BASELINK_FUNCTIONS(callee);
                continue;
            case OVERLOAD:
                callee = OVL_FIRST(callee);
                continue;
            case TEMPLATE_DECL:
                callee = DECL_TEMPLATE_RESULT(callee);
                continue;
            default:
                return TREE_CODE(callee) == FUNCTION_DECL ? callee : NULL_TREE;
        }
    }
    return NULL_TREE;
}

bool gives_part(tree node, PartRoots& roots, int depth);

// The root parameter that NODE names with no part between: the parameter
// itself, under a cast, an address, a dereference and a move cast of the
// library, such as this, *this, a class parameter and std::move of it.  Null
// for each other expression.
tree plain_root_of(tree node, const PartRoots& roots) {
    for (int depth = 0; node != NULL_TREE && depth < kSurfaceDepth; ++depth) {
        node = tree_strip_any_location_wrapper(node);
        switch (TREE_CODE(node)) {
            case NON_LVALUE_EXPR:
            case VIEW_CONVERT_EXPR:
            case PAREN_EXPR:
            case NOP_EXPR:
            case CONVERT_EXPR:
            case STATIC_CAST_EXPR:
            case CONST_CAST_EXPR:
            case IMPLICIT_CONV_EXPR:
            case ADDR_EXPR:
            case INDIRECT_REF:
                node = TREE_OPERAND(node, 0);
                continue;
            case CALL_EXPR: {
                tree callee = CALL_EXPR_FN(node);
                callee = callee != NULL_TREE ? tree_strip_any_location_wrapper(callee) : NULL_TREE;
                tree const target = callee != NULL_TREE ? callee_declaration(callee) : NULL_TREE;
                if (target == NULL_TREE || !is_std_move_cast(target) || call_expr_nargs(node) == 0) {
                    return NULL_TREE;
                }
                node = CALL_EXPR_ARG(node, 0);
                continue;
            }
            case PARM_DECL:
                return is_root_parameter(node, roots) ? node : NULL_TREE;
            default:
                return NULL_TREE;
        }
    }
    return NULL_TREE;
}

// The class of the object that the root parameter ROOT names: the class that
// this points to, and the class that a reference parameter names.  Null for a
// class that is not complete.
tree class_of_root(tree root) {
    tree type = TREE_TYPE(root);
    if (type != NULL_TREE && INDIRECT_TYPE_P(type)) {
        type = TREE_TYPE(type);
    }
    type = type != NULL_TREE && CLASS_TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
    return type != NULL_TREE && COMPLETE_TYPE_P(type) ? type : NULL_TREE;
}

// True when NODE is a null pointer constant, under conversions: nullptr, or a
// zero that the front end converted to a pointer type.
bool is_null_pointer_constant(tree node) {
    for (int depth = 0; node != NULL_TREE && depth < kSurfaceDepth; ++depth) {
        node = tree_strip_any_location_wrapper(node);
        if (TREE_CODE(node) != NOP_EXPR && TREE_CODE(node) != CONVERT_EXPR && TREE_CODE(node) != IMPLICIT_CONV_EXPR) {
            break;
        }
        node = TREE_OPERAND(node, 0);
    }
    return node != NULL_TREE && TREE_CODE(node) == INTEGER_CST && integer_zerop(node);
}

// The position of the argument whose part the result of FUNCTION names, by
// the mark gives_part of foundation/Transfer.h on a declaration of the base:
// kObjectPart for the object of a member function, an argument position from
// 0, or kNoPart when FUNCTION carries no such mark.  A mark on a declaration
// outside the base, and a mark with a position on a function with an object,
// give kNoPart.  The mark gives_indexed_part on a function with an object
// states a part of that object too.
constexpr int kNoPart = -2;
constexpr int kObjectPart = -1;

int marked_part_of(tree function) {
    static tree const name = get_identifier("gives_part");
    static tree const indexed = get_identifier("gives_indexed_part");
    static tree const transfer = get_identifier("transfer");
    tree const annotation = function_base_annotation(function, name, transfer);
    bool const has_object = DECL_LANG_SPECIFIC(function) != nullptr && DECL_OBJECT_MEMBER_FUNCTION_P(function);
    if (annotation == NULL_TREE && has_object && function_carries_base_annotation(function, indexed, transfer)
        && in_base_file(function)) {
        return kObjectPart;
    }
    if (annotation == NULL_TREE || !in_base_file(function)) {
        return kNoPart;
    }
    tree const info = CLASS_TYPE_P(annotation) ? CLASSTYPE_TEMPLATE_INFO(annotation) : NULL_TREE;
    tree const arguments = info != NULL_TREE ? INNERMOST_TEMPLATE_ARGS(TI_ARGS(info)) : NULL_TREE;
    tree const pack = arguments != NULL_TREE && TREE_VEC_LENGTH(arguments) > 0 ? TREE_VEC_ELT(arguments, 0) : NULL_TREE;
    tree const values = pack != NULL_TREE && ARGUMENT_PACK_P(pack) ? ARGUMENT_PACK_ARGS(pack) : NULL_TREE;
    if (values == NULL_TREE || TREE_VEC_LENGTH(values) == 0) {
        return has_object ? kObjectPart : kNoPart;
    }
    tree const value = TREE_VEC_ELT(values, 0);
    bool const is_position = TREE_VEC_LENGTH(values) == 1 && value != NULL_TREE && TREE_CODE(value) == INTEGER_CST
                          && tree_fits_uhwi_p(value) && tree_to_uhwi(value) < 64;
    return is_position && !has_object ? static_cast<int>(tree_to_uhwi(value)) : kNoPart;
}

// True when a call of FUNCTION on an object gives a part of that object by a
// statement: the mark gives_part with no position.  The load of an atomic cell
// gives the value that a writer stored, so no load states a part.
bool keeps_object_part(tree function) { return function != NULL_TREE && marked_part_of(function) == kObjectPart; }

// The position of the argument whose part a call of the functions that CALLEE
// names gives, when each of them states the same one: the mark gives_part with
// a position, or get of the standard library, whose argument 0 is a tuple, a
// pair or an array.  kNoPart for each other callee.  A call of a template
// names its candidates by an overload set, and each candidate must agree.
int free_part_position(tree callee) {
    static tree const get = get_identifier("get");
    for (int depth = 0; callee != NULL_TREE && depth < kTypeDepth; ++depth) {
        if (TREE_CODE(callee) == ADDR_EXPR || TREE_CODE(callee) == TEMPLATE_ID_EXPR) {
            callee = TREE_OPERAND(callee, 0);
            continue;
        }
        break;
    }
    if (callee == NULL_TREE
        || (TREE_CODE(callee) != OVERLOAD && TREE_CODE(callee) != FUNCTION_DECL
            && TREE_CODE(callee) != TEMPLATE_DECL)) {
        return kNoPart;
    }
    int position = kNoPart;
    bool is_first = true;
    for (ovl_iterator candidate(callee, true); candidate; ++candidate) {
        tree const function = STRIP_TEMPLATE(*candidate);
        if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL) {
            return kNoPart;
        }
        int const stated = DECL_NAME(function) == get && is_std_scope(function) ? 0 : marked_part_of(function);
        if (stated < 0 || (!is_first && stated != position)) {
            return kNoPart;
        }
        position = stated;
        is_first = false;
    }
    return position;
}

// True when CALLEE, a member access of a template whose member is a name with
// no declaration, names only member functions that keep the part of their
// object (keeps_object_part): each member function of that name in the
// classes of the type of the object (member_classes), and at least one.
bool is_dependent_part_call(tree callee) {
    tree member_name = TREE_OPERAND(callee, 1);
    if (member_name != NULL_TREE && TREE_CODE(member_name) == TEMPLATE_ID_EXPR) {
        member_name = TREE_OPERAND(member_name, 0);
    }
    tree object_type = TREE_TYPE(TREE_OPERAND(callee, 0));
    if (member_name == NULL_TREE || TREE_CODE(member_name) != IDENTIFIER_NODE || object_type == NULL_TREE) {
        return false;
    }
    if (TYPE_REF_P(object_type)) {
        object_type = TREE_TYPE(object_type);
    }
    bool has_function = false;
    for (tree holder : member_classes(object_type, 0)) {
        for (tree member = TYPE_FIELDS(holder); member != NULL_TREE; member = DECL_CHAIN(member)) {
            tree const function = member_function(member);
            if (function == NULL_TREE || DECL_NAME(function) != member_name) {
                continue;
            }
            if (!keeps_object_part(function)) {
                return false;
            }
            has_function = true;
        }
    }
    return has_function;
}

// True when the call CALL gives a part of a root of ROOTS (gives_part).  A
// call keeps the part of its object or of its argument only through one of
// these functions:
//   * a getter with a name of kAccessors or an operator, of a part.  The
//     getter is a member function, and its object is the part.
//   * a member function of a part that states the part of its object: the
//     mark gives_part of foundation/Transfer.h on a declaration of the base,
//     as the expect of an Option carries it.  A template names a member of a
//     dependent object by an identifier, and then each member function of
//     that name in the classes of the object states it.
//   * each other member function of a part that the call names, when each
//     return of that function gives a part of its own object.  The walk
//     records the function, and is_part_function reads it.
//   * a function with no object that states the part of its argument at a
//     position, by the mark with a position, as the get of a Record and the
//     read door first_of_ carry it, and the get of the standard library.
//   * a move cast of the library, such as std::move, of a part.
// Each other call gives no part: the rule cannot read what it returns.
bool call_gives_part(tree call, PartRoots& roots, int depth) {
    tree callee = CALL_EXPR_FN(call);
    callee = callee != NULL_TREE ? tree_strip_any_location_wrapper(callee) : NULL_TREE;
    int const count = call_expr_nargs(call);
    if (callee == NULL_TREE) {
        return false;
    }
    std::string const name = callee_name(callee);
    tree const target = callee_declaration(callee);
    bool const is_operator =
        target != NULL_TREE ? DECL_OVERLOADED_OPERATOR_P(target) && !DECL_CONV_FN_P(target) : false;
    // A member call of a template names its object in the callee, and a
    // member name with no object names *this.  A member call of a body that
    // is no template has its object as its first argument.
    bool const is_member_callee =
        target != NULL_TREE && DECL_LANG_SPECIFIC(target) != nullptr && DECL_OBJECT_MEMBER_FUNCTION_P(target);
    bool const names_object = TREE_CODE(callee) == COMPONENT_REF || TREE_CODE(callee) == BASELINK;
    bool const keeps_object =
        is_one_of(name, kAccessors, sizeof(kAccessors) / sizeof(kAccessors[0])) || is_operator
        || (is_member_callee && keeps_object_part(target))
        || (target == NULL_TREE && TREE_CODE(callee) == COMPONENT_REF && is_dependent_part_call(callee));
    if (names_object || is_member_callee) {
        // The member functions that the call names and that are no getter by
        // their name.  A template names a member of a dependent object by an
        // identifier: when the object is a root itself, the name is each
        // member function of that name in the class of the root.
        std::vector<tree> named;
        if (!keeps_object && is_member_callee) {
            named.push_back(target);
        } else if (!keeps_object && TREE_CODE(callee) == COMPONENT_REF) {
            tree member_name = TREE_OPERAND(callee, 1);
            if (member_name != NULL_TREE && TREE_CODE(member_name) == TEMPLATE_ID_EXPR) {
                member_name = TREE_OPERAND(member_name, 0);
            }
            tree const root = plain_root_of(TREE_OPERAND(callee, 0), roots);
            tree const holder = root != NULL_TREE ? class_of_root(root) : NULL_TREE;
            bool const is_named = member_name != NULL_TREE && TREE_CODE(member_name) == IDENTIFIER_NODE;
            for (tree member = holder != NULL_TREE && is_named ? TYPE_FIELDS(holder) : NULL_TREE; member != NULL_TREE;
                 member = DECL_CHAIN(member)) {
                tree const function = member_function(member);
                if (function != NULL_TREE && DECL_NAME(function) == member_name) {
                    named.push_back(function);
                }
            }
        }
        if (!keeps_object && named.empty()) {
            return false;
        }
        bool const is_object_part =
            TREE_CODE(callee) == COMPONENT_REF ? gives_part(TREE_OPERAND(callee, 0), roots, depth + 1)
            : TREE_CODE(callee) == BASELINK    ? roots.has_object
                                               : count > 0 && gives_part(CALL_EXPR_ARG(call, 0), roots, depth + 1);
        if (is_object_part) {
            roots.callees.insert(roots.callees.end(), named.begin(), named.end());
        }
        return is_object_part;
    }
    if (count == 0) {
        return false;
    }
    bool const is_move = target != NULL_TREE ? is_std_move_cast(target) : false;
    if (is_move) {
        return gives_part(CALL_EXPR_ARG(call, 0), roots, depth + 1);
    }
    int const position = free_part_position(callee);
    return position >= 0 && position < count && gives_part(CALL_EXPR_ARG(call, position), roots, depth + 1);
}

// True when the value NODE of a return statement gives a part of a root of
// ROOTS (the rule escape-doors): a root itself, a subobject of a part at each
// access, an element of a part, the value or the target of a pointer that is
// a part, the address of a part, or a call that keeps the part
// (call_gives_part).  A cast keeps the part, apart from a cast that reads the
// bits as a different type.  A null pointer constant in one arm of a
// conditional names no object, so the other arm decides.  Nothing else is a
// part: an object of static storage, a local, a parameter that is no root and
// a constant are none.  The walk reads the tree of a body before
// cp_genericize, or the tree of a template.  Complexity: linear in the
// expression.
bool gives_part(tree node, PartRoots& roots, int depth) {
    for (; node != NULL_TREE && depth < kSurfaceDepth; ++depth) {
        node = tree_strip_any_location_wrapper(node);
        switch (TREE_CODE(node)) {
            case NON_LVALUE_EXPR:
            case VIEW_CONVERT_EXPR:
            case PAREN_EXPR:
            case NOP_EXPR:
            case CONVERT_EXPR:
            case STATIC_CAST_EXPR:
            case CONST_CAST_EXPR:
            case IMPLICIT_CONV_EXPR:
            case ADDR_EXPR:
            case INDIRECT_REF:
            case ARROW_EXPR:
            case ARRAY_REF:
            case POINTER_PLUS_EXPR:
            case CLEANUP_POINT_EXPR:
            case SAVE_EXPR:
            case MUST_NOT_THROW_EXPR:
                node = TREE_OPERAND(node, 0);
                continue;
            // The sum and the difference of a pointer and a count in a
            // template, where the pointer is the first operand.
            case PLUS_EXPR:
            case MINUS_EXPR:
                node = TREE_OPERAND(node, 0);
                continue;
            case TARGET_EXPR:
                node = TARGET_EXPR_INITIAL(node);
                continue;
            case COMPOUND_EXPR:
                node = TREE_OPERAND(node, 1);
                continue;
            case COMPONENT_REF:
                // A static data member is an object of static storage.
                if (VAR_P(TREE_OPERAND(node, 1))) {
                    return false;
                }
                node = TREE_OPERAND(node, 0);
                continue;
            case COND_EXPR: {
                tree const first = TREE_OPERAND(node, 1);
                tree const second = TREE_OPERAND(node, 2);
                if (is_null_pointer_constant(second)) {
                    node = first;
                    continue;
                }
                if (!is_null_pointer_constant(first) && !gives_part(first, roots, depth + 1)) {
                    return false;
                }
                node = second;
                continue;
            }
            case FIELD_DECL:
                // A member name with no object in a template names *this.
                return roots.has_object;
            case PARM_DECL:
                return is_root_parameter(node, roots);
            case CALL_EXPR:
                return call_gives_part(node, roots, depth);
            default:
                return false;
        }
    }
    return false;
}

// The state of the walk of the return statements of a getter.
struct PartReturns {
    PartRoots* roots = nullptr;
    bool saw_return = false;
    bool is_each_part = true;
};

tree walk_part_returns(tree* node_pointer, int* walk_subtrees, void* data) {
    tree node = *node_pointer;
    if (node == NULL_TREE || TYPE_P(node) || TREE_CODE(node) == LAMBDA_EXPR) {
        *walk_subtrees = 0;
        return NULL_TREE;
    }
    if (TREE_CODE(node) != RETURN_EXPR) {
        return NULL_TREE;
    }
    auto& walk = *static_cast<PartReturns*>(data);
    tree value = TREE_OPERAND(node, 0);
    if (value != NULL_TREE && TREE_CODE(value) == INIT_EXPR) {
        value = TREE_OPERAND(value, 1);
    }
    walk.saw_return = true;
    walk.is_each_part = walk.is_each_part && gives_part(value, *walk.roots, 0);
    return NULL_TREE;
}

// What the return statements of one function give: IS_PART is true when each
// one gives a part of a root of the function, and then CALLEES holds each
// member function that a return calls on a part and whose own returns the
// answer needs (PartRoots).
struct GetterFact {
    bool is_part = false;
    std::vector<tree> callees;
};

// The fact of the return statements of the body of FUNCTION (gives_part).
// The body is the tree before cp_genericize, or the tree of a template.  A
// function with no body in the unit and a body with no return statement give
// no part.  Complexity: linear in the body.
GetterFact read_getter(tree function) {
    GetterFact fact;
    tree body = DECL_SAVED_TREE(function);
    if (body == NULL_TREE) {
        return fact;
    }
    PartRoots roots;
    roots.has_object = DECL_LANG_SPECIFIC(function) != nullptr && DECL_OBJECT_MEMBER_FUNCTION_P(function);
    PartReturns walk;
    walk.roots = &roots;
    cp_walk_tree_without_duplicates(&body, walk_part_returns, &walk);
    fact.is_part = walk.saw_return && walk.is_each_part;
    if (fact.is_part) {
        fact.callees = std::move(roots.callees);
    }
    return fact;
}

// The fact of each function that a getter can be or can call, by DECL_UID:
// from PLUGIN_PRE_GENERICIZE for a function that is no template, because the
// walk of the end of the unit reads a lowered body, and from the walk of the
// end of the unit for the pattern of a template, which keeps its tree.  The
// trees of the callees are functions that their classes hold to the end of
// the unit.  No collection reuses a DECL_UID.
std::unordered_map<unsigned, GetterFact> getter_facts;

// True when IDENTIFIER is a name of kAccessors.  Each body asks, so the
// answer is one lookup of the identifier.
bool is_accessor_name(tree identifier) {
    static const std::unordered_set<tree> names = [] {
        std::unordered_set<tree> found;
        for (const char* name : kAccessors) {
            found.insert(get_identifier(name));
        }
        return found;
    }();
    return identifier != NULL_TREE && names.count(identifier) != 0;
}

// True when the body of FUNCTION is the tree of a template: the pattern of a
// function template, a member function of the pattern of a class template, or
// a friend that a class template defines.  The front end made no instance of
// it, so no event PLUGIN_PRE_GENERICIZE gave its fact, and the tree stays to
// the end of the unit.
bool keeps_template_tree(tree function) {
    return DECL_LANG_SPECIFIC(function) != nullptr && DECL_TEMPLATE_INFO(function) != NULL_TREE
        && DECL_USE_TEMPLATE(function) == 0;
}

// True when each return statement of FUNCTION gives a part of the object
// that the function reads, and so does each member function that a return
// calls on a part.  BUDGET is the count of the functions that the walk can
// still read: a chain of calls past the bound gives no part, and so does a
// function with no body in the unit, which fails closed.  Complexity: linear
// in the functions of the chain, at most the bound.
bool is_part_function(tree function, int& budget) {
    if (budget <= 0) {
        return false;
    }
    --budget;
    auto known = getter_facts.find(DECL_UID(function));
    if (known == getter_facts.end()) {
        // A function with no fact has no body in the unit, or it is the
        // pattern of a template.
        if (DECL_SAVED_TREE(function) == NULL_TREE || !keeps_template_tree(function)) {
            return false;
        }
        known = getter_facts.emplace(DECL_UID(function), read_getter(function)).first;
    }
    if (!known->second.is_part) {
        return false;
    }
    // The read of a callee can add a fact, which moves the facts of the map.
    std::vector<tree> const callees = known->second.callees;
    for (tree callee : callees) {
        if (!is_part_function(callee, budget)) {
            return false;
        }
    }
    return true;
}

// True when each return statement of FUNCTION, a function with a name of
// kAccessors, gives a part of the object that the function reads (the rule
// escape-doors).  A function with no body in the unit is no such getter, so
// it is a door.
bool is_part_getter(tree function) {
    int budget = kSurfaceDepth;
    return is_part_function(function, budget);
}

// True when CLASS_TYPE guards its storage (the surface): it is no aggregate,
// or it declares a public member function that hands out a raw reference or
// pointer to something other than the class itself or a public subobject of
// it.  An aggregate with no such function is a named record, and its parts
// are its interface.  A reference to a public subobject of an aggregate gives
// no access that the public member does not give.
bool guards_storage(tree class_type) {
    if (!CP_AGGREGATE_TYPE_P(class_type)) {
        return true;
    }
    for (tree member = TYPE_FIELDS(class_type); member != NULL_TREE; member = DECL_CHAIN(member)) {
        tree function = member_function(member);
        if (function == NULL_TREE || !is_public_member(function) || !DECL_OBJECT_MEMBER_FUNCTION_P(function)
            || !can_hand_out(function)) {
            continue;
        }
        tree result = TREE_TYPE(TREE_TYPE(function));
        bool is_self = result != NULL_TREE && INDIRECT_TYPE_P(result) && TREE_TYPE(result) != NULL_TREE
                    && TYPE_MAIN_VARIANT(TREE_TYPE(result)) == TYPE_MAIN_VARIANT(class_type);
        // The body of a template keeps its tree, and the body of each other
        // function gave its fact before cp_genericize.
        bool is_template_body = TREE_CODE(member) == TEMPLATE_DECL || uses_template_parms(class_type);
        bool gives_subobject = is_template_body ? returns_only_public_subobjects(function, class_type)
                                                : subobject_getters.count(static_cast<int>(DECL_UID(function))) != 0;
        if (!is_self && !gives_subobject) {
            return true;
        }
    }
    return false;
}

// Each public non-static data member of CLASS_TYPE, and each data member of
// a public anonymous member at each depth.
template <class Visit>
void each_public_field(tree class_type, Visit visit, int depth) {
    for (tree member = TYPE_FIELDS(class_type); member != NULL_TREE; member = DECL_CHAIN(member)) {
        if (TREE_CODE(member) != FIELD_DECL || DECL_ARTIFICIAL(member) || !is_public_member(member)) {
            continue;
        }
        if (DECL_NAME(member) != NULL_TREE) {
            visit(member);
        } else if (ANON_AGGR_TYPE_P(TREE_TYPE(member)) && depth < kSurfaceDepth) {
            each_public_field(TREE_TYPE(member), visit, depth + 1);
        }
    }
}

// The declarations that the using-declaration USING names (the surface): the
// declarations that the front end gives, or for a dependent scope each member
// of that name in the classes of the scope, and else in their bases.  An
// empty list tells that the rule cannot read them.
// Complexity: O(members of the classes on the chain).
void named_members(tree scope, tree name, std::vector<tree>& found, int depth);

std::vector<tree> using_targets(tree using_decl, int depth) {
    std::vector<tree> found;
    if (!DECL_DEPENDENT_P(using_decl)) {
        for (lkp_iterator target(USING_DECL_DECLS(using_decl)); target; ++target) {
            found.push_back(*target);
        }
        return found;
    }
    named_members(USING_DECL_SCOPE(using_decl), DECL_NAME(using_decl), found, depth + 1);
    return found;
}

void named_members(tree scope, tree name, std::vector<tree>& found, int depth) {
    if (depth > kSurfaceDepth) {
        return;
    }
    for (tree holder : member_classes(scope, depth + 1)) {
        std::size_t before = found.size();
        for (tree member = TYPE_FIELDS(holder); member != NULL_TREE; member = DECL_CHAIN(member)) {
            if (DECL_NAME(member) != name) {
                continue;
            }
            if (TREE_CODE(member) == USING_DECL) {
                std::vector<tree> targets = using_targets(member, depth + 1);
                found.insert(found.end(), targets.begin(), targets.end());
            } else {
                found.push_back(member);
            }
        }
        tree binfo = TYPE_BINFO(holder);
        for (unsigned index = 0; found.size() == before && binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo);
             ++index) {
            named_members(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)), name, found, depth + 1);
        }
    }
}

// The surface of a class CLASS_TYPE of a base file (the surface): its public
// data members when it guards its storage, the members of each public base
// at each depth, and the targets of each public using-declaration.  A public
// function of a class of a base file is read at its own declaration, and a
// data member of a class that guards its storage too.
void check_surface(tree class_type) {
    tree decl = TYPE_MAIN_DECL(class_type);
    Place place = decl != NULL_TREE ? base_place(DECL_SOURCE_LOCATION(decl)) : Place{};
    if (place.file == nullptr || ANON_AGGR_TYPE_P(class_type)) {
        return;
    }
    std::string owner = qualified_name(class_type);
    bool is_guarded = guards_storage(class_type);
    if (is_guarded) {
        each_public_field(
            class_type,
            [](tree field) {
                record_property(Kind::public_member, base_place(DECL_SOURCE_LOCATION(field)), qualified_name(field));
            },
            0);
    }
    // Each class is read one time, at its fewest links from CLASS_TYPE, and
    // each base edge on the path is public.  The check of a class of a base
    // file reports the doors and the unread bases beyond it, and also its data
    // members when it guards its storage.  Past such a class, the walk then
    // reads only the data members of a record, for a class that guards its
    // storage.  A public base of a class kSurfaceDepth links away is unread.
    // Complexity: linear in the classes of the surface and their base edges.
    struct Pending {
        tree type;
        bool is_past_base_class;
        int depth;  // the links from CLASS_TYPE
    };
    std::vector<Pending> pending{{class_type, false, 0}};
    std::unordered_set<tree> read{class_type};
    for (std::size_t next = 0; next < pending.size(); ++next) {
        tree binfo = TYPE_BINFO(pending[next].type);
        bool is_past_base_class = pending[next].is_past_base_class;
        int const depth = pending[next].depth;
        for (unsigned index = 0; binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
            if (BINFO_BASE_ACCESS(binfo, index) != access_public_node) {
                continue;
            }
            tree base = BINFO_TYPE(BINFO_BASE_BINFO(binfo, index));
            std::vector<tree> bases = depth < kSurfaceDepth ? member_classes(base, 0) : std::vector<tree>{};
            if (bases.empty() && !is_past_base_class) {
                record_property(Kind::unread_surface, place, owner + " : " + type_text(base));
            }
            for (tree holder : bases) {
                if (!read.insert(holder).second) {
                    continue;
                }
                bool is_base_class = in_base_file(TYPE_MAIN_DECL(holder));
                bool is_guarded_base = is_base_class && guards_storage(holder);
                if (!is_guarded_base && (is_guarded || !(is_past_base_class || is_base_class))) {
                    pending.push_back({holder, is_past_base_class || is_base_class, depth + 1});
                }
                for (tree member = TYPE_FIELDS(holder); !is_base_class && !is_past_base_class && member != NULL_TREE;
                     member = DECL_CHAIN(member)) {
                    tree function = member_function(member);
                    if (function != NULL_TREE && is_public_member(function) && can_hand_out(function)) {
                        Door door = door_of(function);
                        if (!door.entity.empty()) {
                            record_property(door.kind, place, owner + " via " + door.entity);
                        }
                    }
                }
                if (is_guarded && !is_guarded_base) {
                    each_public_field(
                        holder,
                        [&place, &owner](tree field) {
                            record_property(Kind::public_member, place, owner + " via " + qualified_name(field));
                        },
                        0);
                }
            }
        }
    }
    for (tree member = TYPE_FIELDS(class_type); member != NULL_TREE; member = DECL_CHAIN(member)) {
        bool is_member_using = TREE_CODE(member) == USING_DECL && !DECL_ARTIFICIAL(member) && is_public_member(member)
                            && !USING_DECL_TYPENAME_P(member) && DECL_NAME(member) != NULL_TREE
                            && DECL_NAME(member) != ctor_identifier;
        if (!is_member_using) {
            continue;
        }
        Place using_place = base_place(DECL_SOURCE_LOCATION(member));
        std::vector<tree> targets = using_targets(member, 0);
        if (targets.empty()) {
            record_property(Kind::unread_surface, using_place, owner + " using " + identifier_text(DECL_NAME(member)));
        }
        for (tree target : targets) {
            tree function = member_function(target);
            if (function != NULL_TREE) {
                Door door = can_hand_out(function) && !(is_public_member(function) && in_base_file(function))
                              ? door_of(function)
                              : Door{};
                if (!door.entity.empty()) {
                    record_property(door.kind, using_place, owner + " via " + door.entity);
                }
                continue;
            }
            if (TREE_CODE(target) != FIELD_DECL || DECL_ARTIFICIAL(target) || !is_guarded) {
                continue;
            }
            tree holder = DECL_CONTEXT(target);
            bool is_read_at_holder = is_public_member(target) && in_base_file(target) && holder != NULL_TREE
                                  && CLASS_TYPE_P(holder) && guards_storage(holder);
            if (!is_read_at_holder) {
                record_property(Kind::public_member, using_place, owner + " via " + qualified_name(target));
            }
        }
    }
}

// ── The rule witness-roster ─────────────────────────────────────────────

bool has_suffix(const std::string& text, const char* suffix) {
    std::size_t length = std::strlen(suffix);
    return text.size() >= length && text.compare(text.size() - length, length, suffix) == 0;
}

// True when each character of TEXT before END is a letter or an underscore,
// and a lowercase letter when IS_LOWERCASE_ONLY is true.
bool has_only_name_letters(const std::string& text, std::size_t end, bool is_lowercase_only) {
    for (std::size_t index = 0; index < end; ++index) {
        char letter = text[index];
        bool is_lowercase = letter >= 'a' && letter <= 'z';
        bool is_uppercase = letter >= 'A' && letter <= 'Z';
        if (!(letter == '_' || is_lowercase || (is_uppercase && !is_lowercase_only))) {
            return false;
        }
    }
    return true;
}

// True when NAME is a passkey type (the rulewitness-roster): lowercase
// letters and underscores that end with _key, or letters and underscores that
// end with Key.
bool is_passkey_type_name(const std::string& name) {
    if (has_suffix(name, "_key")) {
        return has_only_name_letters(name, name.size() - 4, true);
    }
    return has_suffix(name, "Key") && has_only_name_letters(name, name.size() - 3, false);
}

// The name that the code spells for TYPE, through each pointer, reference and
// array, with no template arguments, or an empty text.  An alias keeps its own
// name, as the source spells it.
std::string spelled_type_name(tree type) {
    for (int depth = 0; type != NULL_TREE && depth < kTypeDepth; ++depth) {
        if (TREE_CODE(type) == POINTER_TYPE || TREE_CODE(type) == REFERENCE_TYPE || TREE_CODE(type) == ARRAY_TYPE) {
            type = TREE_TYPE(type);
            continue;
        }
        if (TREE_CODE(type) == TEMPLATE_DECL) {
            return identifier_text(DECL_NAME(type));
        }
        if (!TYPE_P(type)) {
            return {};
        }
        tree name = TYPE_NAME(type);
        if (name != NULL_TREE && TREE_CODE(name) == TYPE_DECL) {
            name = DECL_NAME(name);
        }
        return name != NULL_TREE && TREE_CODE(name) == IDENTIFIER_NODE ? identifier_text(name) : std::string{};
    }
    return {};
}

// True when TYPE holds Result<OWNER, ...> or expected<OWNER, ...>: the type
// itself, the type that a pointer, a reference or an array holds, or a template
// argument of a class.  The first argument names OWNER, or a class with its
// NAME, and it is no pointer and no reference (holds_specialization).
bool holds_result_of(tree type, tree owner, const std::string& name) {
    auto is_result_of_owner = [owner, &name](tree, tree info) {
        tree arguments = INNERMOST_TEMPLATE_ARGS(TI_ARGS(info));
        int count = arguments != NULL_TREE ? TREE_VEC_LENGTH(arguments) : 0;
        std::string const template_name = identifier_text(DECL_NAME(TI_TEMPLATE(info)));
        if (count == 0 || (template_name != "Result" && template_name != "expected")) {
            return false;
        }
        tree first = TREE_VEC_ELT(arguments, 0);
        return first != NULL_TREE && TYPE_P(first) && !INDIRECT_TYPE_P(first)
            && (TYPE_MAIN_VARIANT(first) == owner || spelled_type_name(first) == name);
    };
    return holds_specialization(type, is_result_of_owner, 0);
}

// The door shapes of one class (the rulewitness-roster).
struct DoorShapes {
    bool is_strong = false;
    bool is_weak = false;
    bool has_closed_constructor = false;
};

// The shapes of one constructor that the code declares.  ACCESS_HOLDER is the
// declaration that holds the access of the constructor: the template of a
// constructor template, and else the constructor.
void read_constructor(tree function, tree access_holder, const std::string& name, DoorShapes& shapes) {
    if (DECL_ARTIFICIAL(function) || DECL_CLONED_FUNCTION_P(function)) {
        return;
    }
    // The rule reads the types of the function type, which each declaration
    // of the function shares.
    tree types = TYPE_ARG_TYPES(TREE_TYPE(function));
    tree parameters = types != NULL_TREE ? FUNCTION_FIRST_USER_PARMTYPE(function) : NULL_TREE;
    tree parameter_type = parameters != NULL_TREE && parameters != void_list_node ? TREE_VALUE(parameters) : NULL_TREE;
    std::string parameter_name = spelled_type_name(parameter_type);
    if (parameter_name != name && is_passkey_type_name(parameter_name)) {
        shapes.is_strong = true;
    }
    bool is_copy = parameter_type != NULL_TREE && TREE_CODE(parameter_type) == REFERENCE_TYPE && parameter_name == name;
    bool is_deleted = DECL_LANG_SPECIFIC(function) != nullptr && DECL_DELETED_FN(function);
    bool is_closed = TREE_PRIVATE(access_holder) || TREE_PROTECTED(access_holder);
    if (is_closed && !is_copy && !is_deleted) {
        shapes.has_closed_constructor = true;
    }
}

// The shapes of the members and the friends of the class MAIN_TYPE, whose
// name is NAME.  Complexity: O(members + friends).
DoorShapes door_shapes(tree main_type, const std::string& name) {
    DoorShapes shapes;
    shapes.is_strong = has_suffix(name, "_key") || has_suffix(name, "Key");
    for (tree member = TYPE_FIELDS(main_type); member != NULL_TREE; member = DECL_CHAIN(member)) {
        tree function = TREE_CODE(member) == TEMPLATE_DECL ? DECL_TEMPLATE_RESULT(member) : member;
        if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL) {
            continue;
        }
        if (DECL_CONSTRUCTOR_P(function)) {
            read_constructor(function, member, name, shapes);
        } else if (DECL_STATIC_FUNCTION_P(function) && !DECL_ARTIFICIAL(function)
                   && holds_result_of(TREE_TYPE(TREE_TYPE(function)), main_type, name)) {
            shapes.is_strong = true;
        }
    }
    for (tree entry = DECL_FRIENDLIST(TYPE_MAIN_DECL(main_type)); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
        tree friend_name = FRIEND_NAME(entry);
        if (friend_name == NULL_TREE || TREE_CODE(friend_name) != IDENTIFIER_NODE) {
            continue;
        }
        std::string text = identifier_text(friend_name);
        if (has_prefix(text, "mint_")) {
            shapes.is_strong = true;
        } else if (!IDENTIFIER_ANY_OP_P(friend_name) && text != "swap" && !has_prefix(text, "operator")) {
            shapes.is_weak = true;
        }
    }
    for (tree entry = CLASSTYPE_FRIEND_CLASSES(main_type); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
        if (TREE_VALUE(entry) != NULL_TREE && spelled_type_name(TREE_VALUE(entry)) != name) {
            shapes.is_weak = true;
        }
    }
    return shapes;
}

// The full name of the class TYPE with no template arguments: its namespaces
// and its enclosing classes.  An anonymous namespace and the function of a
// local class are no part of it.
std::string witness_class_name(tree type) {
    std::vector<std::string> parts;
    tree current = type;
    for (int depth = 0; current != NULL_TREE && current != global_namespace && depth < kTypeDepth; ++depth) {
        if (TYPE_P(current)) {
            tree main_type = TYPE_MAIN_VARIANT(current);
            tree decl = TYPE_NAME(main_type);
            if (decl == NULL_TREE || TREE_CODE(decl) != TYPE_DECL) {
                break;
            }
            parts.push_back(identifier_text(DECL_NAME(decl)));
            current = CP_TYPE_CONTEXT(main_type);
        } else if (TREE_CODE(current) == NAMESPACE_DECL) {
            if (DECL_NAME(current) != NULL_TREE) {
                parts.push_back(identifier_text(DECL_NAME(current)));
            }
            current = CP_DECL_CONTEXT(current);
        } else if (DECL_P(current)) {
            current = CP_DECL_CONTEXT(current);
        } else {
            break;
        }
    }
    std::string joined;
    for (auto part = parts.rbegin(); part != parts.rend(); ++part) {
        joined += joined.empty() ? *part : "::" + *part;
    }
    return joined;
}

// A class of a base file with a door shape and no witness row (the rule
// witness-roster).
void check_witness(tree type) {
    tree main_type = TYPE_MAIN_VARIANT(type);
    tree decl = TYPE_MAIN_DECL(main_type);
    bool is_named_class = TREE_CODE(main_type) == RECORD_TYPE && CLASS_TYPE_P(main_type) && !LAMBDA_TYPE_P(main_type)
                       && decl != NULL_TREE && DECL_NAME(decl) != NULL_TREE && !IDENTIFIER_ANON_P(DECL_NAME(decl));
    if (!is_named_class || !COMPLETE_TYPE_P(main_type)) {
        return;
    }
    Place place = base_place(DECL_SOURCE_LOCATION(decl));
    if (place.file == nullptr) {
        return;
    }
    DoorShapes shapes = door_shapes(main_type, identifier_text(DECL_NAME(decl)));
    if (!shapes.is_strong && !(shapes.is_weak && shapes.has_closed_constructor)) {
        return;
    }
    std::string name = witness_class_name(main_type);
    load_local_rows_of(decl);
    if (state.table.witnesses.count(name) == 0) {
        record_property(Kind::unrostered_witness, place, name);
    }
}

// PLUGIN_FINISH_TYPE: a local class, which no namespace walk reaches.
void on_finish_witness_type(void* gcc_data, void*) {
    tree type = static_cast<tree>(gcc_data);
    if (type != NULL_TREE && type != error_mark_node && CLASS_TYPE_P(type) && LOCAL_CLASS_P(type)) {
        check_witness(type);
    }
}

// ── The rule stub-discipline ────────────────────────────────────────────

constexpr const char kStubPrefix[] = "CRUCIBLE_STUB:";

// True when DECL is an honesty marker: a constexpr bool whose name ends with
// _implemented, _attached or _ready, with the value false.
bool is_honesty_marker(tree decl) {
    if (!VAR_P(decl) || !DECL_DECLARED_CONSTEXPR_P(decl) || DECL_NAME(decl) == NULL_TREE
        || TYPE_MAIN_VARIANT(TREE_TYPE(decl)) != boolean_type_node) {
        return false;
    }
    tree initial = DECL_INITIAL(decl);
    if (initial == NULL_TREE || TREE_CODE(initial) != INTEGER_CST || !integer_zerop(initial)) {
        return false;
    }
    std::string name = identifier_text(DECL_NAME(decl));
    for (const char* suffix : {"_implemented", "_attached", "_ready"}) {
        // A name that is only the suffix is no marker.
        if (name.size() > std::strlen(suffix) && has_suffix(name, suffix)) {
            return true;
        }
    }
    return false;
}

// True when DECL has the attribute deprecated with a reason that starts with
// CRUCIBLE_STUB:.
bool has_stub_deprecation(tree decl) {
    tree attribute = lookup_attribute("deprecated", DECL_ATTRIBUTES(decl));
    tree arguments = attribute != NULL_TREE ? TREE_VALUE(attribute) : NULL_TREE;
    tree reason = arguments != NULL_TREE ? TREE_VALUE(arguments) : NULL_TREE;
    return reason != NULL_TREE && TREE_CODE(reason) == STRING_CST
        && static_cast<std::size_t>(TREE_STRING_LENGTH(reason)) > sizeof(kStubPrefix) - 1
        && std::memcmp(TREE_STRING_POINTER(reason), kStubPrefix, sizeof(kStubPrefix) - 1) == 0;
}

// The first honesty marker and the first stub deprecation of one file.
struct StubFile {
    Place marker;
    std::string marker_entity;
    Place deprecation;
    std::string deprecation_entity;
};

bool is_before(const Place& place, const Place& than) {
    return than.file == nullptr || place.line < than.line || (place.line == than.line && place.column < than.column);
}

// Keeps PLACE with ENTITY as the first marker or the first deprecation of its
// file.
using StubFiles = std::unordered_map<const FileEntry*, StubFile>;

void note_stub(StubFiles& stubs, const Place& place, const std::string& entity, bool is_marker) {
    if (place.file == nullptr) {
        return;
    }
    StubFile& file = stubs[place.file];
    Place& held = is_marker ? file.marker : file.deprecation;
    if (is_before(place, held)) {
        held = place;
        (is_marker ? file.marker_entity : file.deprecation_entity) = entity;
    }
}

// The stub deprecations of the unit, by file, and each declaration that
// PLUGIN_FINISH_DECL noted.  A definition of a function in a different file,
// such as a source file that defines a function of a header, moves the
// location of the function there.  The deprecation then counts at the place
// of the declaration that PLUGIN_FINISH_DECL saw, and the walk does not note
// the function again.
StubFiles stub_files;
std::unordered_set<unsigned> noted_stubs;

void on_finish_stub_declaration(void* gcc_data, void*) {
    tree decl = static_cast<tree>(gcc_data);
    if (decl == NULL_TREE || (TREE_CODE(decl) != FUNCTION_DECL && !VAR_P(decl)) || !has_stub_deprecation(decl)) {
        return;
    }
    Place place = property_place(DECL_SOURCE_LOCATION(decl));
    if (place.file != nullptr && noted_stubs.insert(DECL_UID(decl)).second) {
        note_stub(stub_files, place, TREE_CODE(decl) == FUNCTION_DECL ? function_signature(decl) : qualified_name(decl),
                  false);
    }
}

// The finding of each file with a marker and no deprecation, and of each file
// with a deprecation and no marker (the rulestub-discipline), in the
// sequence of the paths.
void report_stubs(const StubFiles& stubs) {
    std::vector<const StubFile*> files;
    for (const auto& entry : stubs) {
        files.push_back(&entry.second);
    }
    std::sort(files.begin(), files.end(), [](const StubFile* left, const StubFile* right) {
        const Place& left_place = left->marker.file != nullptr ? left->marker : left->deprecation;
        const Place& right_place = right->marker.file != nullptr ? right->marker : right->deprecation;
        return left_place.file->relative < right_place.file->relative;
    });
    for (const StubFile* stub : files) {
        if (stub->marker.file != nullptr && stub->deprecation.file == nullptr) {
            record_property(Kind::marker_without_stub, stub->marker, stub->marker_entity);
        }
        if (stub->deprecation.file != nullptr && stub->marker.file == nullptr) {
            record_property(Kind::stub_without_marker, stub->deprecation, stub->deprecation_entity);
        }
    }
}

// ── The rule process-wide-state ─────────────────────────────────────────

// The deepest nest of blocks that the scan of a body reads.
constexpr int kBlockDepth = 256;

// True when DECL, or a function or a class that holds it, is an implicit or
// an explicit instantiation.  A pattern, a member of a class template and a
// lambda in a template are no instantiation, although their template
// information makes is_in_instantiation say so (InstanceTest::instance).
bool is_from_instantiation(tree decl) { return is_held_by_instance(decl, InstanceTest::instance); }

bool has_process_wide_marker(tree decl) {
    return lookup_attribute("quarantine", "process_wide", DECL_ATTRIBUTES(decl)) != NULL_TREE;
}

// The directories whose code goes into the libraries: the scope of the rule
// process-wide-state.  A test or a bench program has one copy of each object.
constexpr const char* kLibraryDirectories[] = {"include/", "src/", "vessel/"};

// The place at LOCATION when the rule process-wide-state reads its file, or
// an empty place.
Place library_place(location_t location) { return place_under(location, kLibraryDirectories); }

// True when TYPE holds a mutable data member: a member of the class, of a
// base or of a member by value, at each depth, also through the element of an
// array and through a type argument that an owner of the base holds
// (held_owner_arguments), such as the payload of a cell.  A const object of
// such a type can change through that member.  A reference or a pointer names
// no part of the object, so the walk does not follow it.  VISITED holds each
// class that the walk read, so a class is read one time.  Complexity: linear
// in the classes and the members that the type reaches, times the scan of
// VISITED, to the depth kTypeDepth.
bool holds_mutable_member(tree type, std::vector<tree>& visited, int depth) {
    while (type != NULL_TREE && TREE_CODE(type) == ARRAY_TYPE) {
        type = TREE_TYPE(type);
    }
    if (type == NULL_TREE || type == error_mark_node || !CLASS_TYPE_P(type) || depth > kTypeDepth) {
        return false;
    }
    type = TYPE_MAIN_VARIANT(type);
    if (!COMPLETE_TYPE_P(type) || std::find(visited.begin(), visited.end(), type) != visited.end()) {
        return false;
    }
    visited.push_back(type);
    bool is_held = false;
    visit_owned_arguments(type, held_owner_arguments(type), [&](tree argument) {
        is_held = is_held || holds_mutable_member(argument, visited, depth + 1);
    });
    if (is_held) {
        return true;
    }
    tree binfo = TYPE_BINFO(type);
    for (unsigned index = 0; binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        if (holds_mutable_member(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)), visited, depth + 1)) {
            return true;
        }
    }
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) == FIELD_DECL
            && (DECL_MUTABLE_P(field) || holds_mutable_member(TREE_TYPE(field), visited, depth + 1))) {
            return true;
        }
    }
    return false;
}

// True when DECL is a variable with static or thread storage duration that
// can change: not constexpr, not const and no reference, or a constexpr or
// const variable whose type holds a mutable data member (holds_mutable_member).
bool is_changeable_static(tree decl) {
    if (!VAR_P(decl) || DECL_ARTIFICIAL(decl)) {
        return false;
    }
    tree type = TREE_TYPE(decl);
    if (type == NULL_TREE || type == error_mark_node || TYPE_REF_P(type)) {
        return false;
    }
    duration_kind duration = decl_storage_duration(decl);
    if (duration != dk_static && duration != dk_thread) {
        return false;
    }
    if (!DECL_DECLARED_CONSTEXPR_P(decl) && !CP_TYPE_CONST_P(type)) {
        return true;
    }
    std::vector<tree> visited;
    return holds_mutable_member(type, visited, 0);
}

// True when the variable DECL is a definition: a static data member that is
// inline or that the unit defines out of its class, and each other variable
// that is no extern declaration with no initializer.
bool is_object_definition(tree decl) {
    if (DECL_VAR_DECLARED_INLINE_P(decl)) {
        return true;
    }
    if (DECL_CLASS_SCOPE_P(decl)) {
        return !DECL_IN_AGGR_P(decl);
    }
    return DECL_INITIAL(decl) != NULL_TREE || !DECL_THIS_EXTERN(decl);
}

// True when the function FUNCTION is a part of a template: a pattern, a
// member of a class template, or a lambda in a template.  PROCESSING is the
// value of processing_template_decl when the parser completed the body.
bool is_templated_function(tree function, bool is_processing) {
    if (is_processing) {
        return true;
    }
    if (DECL_LANG_SPECIFIC(function) == nullptr || DECL_TEMPLATE_INFO(function) == NULL_TREE
        || DECL_TEMPLOID_INSTANTIATION(function)) {
        return false;
    }
    return !DECL_TEMPLATE_SPECIALIZATION(function) || uses_template_parms(DECL_TI_ARGS(function));
}

// The marked object at PLACE with ENTITY, whose marker is on HOLDER: the
// variable, or the function that holds a static local.  The marker makes the
// object one for each process only on an inline holder with external linkage
// outside a template.
void check_marker_faults(tree holder, bool is_variable, bool is_templated, const Place& place,
                         const std::string& entity) {
    if (is_templated) {
        record_property(Kind::marker_in_template, place, entity);
    }
    // GCC refuses the attribute visibility of the marker on each other
    // declaration with internal linkage (-Wattributes, an error of each build).
    if (decl_anon_ns_mem_p(holder)) {
        record_property(Kind::marker_internal_linkage, place, entity);
    }
    bool is_inline = is_variable ? DECL_VAR_DECLARED_INLINE_P(holder)
                                 : DECL_DECLARED_INLINE_P(holder) || DECL_DECLARED_CONSTEXPR_P(holder)
                                       || DECL_IMMEDIATE_FUNCTION_P(holder);
    if (!is_inline) {
        record_property(Kind::marker_not_inline, place, entity);
    }
}

// A variable at namespace scope or a static data member (the rule
// process-wide-state).  IS_TEMPLATED is true for a variable of a template.
void check_process_wide_variable(tree decl, bool is_templated) {
    bool is_marked = has_process_wide_marker(decl);
    bool is_object = is_changeable_static(decl) && is_object_definition(decl);
    if (!is_marked && !is_object) {
        return;
    }
    Place place = library_place(DECL_SOURCE_LOCATION(decl));
    if (place.file == nullptr) {
        return;
    }
    std::string entity = qualified_name(decl);
    if (!is_object) {
        record_property(Kind::marker_without_object, place, entity);
    } else if (!is_marked) {
        record_property(Kind::unmarked_static, place, entity);
    } else {
        check_marker_faults(decl, true, is_templated, place, entity);
    }
}

// The three walks of the static kinds: the walk of a class that states
// thread_bound{} (the thread-bound statics), the walk of a class with the
// annotation loan_key_mark{} through each path that is not const (the
// loan-key statics), and the walk of an owner of the base with an end through
// each path that is not const (the owner statics).
enum class StaticWalk : std::uint8_t {
    thread_bound,
    loan_key,
    owner,
};

// The answers of each walk (ReachWalk).
ReachAnswers thread_bound_classes;
ReachAnswers loan_key_classes;
ReachAnswers base_owner_classes;

// True for a class of the namespace foundation or fixy (the owner statics).
bool is_base_namespace_class(tree type) {
    static tree const foundation = get_identifier("foundation");
    static tree const fixy = get_identifier("fixy");
    tree const top = top_namespace(TYPE_MAIN_DECL(type));
    return top != NULL_TREE && top != global_namespace && (DECL_NAME(top) == foundation || DECL_NAME(top) == fixy);
}

// True for an owner of the base with an end: a class of the namespace
// foundation or fixy whose end runs code, such as the release of its
// storage, the end of its elements or the release of a resource (the owner
// statics).  A holder of elements with no end, such as a FixedArray of int,
// keeps its storage in its own bytes, so a replace of it frees nothing.
bool is_base_owner_with_end(tree type) { return TYPE_HAS_NONTRIVIAL_DESTRUCTOR(type) && is_base_namespace_class(type); }

bool reaches_static_mark(tree type, StaticWalk kind, ReachWalk& walk, int depth);
bool has_shallow_const(tree type);

// True when the class TYPE is a specialization of a class template, which has
// type arguments of its own.  A closure and a class that a class template only
// nests have none.
bool is_primary_specialization(tree type) {
    if (!CLASS_TYPE_P(type) || LAMBDA_TYPE_P(type)) {
        return false;
    }
    tree info = CLASSTYPE_TEMPLATE_INFO(type);
    return info != NULL_TREE && TREE_CODE(TI_TEMPLATE(info)) == TEMPLATE_DECL && PRIMARY_TEMPLATE_P(TI_TEMPLATE(info));
}

// True when a const object of TYPE reaches a class of the mark of KIND
// through a part that the const object still writes (the loan-key statics,
// the owner statics): a borrow of the base, a mutable data member, and the
// target of a pointer or a reference member of a class outside the base.
// Each other part by value is const too: a member, a base, an element and an
// owned type argument.  A class of the base keeps its storage behind its own
// pointers, and a const owner of the base lends no writer, so the walk does
// not follow such a pointer.  The walk of a part that the object writes is a
// part of the walk WALK of the caller, at the depth of the caller, so a class
// that reaches its own const form meets itself on the path of WALK, and the
// walk ends.  VISITED holds each class that this walk of the const parts read.
// Complexity: linear in the classes and the members that the type reaches by
// value, times the scan of VISITED, plus the walk of each part that the
// object writes.
bool reaches_through_const(tree type, StaticWalk kind, ReachWalk& walk, std::vector<tree>& visited, int depth) {
    type = type != NULL_TREE ? strip_array_types(type) : NULL_TREE;
    if (type == NULL_TREE || type == error_mark_node || !CLASS_TYPE_P(type)) {
        return false;
    }
    if (depth > kTypeDepth) {
        walk.reach_unread_part();
        return false;
    }
    if (has_shallow_const(type)) {
        return reaches_static_mark(type, kind, walk, depth);
    }
    type = TYPE_MAIN_VARIANT(type);
    if (!COMPLETE_TYPE_P(type) || std::find(visited.begin(), visited.end(), type) != visited.end()) {
        return false;
    }
    visited.push_back(type);
    bool const is_base_class = is_base_namespace_class(type);
    bool is_held = false;
    visit_owned_arguments(type, held_owner_arguments(type), [&](tree argument) {
        is_held = is_held || reaches_through_const(argument, kind, walk, visited, depth + 1);
    });
    tree binfo = TYPE_BINFO(type);
    for (unsigned index = 0; !is_held && binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        is_held = reaches_through_const(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)), kind, walk, visited, depth + 1);
    }
    for (tree field = TYPE_FIELDS(type); !is_held && field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) != FIELD_DECL || DECL_FIELD_IS_BASE(field)) {
            continue;
        }
        tree const field_type = TREE_TYPE(field);
        bool const is_written =
            DECL_MUTABLE_P(field) || (!is_base_class && INDIRECT_TYPE_P(strip_array_types(field_type)));
        is_held = is_written ? reaches_static_mark(field_type, kind, walk, depth + 1)
                             : reaches_through_const(field_type, kind, walk, visited, depth + 1);
    }
    return is_held;
}

// True when the const of TYPE is shallow: a pointer, and a borrow of the base,
// a class that states refers, refers_unique or refers_deep of
// foundation/Transfer.h, such as a Ref or a View.  A const one still writes its
// target, and the target keeps its own const (the loan-key statics).
bool has_shallow_const(tree type) {
    static tree const transfer = get_identifier("transfer");
    static tree const borrow_marks[] = {
        get_identifier("refers"),
        get_identifier("refers_unique"),
        get_identifier("refers_deep"),
    };
    if (TREE_CODE(type) == POINTER_TYPE) {
        return true;
    }
    tree main = TYPE_MAIN_VARIANT(type);
    if (!CLASS_TYPE_P(main)) {
        return false;
    }
    bool is_borrow = false;
    for (tree mark : borrow_marks) {
        is_borrow = is_borrow || carries_base_annotation(TYPE_ATTRIBUTES(main), mark, transfer);
    }
    return is_borrow;
}

// True when TYPE holds a class of the mark of KIND (the thread-bound statics,
// the loan-key statics, the owner statics), in the walk WALK of
// holds_static_mark.  An incomplete class is read in no part.
bool reaches_static_mark(tree type, StaticWalk kind, ReachWalk& walk, int depth) {
    static tree const thread_bound = get_identifier("thread_bound");
    static tree const no_static_storage = get_identifier("no_static_storage");
    static tree const transfer = get_identifier("transfer");
    static tree const loan_key_mark = get_identifier("loan_key_mark");
    static tree const core = get_identifier("core");
    static tree const payload_cell = get_identifier("payload_cell");
    static tree const sendable = get_identifier("sendable");
    static tree const not_sendable = get_identifier("not_sendable");
    // The walk of the owners reads the parts as the walk of the keys does.
    bool const is_key_walk = kind != StaticWalk::thread_bound;
    if (depth > kTypeDepth) {
        walk.reach_unread_part();
        return false;
    }
    // A reference and an array reach their element in each walk, and a
    // pointer reaches it in the walk of the keys.  The const of a pointer and
    // of a Ref is shallow: a const one still writes its target.  Each other
    // const part reaches a key or an owner only through a part that a const
    // object still writes (reaches_through_const).
    for (int step = 0; type != NULL_TREE && type != error_mark_node && step < kTypeDepth; ++step) {
        if (is_key_walk && TYPE_READONLY(type) && !has_shallow_const(type)) {
            std::vector<tree> visited;
            return reaches_through_const(type, kind, walk, visited, depth);
        }
        bool const is_reached = TREE_CODE(type) == REFERENCE_TYPE || TREE_CODE(type) == ARRAY_TYPE
                             || (is_key_walk && TREE_CODE(type) == POINTER_TYPE);
        if (!is_reached) {
            break;
        }
        type = TREE_TYPE(type);
    }
    if (type == NULL_TREE || type == error_mark_node) {
        return false;
    }
    type = TYPE_MAIN_VARIANT(type);
    if (!CLASS_TYPE_P(type)) {
        return false;
    }
    ReachWalk::Step const step = walk.enter(type);
    if (step != ReachWalk::Step::read) {
        return step == ReachWalk::Step::yes;
    }
    bool is_held = false;
    switch (kind) {
        case StaticWalk::thread_bound:
            is_held = carries_base_annotation(TYPE_ATTRIBUTES(type), thread_bound, transfer)
                   || carries_base_annotation(TYPE_ATTRIBUTES(type), no_static_storage, transfer);
            break;
        case StaticWalk::loan_key:
            is_held = carries_base_annotation(TYPE_ATTRIBUTES(type), loan_key_mark, core);
            break;
        case StaticWalk::owner:
            is_held = is_base_owner_with_end(type);
            break;
    }
    tree binfo = TYPE_BINFO(type);
    for (unsigned index = 0; !is_held && binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        is_held = reaches_static_mark(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)), kind, walk, depth + 1);
    }
    for (tree field = TYPE_FIELDS(type); !is_held && field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) == FIELD_DECL) {
            is_held = reaches_static_mark(TREE_TYPE(field), kind, walk, depth + 1);
        }
    }
    // A class that holds the object of its first type argument in its own bytes
    // states payload_cell{}, as an Option does, and an owner states each argument
    // that it owns, as a Box does.  A class that refers to an object behind a
    // pointer states a refers mark, and the walk reaches the target of the mark:
    // the type that its statement names, or else its first type argument
    // (borrow_target of plugin.cpp).  The walk of the keys and the owners reads no
    // other type argument: it can be a brand or a tag, which names no object.  The
    // walk also reads the members, so it reads the owned arguments of a class
    // outside the base too: the mark only adds a reach.
    OwnedPositions owned = owned_positions(type);
    bool const is_owner_stated = owned.is_stated;
    tree target = NULL_TREE;
    if (!owned.is_stated) {
        if (carries_base_annotation(TYPE_ATTRIBUTES(type), payload_cell, transfer)) {
            owned = OwnedPositions::first();
        } else {
            target = borrow_target(type);
        }
    }
    // The thread-bound walk reads the type arguments as rules 5, 6 and 8 of
    // foundation/Transfer.h do.  A specialization that states no mark of an
    // owner, a cell or a borrow can keep a value of each type argument in its
    // bytes, so each type argument counts.  The base trusts by_arguments only on
    // a class of the base, so each type argument of a class outside the base
    // with that mark counts too.  A class that states sendable{} or
    // not_sendable{} states its move by itself, and the base reads no argument
    // of it, as the brand of the branded source of a context.
    if (kind == StaticWalk::thread_bound && is_primary_specialization(type)
        && !carries_base_annotation(TYPE_ATTRIBUTES(type), sendable, transfer)
        && !carries_base_annotation(TYPE_ATTRIBUTES(type), not_sendable, transfer)) {
        bool const is_unmarked = !owned.is_stated && target == NULL_TREE;
        bool const is_owner_outside_base = is_owner_stated && !is_base_namespace_class(type);
        if (is_unmarked || is_owner_outside_base) {
            owned = OwnedPositions::each();
        }
    }
    if (!is_held) {
        visit_owned_arguments(type, owned, [&](tree argument) {
            is_held = is_held || reaches_static_mark(argument, kind, walk, depth + 1);
        });
    }
    if (!is_held && target != NULL_TREE) {
        is_held = reaches_static_mark(target, kind, walk, depth + 1);
    }
    return walk.leave(type, is_held);
}

// True when TYPE holds a class of the mark of KIND (the thread-bound statics,
// the loan-key statics, the owner statics).  Complexity: linear in the classes
// that the type reaches (ReachWalk).
bool holds_static_mark(tree type, StaticWalk kind) {
    ReachAnswers& answers = kind == StaticWalk::loan_key ? loan_key_classes
                          : kind == StaticWalk::owner    ? base_owner_classes
                                                         : thread_bound_classes;
    ReachWalk walk(answers);
    return reaches_static_mark(type, kind, walk, 0);
}

// The type of DECL when it is a variable with static or thread storage
// duration whose type depends on no template parameter, or null.
tree static_object_type(tree decl) {
    if (!VAR_P(decl) || DECL_ARTIFICIAL(decl)) {
        return NULL_TREE;
    }
    duration_kind const duration = decl_storage_duration(decl);
    if (duration != dk_static && duration != dk_thread) {
        return NULL_TREE;
    }
    tree type = TREE_TYPE(decl);
    return type == NULL_TREE || type == error_mark_node || uses_template_parms(type) ? NULL_TREE : type;
}

std::string holder_name(tree function);
tree holder_function(tree function);

// True when the marker CRUCIBLE_PROCESS_WIDE states the object DECL in a file
// that the rule process-wide-state reads: on the variable, or on the function
// that holds it as a static local.  The marker of such an object has no ledger
// row, and a reviewer gives it.  On an object that holds an owner of the base
// with an end, the marker claims that no function that a body can call ends or
// replaces that owner while a frame of the owner lends it
// (include/foundation/Platform.h).
bool is_marked_process_wide(tree decl) {
    if (library_place(DECL_SOURCE_LOCATION(decl)).file == nullptr) {
        return false;
    }
    if (has_process_wide_marker(decl)) {
        return true;
    }
    tree const context = DECL_CONTEXT(decl);
    tree const holder =
        context != NULL_TREE && TREE_CODE(context) == FUNCTION_DECL ? holder_function(context) : NULL_TREE;
    return holder != NULL_TREE && has_process_wide_marker(holder);
}

// The loan-key statics and the owner statics of the variable DECL of the type
// TYPE.  A body with no capture reaches DECL, so a key or a keyed owner that
// DECL reaches lets the body open a second frame of an owner, and an owner of
// the base with an end that DECL reaches lets the body end or replace the
// owner while a frame of it lends it.  The owner statics read the files
// outside the base only, and no object that the marker CRUCIBLE_PROCESS_WIDE
// states (is_marked_process_wide).  The two give one line of the kind
// loan-key-static at PLACE.
void check_loan_key_reach(tree decl, tree type, const Place& place, const std::string& entity) {
    bool const reads_owners = place.file_class == FileClass::quarantined && !is_marked_process_wide(decl);
    if (holds_static_mark(type, StaticWalk::loan_key) || (reads_owners && holds_static_mark(type, StaticWalk::owner))) {
        record_property(Kind::loan_key_static, place, entity);
    }
}

// A variable with static storage duration whose type holds a class that
// states thread_bound{}, and a variable with static or thread storage
// duration whose type reaches a loan key, a keyed owner or an owner of the
// base with an end (the thread-bound statics, the loan-key statics, the owner
// statics), or holds a linear sum, a linear value or a borrow (the statics of
// a linear sum, the statics of a linear value, the statics of a borrow).
// ENTITY names it, and PLACE is the place of the lines of this family.
void check_static_reach(tree decl, const Place& place, const std::string& entity) {
    note_function_values(decl);
    tree const type = static_object_type(decl);
    if (type == NULL_TREE) {
        return;
    }
    if (decl_storage_duration(decl) == dk_static && holds_static_mark(type, StaticWalk::thread_bound)) {
        record_property(Kind::thread_bound_static, place, entity);
    }
    check_loan_key_reach(decl, type, place, entity);
    check_static_linear_sum(decl, entity);
    check_static_linear_value(decl, entity);
    check_static_borrow(decl, entity);
}

// The place of the variable DECL of an instance of a template: the place of
// its pattern, in a quarantined file and in a base file.  A base file counts
// in each unit that makes the instance, because the sentinel unit of the file
// can make no instance with the same argument.
Place instance_place(tree decl) {
    Place const place = place_of(DECL_SOURCE_LOCATION(decl), Scope::quarantine);
    bool const is_read = place.file_class == FileClass::quarantined || place.file_class == FileClass::base;
    return place.file != nullptr && is_read ? place : Place{};
}

// A variable with static or thread storage duration of an instance of a
// template: a static local of an instance of a function template, a static
// data member of an instance of a class template, and an instance of a
// variable template (the static kinds).  The walk of the pattern cannot read a
// type that depends on a parameter, and it reads no static data member of a
// class template and no variable template.  PLUGIN_FINISH_DECL gives each such
// variable when the front end makes the instance, and each static kind reads
// it (check_static_reach).  Two instances of one pattern have one place, so
// they give one line of a kind.  An object of a number or of an enumeration
// holds no class, and most instances are such a constant of a trait, so the
// check ends there before it reads a place or makes a name.
void check_instance_static(tree decl) {
    if (!VAR_P(decl) || DECL_ARTIFICIAL(decl)) {
        return;
    }
    tree const type = TREE_TYPE(decl);
    tree const element = type != NULL_TREE && type != error_mark_node ? strip_array_types(type) : NULL_TREE;
    if (element == NULL_TREE || INTEGRAL_OR_ENUMERATION_TYPE_P(element) || SCALAR_FLOAT_TYPE_P(element)) {
        return;
    }
    if (!is_from_instantiation(decl) || static_object_type(decl) == NULL_TREE) {
        return;
    }
    Place const place = instance_place(decl);
    if (place.file == nullptr) {
        return;
    }
    tree const context = DECL_CONTEXT(decl);
    std::string entity = context != NULL_TREE && TREE_CODE(context) == FUNCTION_DECL
                           ? holder_name(context) + "::" + simple_name(decl)
                           : qualified_name(decl);
    check_or_wait({decl}, [decl, place, entity = std::move(entity)] { check_static_reach(decl, place, entity); });
}

void on_finish_instance_static(void* gcc_data, void*) { check_instance_static(static_cast<tree>(gcc_data)); }

// Each static and thread_local local of the blocks from BLOCK on, and of
// their subblocks, in the sequence of the blocks.  An extern declaration of a
// block names no local.  Complexity: O(blocks and declarations of the body).
void collect_static_locals(tree block, std::vector<tree>& statics, int depth) {
    for (; block != NULL_TREE && depth < kBlockDepth; block = BLOCK_CHAIN(block)) {
        for (tree decl = BLOCK_VARS(block); decl != NULL_TREE; decl = DECL_CHAIN(decl)) {
            if (VAR_P(decl) && !DECL_THIS_EXTERN(decl) && decl_storage_duration(decl) != dk_auto) {
                statics.push_back(decl);
            }
        }
        collect_static_locals(BLOCK_SUBBLOCKS(block), statics, depth + 1);
    }
}

// The function that holds the static locals of FUNCTION: the function itself,
// or the function that holds a lambda.  Null for a lambda outside each
// function.
tree holder_function(tree function) {
    tree current = function;
    for (int depth = 0; current != NULL_TREE && depth < kTypeDepth; ++depth) {
        if (TREE_CODE(current) != FUNCTION_DECL || !LAMBDA_FUNCTION_P(current)) {
            break;
        }
        tree closure = DECL_CONTEXT(current);
        current = closure != NULL_TREE && TYPE_P(closure) ? CP_TYPE_CONTEXT(closure) : NULL_TREE;
    }
    return current != NULL_TREE && TREE_CODE(current) == FUNCTION_DECL ? current : NULL_TREE;
}

// The name of the function that holds the static locals of FUNCTION
// (holder_function), or of FUNCTION when no function holds it.
std::string holder_name(tree function) {
    tree const holder = holder_function(function);
    return qualified_name(holder != NULL_TREE ? holder : function) + "()";
}

// The functions that hold a static local in this unit, by DECL_UID.
std::unordered_set<unsigned> holders_with_object;

// The static locals of the body of FUNCTION, at the end of its parse: each
// static and thread_local local for the static kinds (check_static_reach),
// and each such local that can change for the rule process-wide-state.  A
// local whose type reaches an incomplete class waits for the end of the unit
// (the waiting checks).  The function that holds the static locals of a
// lambda gives their marker and holds them (holder_function), as it gives
// their entity.
void check_static_locals(tree function, bool is_processing) {
    tree body = DECL_INITIAL(function);
    if (body == NULL_TREE || TREE_CODE(body) != BLOCK) {
        return;
    }
    std::vector<tree> statics;
    collect_static_locals(body, statics, 0);
    if (statics.empty()) {
        return;
    }
    std::string const prefix = holder_name(function);
    std::vector<tree> objects;
    for (tree decl : statics) {
        check_or_wait({decl}, [decl, entity = prefix + "::" + simple_name(decl)] {
            check_static_reach(decl, property_place(DECL_SOURCE_LOCATION(decl)), entity);
        });
        if (is_changeable_static(decl)) {
            objects.push_back(decl);
        }
    }
    if (objects.empty()) {
        return;
    }
    tree const holder = holder_function(function);
    tree const marked = holder != NULL_TREE ? holder : function;
    holders_with_object.insert(DECL_UID(marked));
    bool is_marked = has_process_wide_marker(marked);
    bool is_templated = is_marked && is_templated_function(marked, is_processing);
    for (tree decl : objects) {
        Place place = library_place(DECL_SOURCE_LOCATION(decl));
        if (place.file == nullptr) {
            continue;
        }
        std::string entity = prefix + "::" + simple_name(decl);
        if (!is_marked) {
            record_property(Kind::unmarked_static, place, entity);
        } else {
            check_marker_faults(marked, false, is_templated, place, entity);
        }
    }
}

// A marked function that holds no static local in this unit (the rule
// process-wide-state).  The walk asks at the end of the parse, after each
// body.
void check_marked_function(tree function) {
    if (holders_with_object.count(DECL_UID(function)) != 0) {
        return;
    }
    record_property(Kind::marker_without_object, library_place(DECL_SOURCE_LOCATION(function)),
                    qualified_name(function) + "()");
}

// ── The rule lifetime-twin ──────────────────────────────────────────────

// One claim of a parameter, with its function: a parameter that
// CRUCIBLE_LIFETIMEBOUND marks (the kind missing-twin), or a parameter by a
// const reference that a return of its function borrows, with no mark (the
// borrowed parameters).  A root keeps each tree of a claim to the end of the
// parse (the collections of plugin.h): the bindings of its scope keep a
// function that is no instance and a pattern, the body of the function that
// declares its class keeps a member of a local class, the specialization
// tables of pt.cc keep an instance, and the type of the function keeps the
// type of the parameter.  A function of the kind missing-twin is no instance.
// The walk of the end of the parse reads each claim.
struct ParameterClaim {
    tree function = NULL_TREE;
    tree pattern = NULL_TREE;  // the pattern of an instance, or the function itself
    int index = 0;
    int arity = 0;  // the parameters that the function spells
    tree core_type = NULL_TREE;  // the type of the parameter, with no reference
    Place place;
    std::string entity;
};

// The claim of each place of a parameter.  A place with no file keeps a claim
// with no function, so the parameter makes no second claim.
using ParameterClaims = std::unordered_map<location_t, ParameterClaim>;

// The claims of CLAIMS that have a function, in the sequence of their places.
// Complexity: O(c log c) for c claims.
std::vector<const ParameterClaim*> claims_by_place(const ParameterClaims& claims) {
    std::vector<const ParameterClaim*> sorted;
    for (const auto& entry : claims) {
        if (entry.second.function != NULL_TREE) {
            sorted.push_back(&entry.second);
        }
    }
    std::sort(sorted.begin(), sorted.end(), [](const ParameterClaim* left, const ParameterClaim* right) {
        if (left->place.file != right->place.file) {
            return left->place.file->relative < right->place.file->relative;
        }
        return left->place.line != right->place.line ? left->place.line < right->place.line
                                                     : left->place.column < right->place.column;
    });
    return sorted;
}

// The places of the parameters that the attribute marks, the first and the
// last of them, and the claim of each place.
std::unordered_set<location_t> lifetime_bound_parameters;
location_t first_lifetime_bound = UNKNOWN_LOCATION;
location_t last_lifetime_bound = UNKNOWN_LOCATION;
ParameterClaims lifetime_claims;

// The number of the parameters of FUNCTION that the code spells: no this
// and no other artificial parameter.  A pack counts as one.
int user_arity(tree function) {
    int count = 0;
    for (tree type = FUNCTION_FIRST_USER_PARMTYPE(function); type != NULL_TREE && type != void_list_node;
         type = TREE_CHAIN(type)) {
        ++count;
    }
    return count;
}

// The function_signature of FUNCTION, with the name of the class for a
// constructor, as the code spells it.
std::string lifetime_entity(tree function) {
    std::string signature = function_signature(function);
    tree owner = DECL_CONTEXT(function);
    if (!DECL_CONSTRUCTOR_P(function) || owner == NULL_TREE || !TYPE_P(owner) || TYPE_NAME(owner) == NULL_TREE) {
        return signature;
    }
    std::string name = qualified_name(function);
    return qualified_name(owner) + "::" + simple_name(TYPE_NAME(owner)) + signature.substr(name.size());
}

bool is_marked_earlier(tree function, int index);

// The claim of each marked parameter of FUNCTION that has no claim (the rule
// lifetime-twin).  The places of the marked parameters bound the test of a
// place before the hash lookup.  A parameter that an earlier declaration of
// FUNCTION marks makes no claim: the claim and its deleted twin stay at that
// declaration.  Complexity: O(parameters).
void note_lifetime_claims(tree function) {
    if (lifetime_bound_parameters.empty() || function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL
        || is_from_instantiation(function)) {
        return;
    }
    int index = 0;
    for (tree parameter = FUNCTION_FIRST_USER_PARM(function); parameter != NULL_TREE;
         parameter = DECL_CHAIN(parameter), ++index) {
        location_t location = DECL_SOURCE_LOCATION(parameter);
        // A parameter by value, as a View, copies its argument, and its mark names
        // the object that the argument borrows.  A temporary argument then names
        // a live object, so the parameter needs no twin.
        if (location < first_lifetime_bound || location > last_lifetime_bound
            || lifetime_bound_parameters.count(location) == 0 || lifetime_claims.count(location) != 0
            || !is_indirect_type(TREE_TYPE(parameter)) || is_marked_earlier(function, index)) {
            continue;
        }
        ParameterClaim claim;
        claim.place = property_place(location);
        if (claim.place.file != nullptr) {
            tree type = TREE_TYPE(parameter);
            claim.function = function;
            claim.pattern = function;
            claim.index = index;
            claim.arity = user_arity(function);
            claim.core_type = TYPE_REF_P(type) ? TREE_TYPE(type) : type;
            claim.entity = lifetime_entity(function) + " parameter " + std::to_string(index + 1);
        }
        lifetime_claims.emplace(location, claim);
    }
}

// The functions of the scope of FUNCTION with its name.  A friend is in the
// scope of its namespace.
tree overload_set(tree function) {
    tree scope = CP_DECL_CONTEXT(function);
    if (scope == NULL_TREE) {
        return NULL_TREE;
    }
    if (TYPE_P(scope)) {
        if (!CLASS_TYPE_P(scope)) {
            return NULL_TREE;
        }
        return DECL_CONSTRUCTOR_P(function) ? CLASSTYPE_CONSTRUCTORS(scope)
                                            : get_class_binding_direct(scope, DECL_NAME(function));
    }
    return TREE_CODE(scope) == NAMESPACE_DECL ? get_namespace_binding(scope, DECL_NAME(function)) : NULL_TREE;
}

// The type of the parameter at INDEX of the parameters that FUNCTION spells,
// or the pattern of a pack that covers INDEX: a pack covers its own index and
// each later index, as Rest&&... of a twin does.  Null when FUNCTION has no
// parameter at INDEX.  Complexity: O(parameters).
tree parameter_type_at(tree function, int index) {
    int position = 0;
    for (tree type = FUNCTION_FIRST_USER_PARMTYPE(function); type != NULL_TREE && type != void_list_node;
         type = TREE_CHAIN(type), ++position) {
        tree parameter = TREE_VALUE(type);
        if (TREE_CODE(parameter) == TYPE_PACK_EXPANSION) {
            return PACK_EXPANSION_PATTERN(parameter);
        }
        if (position == index) {
            return parameter;
        }
    }
    return NULL_TREE;
}

// True when CANDIDATE is a deleted overload in the file of CLAIM that refuses
// a temporary at the index of the claim.
bool refuses_temporary(tree candidate, const ParameterClaim& claim) {
    tree function = STRIP_TEMPLATE(candidate);
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL || DECL_LANG_SPECIFIC(function) == nullptr
        || !DECL_DELETED_FN(function) || expansion_place(DECL_SOURCE_LOCATION(function)).file != claim.place.file) {
        return false;
    }
    int count = 0;
    tree last = NULL_TREE;
    for (tree type = FUNCTION_FIRST_USER_PARMTYPE(function); type != NULL_TREE && type != void_list_node;
         type = TREE_CHAIN(type), ++count) {
        last = TREE_VALUE(type);
    }
    bool is_variadic = last != NULL_TREE && TREE_CODE(last) == TYPE_PACK_EXPANSION;
    if (!(count == claim.arity || (is_variadic && count <= claim.arity + 1))) {
        return false;
    }
    tree type = parameter_type_at(function, claim.index);
    if (type == NULL_TREE || TREE_CODE(type) != REFERENCE_TYPE || !TYPE_REF_IS_RVALUE(type)) {
        return false;
    }
    tree referred = TREE_TYPE(type);
    return TREE_CODE(referred) == TEMPLATE_TYPE_PARM
        || same_type_ignoring_top_level_qualifiers_p(referred, claim.core_type);
}

// True when a deleted overload refuses a temporary at the index of CLAIM: an
// overload in the scope of its function, or a friend of the same name of the
// class that defines the function as a friend.  A hidden friend of a class
// template has no binding in its namespace, so only the friend list of the
// class names its twin.  Complexity: O(overloads plus friends).
bool has_twin(const ParameterClaim& claim) {
    for (ovl_iterator candidate(overload_set(claim.function), true); candidate; ++candidate) {
        if (refuses_temporary(*candidate, claim)) {
            return true;
        }
    }
    tree function = STRIP_TEMPLATE(claim.function);
    tree befriending =
        function != NULL_TREE && DECL_LANG_SPECIFIC(function) != nullptr ? DECL_FRIEND_CONTEXT(function) : NULL_TREE;
    if (befriending == NULL_TREE || !CLASS_TYPE_P(befriending)) {
        return false;
    }
    for (tree entry = DECL_FRIENDLIST(TYPE_MAIN_DECL(befriending)); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
        if (FRIEND_NAME(entry) != DECL_NAME(function)) {
            continue;
        }
        for (tree item = FRIEND_DECLS(entry); item != NULL_TREE; item = TREE_CHAIN(item)) {
            if (refuses_temporary(TREE_VALUE(item), claim)) {
                return true;
            }
        }
    }
    return false;
}

// One finding for each claim with no deleted overload that refuses a
// temporary, in the sequence of the places.  Complexity: O(claims times
// overloads).
void report_lifetime_claims() {
    for (const ParameterClaim* claim : claims_by_place(lifetime_claims)) {
        bool is_refused = has_twin(*claim);
        if (!is_refused) {
            record_property(Kind::missing_twin, claim->place, claim->entity);
        }
    }
}

// ── The marks of the declarations ───────────────────────────────────────

// A caller with no body of a function reads the mark of its parameters from the
// declaration that it sees, and the body of the function proves the mark (the
// verified mark of live.cpp).  So each declaration of a function that is no
// template has the same marks.  A definition replaces the parameters of an earlier
// declaration, so the end of each declaration keeps the marks that it spells, by
// the DECL_UID of the function, and the end of the parse of the definition
// compares them.  A mark of a parameter past the 64th one is not kept.
std::unordered_map<unsigned, std::uint64_t> declared_marks;

// The marks that the parameters of FUNCTION spell, one bit for each parameter, the
// implicit object parameter too.
std::uint64_t spelled_marks(tree function) {
    std::uint64_t marks = 0;
    int index = 0;
    for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE && index < 64;
         parameter = DECL_CHAIN(parameter), ++index) {
        if (lifetime_bound_parameters.count(DECL_SOURCE_LOCATION(parameter)) != 0) {
            marks |= std::uint64_t{1} << index;
        }
    }
    return marks;
}

// True for a function that is no template, no instance and no member of a
// template, in a file that is no system header.
bool reads_declared_marks(tree function) {
    return function != NULL_TREE && TREE_CODE(function) == FUNCTION_DECL && processing_template_decl == 0
        && !is_from_instantiation(function) && !in_system_header_at(DECL_SOURCE_LOCATION(function))
        && !(DECL_LANG_SPECIFIC(function) != nullptr && DECL_TEMPLATE_INFO(function) != NULL_TREE);
}

// True when an earlier declaration of FUNCTION, which is no template, marks
// the parameter at INDEX of the parameters that the code spells.  A
// definition in a source file then spells the mark of its header, and the
// deleted twin of the header refuses a temporary for each declaration.
bool is_marked_earlier(tree function, int index) {
    if (!reads_declared_marks(function)) {
        return false;
    }
    auto const found = declared_marks.find(DECL_UID(function));
    if (found == declared_marks.end()) {
        return false;
    }
    int const position = index + (DECL_IOBJ_MEMBER_FUNCTION_P(function) ? 1 : 0);
    return position < 64 && (found->second >> position & 1U) != 0;
}

// Keeps the marks of the first declaration of FUNCTION that is no definition.
void note_declared_marks(tree function) {
    if (reads_declared_marks(function) && DECL_INITIAL(function) == NULL_TREE) {
        declared_marks.emplace(DECL_UID(function), spelled_marks(function));
    }
}

// The definition FUNCTION and its earlier declaration spell different marks: the
// kind mark-mismatch at each such parameter of the definition.
void check_mark_mismatch(tree function) {
    if (!reads_declared_marks(function)) {
        return;
    }
    auto const found = declared_marks.find(DECL_UID(function));
    if (found == declared_marks.end()) {
        return;
    }
    std::uint64_t const differ = found->second ^ spelled_marks(function);
    int index = 0;
    bool const has_object = DECL_IOBJ_MEMBER_FUNCTION_P(function);
    for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE && index < 64;
         parameter = DECL_CHAIN(parameter), ++index) {
        if ((differ >> index & 1U) != 0) {
            record_property(Kind::mark_mismatch, property_place(DECL_SOURCE_LOCATION(parameter)),
                            qualified_name(function) + "() parameter " + std::to_string(index + (has_object ? 0 : 1)));
        }
    }
}

// ── The borrowed parameters ─────────────────────────────────────────────

// The claims of the parameters by a const reference that a return of their
// function borrows, with no mark (ParameterClaim).  The function can be an
// instance of a template, and the place is the place of the parameter in its
// pattern.
ParameterClaims borrow_claims;

// True when CANDIDATE takes an rvalue at the index of CLAIM, so a temporary
// argument there selects CANDIDATE and not the function of the claim: an
// rvalue reference to the type of the parameter, to a specialization of its
// class template, or to a template parameter.  The overload can be deleted,
// as the twin of a marked parameter is, or it can give a value of its own, as
// get of an rvalue Record does.
bool takes_temporary(tree candidate, const ParameterClaim& claim) {
    tree function = STRIP_TEMPLATE(candidate);
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL || function == claim.function
        || function == claim.pattern) {
        return false;
    }
    tree parameter = parameter_type_at(function, claim.index);
    if (parameter == NULL_TREE || TREE_CODE(parameter) != REFERENCE_TYPE || !TYPE_REF_IS_RVALUE(parameter)) {
        return false;
    }
    tree referred = TREE_TYPE(parameter);
    if (TREE_CODE(referred) == TEMPLATE_TYPE_PARM
        || same_type_ignoring_top_level_qualifiers_p(referred, claim.core_type)) {
        return true;
    }
    tree pattern = general_template_of(claim.core_type);
    return pattern != NULL_TREE && general_template_of(referred) == pattern;
}

// True when an overload of the function of CLAIM takes a temporary at its
// index: an overload of the scope of the function, or a friend of the class
// that declares a hidden friend.  Complexity: O(overloads).
bool has_temporary_overload(const ParameterClaim& claim) {
    for (ovl_iterator candidate(overload_set(claim.function), true); candidate; ++candidate) {
        if (takes_temporary(*candidate, claim)) {
            return true;
        }
    }
    tree owner = DECL_FRIEND_CONTEXT(claim.function);
    if (owner == NULL_TREE || !CLASS_TYPE_P(owner)) {
        return false;
    }
    for (tree entry = DECL_FRIENDLIST(TYPE_MAIN_DECL(owner)); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
        if (TREE_PURPOSE(entry) != DECL_NAME(claim.function)) {
            continue;
        }
        for (tree friend_decl = TREE_VALUE(entry); friend_decl != NULL_TREE; friend_decl = TREE_CHAIN(friend_decl)) {
            if (takes_temporary(TREE_VALUE(friend_decl), claim)) {
                return true;
            }
        }
    }
    return false;
}

// True when the parameter carries the mark of CRUCIBLE_LIFETIMEBOUND: its own
// attribute, which a definition takes from an earlier declaration, or the
// noted place of a marked parameter.
bool is_marked_parameter(tree parameter) {
    return lookup_attribute("quarantine", "lifetimebound", DECL_ATTRIBUTES(parameter)) != NULL_TREE
        || lifetime_bound_parameters.count(DECL_SOURCE_LOCATION(parameter)) != 0;
}

// Notes the claim of one borrowed parameter, one time for each place.  The
// place is the place of a base or a quarantined file in each unit, and not
// only in the sentinel unit of a base header, because the borrow of a template
// shows only in an instance, and the sentinel unit may make none.  The module
// of the rule keeps one line for each entity.
void note_borrow_claim(tree function, tree parameter, int index) {
    location_t location = DECL_SOURCE_LOCATION(parameter);
    if (is_marked_parameter(parameter) || borrow_claims.count(location) != 0) {
        return;
    }
    ParameterClaim claim;
    claim.place = place_of(location, Scope::quarantine);
    if (claim.place.file != nullptr) {
        claim.function = function;
        claim.pattern = function;
        if (DECL_LANG_SPECIFIC(function) != nullptr && DECL_TEMPLATE_INFO(function)
            && DECL_TEMPLATE_INSTANTIATION(function)) {
            claim.pattern = DECL_TEMPLATE_RESULT(most_general_template(DECL_TI_TEMPLATE(function)));
        }
        claim.index = index;
        claim.core_type = TREE_TYPE(TREE_TYPE(parameter));
        claim.entity = qualified_name(function) + "() parameter " + std::to_string(index + 1);
    }
    borrow_claims.emplace(location, claim);
}

// One finding for each claim with no overload that takes a temporary, in the
// sequence of the places.  Complexity: O(claims times overloads).
void report_borrow_claims() {
    for (const ParameterClaim* claim : claims_by_place(borrow_claims)) {
        if (!has_temporary_overload(*claim)) {
            record_property(Kind::missing_mark, claim->place, claim->entity);
        }
    }
}

// The handler of quarantine::lifetimebound: it notes the place of a parameter,
// and it refuses each other declaration.
tree handle_lifetime_bound(tree* node, tree, tree, int, bool* no_add_attrs) {
    if (TREE_CODE(*node) != PARM_DECL) {
        error_at(DECL_P(*node) ? DECL_SOURCE_LOCATION(*node) : input_location,
                 "quarantine: %<CRUCIBLE_LIFETIMEBOUND%> marks a parameter, and this declaration is no parameter; put "
                 "the marker after the name of the parameter whose argument the result borrows");
        *no_add_attrs = true;
        return NULL_TREE;
    }
    location_t location = DECL_SOURCE_LOCATION(*node);
    lifetime_bound_parameters.insert(location);
    if (first_lifetime_bound == UNKNOWN_LOCATION || location < first_lifetime_bound) {
        first_lifetime_bound = location;
    }
    if (location > last_lifetime_bound) {
        last_lifetime_bound = location;
    }
    return NULL_TREE;
}

// The handler of quarantine::process_wide: it refuses a declaration that is no
// variable and no function.
tree handle_process_wide(tree* node, tree, tree, int, bool* no_add_attrs) {
    if (!VAR_OR_FUNCTION_DECL_P(*node)) {
        error_at(DECL_P(*node) ? DECL_SOURCE_LOCATION(*node) : input_location,
                 "quarantine: %<CRUCIBLE_PROCESS_WIDE%> marks a variable or the function that holds a static local, "
                 "and this declaration is neither");
        *no_add_attrs = true;
    }
    return NULL_TREE;
}

const attribute_spec kPropertyAttributes[] = {
    {"process_wide", 0, 0, true, false, false, false, handle_process_wide, nullptr},
    {"lifetimebound", 0, 0, true, false, false, false, handle_lifetime_bound, nullptr},
};

// The namespace is the name of the plugin, and no layer of the tree has the
// name, so a base header can spell it (misc/GUIDE.md section XVI, the layer
// rule).
const scoped_attribute_specs kPropertyAttributeSpecs = {"quarantine", {kPropertyAttributes}};

void on_register_attributes(void*, void*) { register_scoped_attributes(kPropertyAttributeSpecs); }

// A declaration of a function that is no template (the rulelifetime-twin).
void on_finish_lifetime_declaration(void* gcc_data, void*) {
    tree decl = static_cast<tree>(gcc_data);
    if (decl != NULL_TREE && TREE_CODE(decl) == FUNCTION_DECL) {
        note_lifetime_claims(decl);
        note_declared_marks(decl);
    }
}

// The member functions of a class keep the marks of their declarations, before an
// out-of-line definition replaces their parameters (the marks of the declarations).
void on_finish_lifetime_type(void* gcc_data, void*) {
    tree type = static_cast<tree>(gcc_data);
    if (type == NULL_TREE || type == error_mark_node || !CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type)) {
        return;
    }
    for (tree member = TYPE_FIELDS(type); member != NULL_TREE; member = DECL_CHAIN(member)) {
        if (TREE_CODE(member) == FUNCTION_DECL) {
            note_declared_marks(member);
        }
    }
}

// The definition of a template gives the parameters of each earlier
// declaration of its name before GCC merges the two (the rulelifetime-twin).
void on_start_function_property(void* gcc_data, void*) {
    tree function = static_cast<tree>(gcc_data);
    if (lifetime_bound_parameters.empty() || processing_template_decl == 0 || function == NULL_TREE
        || TREE_CODE(function) != FUNCTION_DECL || DECL_NAME(function) == NULL_TREE) {
        return;
    }
    for (ovl_iterator candidate(overload_set(function), true); candidate; ++candidate) {
        tree earlier = STRIP_TEMPLATE(*candidate);
        if (earlier != NULL_TREE && earlier != function) {
            note_lifetime_claims(earlier);
        }
    }
}

// The end of the parse of a body: its static locals and its own marked
// parameters.
void on_finish_function_property(void* gcc_data, void*) {
    tree function = static_cast<tree>(gcc_data);
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL || is_from_instantiation(function)) {
        return;
    }
    check_mark_mismatch(function);
    note_lifetime_claims(function);
    check_static_locals(function, processing_template_decl != 0);
}

// ── The rule padded-list ────────────────────────────────────────────────

// The headers and the sources of the rule padded-list.
constexpr const char* kPaddedListDirectories[] = {"include/foundation/", "include/fixy/", "src/foundation/",
                                                  "src/fixy/"};

// True when a list of COUNT elements gives a line: more elements than the
// threshold of the argument padded-list-limit (the rulepadded-list).
bool is_long_list(std::uint64_t count) { return count > state.padded_list_limit; }

// The size of TYPE in bits, or 0 when the size is no constant.
std::uint64_t size_in_bits(tree type) {
    tree size = TYPE_SIZE(type);
    return size != NULL_TREE && TREE_CODE(size) == INTEGER_CST && tree_fits_uhwi_p(size) ? tree_to_uhwi(size) : 0;
}

// The element count of the array type TYPE, or 0 when its bound is no
// constant.
std::uint64_t array_extent(tree type) {
    tree domain = TYPE_DOMAIN(type);
    tree maximum = domain != NULL_TREE ? TYPE_MAX_VALUE(domain) : NULL_TREE;
    if (maximum == NULL_TREE || TREE_CODE(maximum) != INTEGER_CST || !tree_fits_uhwi_p(maximum)) {
        return 0;
    }
    return tree_to_uhwi(maximum) + 1;
}

// The product of two counts, or the largest count when the product does not
// fit.  A list that large is a finding, and the overflow then fails closed.
std::uint64_t saturated_product(std::uint64_t left, std::uint64_t right) {
    std::uint64_t product = 0;
    return __builtin_mul_overflow(left, right, &product) ? UINT64_MAX : product;
}

// The sum of two counts, or the largest count when the sum does not fit.
std::uint64_t saturated_sum(std::uint64_t left, std::uint64_t right) {
    std::uint64_t sum = 0;
    return __builtin_add_overflow(left, right, &sum) ? UINT64_MAX : sum;
}

// A half-open range of bits of an object, [first, last).
using BitRange = std::pair<std::uint64_t, std::uint64_t>;

// The largest number of value ranges that the rule keeps for one type.  Only
// a union needs the ranges of its members.  When the members have more
// ranges, the union holds the value bits of its largest member, and the rule
// then fails closed.
constexpr std::size_t kMostRanges = 4096;

// The value ranges of a type, joined and sorted.  is_complete is false, and
// ranges is empty, when the type has more than kMostRanges ranges.
struct RangeFacts {
    std::vector<BitRange> ranges;
    bool is_complete = true;
};

// The longest fixed list of one element type that has a padding bit, and its
// element count.
struct PaddedList {
    tree element = NULL_TREE;
    std::uint64_t count = 0;
};

// The answers of the rule padded-list for each type, for one walk.  The walk
// runs at the end of the parse and causes no garbage collection, and each type
// then keeps its address while the answers live.  A reference to a value of
// an unordered_map stays valid when the map grows.
struct PaddingFacts {
    std::unordered_map<tree, std::uint64_t> value_bits;
    std::unordered_map<tree, RangeFacts> value_ranges;
    std::unordered_map<tree, std::vector<PaddedList>> lists;
};

// Sorts RANGES and joins each two that touch or overlap.  Complexity:
// O(r log r) for r ranges.
void join_ranges(std::vector<BitRange>& ranges) {
    std::sort(ranges.begin(), ranges.end());
    std::size_t kept = 0;
    for (const BitRange& range : ranges) {
        if (kept != 0 && range.first <= ranges[kept - 1].second) {
            ranges[kept - 1].second = std::max(ranges[kept - 1].second, range.second);
        } else {
            ranges[kept++] = range;
        }
    }
    ranges.resize(kept);
}

// True when FIELD of a class or a union has a constant size: a data member, a
// base or the pointer to the virtual table.
bool has_constant_size(tree field) {
    if (TREE_CODE(field) != FIELD_DECL || DECL_SIZE(field) == NULL_TREE) {
        return false;
    }
    return TREE_CODE(DECL_SIZE(field)) == INTEGER_CST && tree_fits_uhwi_p(DECL_SIZE(field));
}

const RangeFacts& value_ranges(tree type, PaddingFacts& facts, int depth);
std::uint64_t value_bits(tree type, PaddingFacts& facts, int depth);

// Appends the value ranges of TYPE, moved by OFFSET bits, to RESULT.  RESULT
// becomes incomplete when it would hold more than kMostRanges ranges.
void append_ranges(tree type, std::uint64_t offset, RangeFacts& result, PaddingFacts& facts, int depth) {
    const RangeFacts& inner = value_ranges(type, facts, depth);
    if (!inner.is_complete || inner.ranges.size() > kMostRanges - result.ranges.size()) {
        result.is_complete = false;
        return;
    }
    for (const BitRange& range : inner.ranges) {
        result.ranges.emplace_back(offset + range.first, offset + range.second);
    }
}

// The value ranges of the class or union TYPE: each field at its bit
// position.  A bit-field with no name is padding, and a field with no
// constant size or place holds no value bit.
void record_ranges(tree type, RangeFacts& result, PaddingFacts& facts, int depth) {
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE && result.is_complete; field = DECL_CHAIN(field)) {
        if (!has_constant_size(field)) {
            continue;
        }
        tree position = bit_position(field);
        if (TREE_CODE(position) != INTEGER_CST || !tree_fits_uhwi_p(position)) {
            continue;
        }
        std::uint64_t first = tree_to_uhwi(position);
        if (DECL_BIT_FIELD_TYPE(field) == NULL_TREE) {
            append_ranges(TREE_TYPE(field), first, result, facts, depth + 1);
        } else if (DECL_NAME(field) != NULL_TREE && result.ranges.size() < kMostRanges) {
            result.ranges.emplace_back(first, first + tree_to_uhwi(DECL_SIZE(field)));
        } else if (DECL_NAME(field) != NULL_TREE) {
            result.is_complete = false;
        }
    }
}

// The value ranges of the array type TYPE: one range when an element has no
// padding, and else the ranges of each element at its place.  Complexity:
// O(kMostRanges) at most.
void array_ranges(tree type, RangeFacts& result, PaddingFacts& facts, int depth) {
    tree element = TREE_TYPE(type);
    std::uint64_t count = array_extent(type);
    std::uint64_t element_bits = size_in_bits(element);
    if (count == 0 || element_bits == 0) {
        return;
    }
    const RangeFacts& inner = value_ranges(element, facts, depth + 1);
    if (!inner.is_complete) {
        result.is_complete = false;
        return;
    }
    if (inner.ranges.size() == 1 && inner.ranges[0] == BitRange{0, element_bits}) {
        result.ranges.emplace_back(0, saturated_product(count, element_bits));
        return;
    }
    if (inner.ranges.empty()) {
        return;
    }
    if (count > kMostRanges / inner.ranges.size()) {
        result.is_complete = false;
        return;
    }
    for (std::uint64_t index = 0; index < count; ++index) {
        std::uint64_t offset = index * element_bits;
        for (const BitRange& range : inner.ranges) {
            result.ranges.emplace_back(offset + range.first, offset + range.second);
        }
    }
}

// The value ranges of the complex type TYPE: the ranges of its element type at
// the place of the real part and at the place of the imaginary part.
void complex_ranges(tree type, RangeFacts& result, PaddingFacts& facts, int depth) {
    tree element = TREE_TYPE(type);
    append_ranges(element, 0, result, facts, depth + 1);
    if (result.is_complete) {
        append_ranges(element, size_in_bits(element), result, facts, depth + 1);
    }
}

// The bit ranges of an object of TYPE that hold a value, joined and sorted
// (the rulepadded-list).  Only the value bits of a union read them.  A
// reference holds a pointer, a floating-point type holds the bits of its
// precision, a complex type holds the ranges of its two parts, and a
// std::nullptr_t holds no range.  A type deeper than kTypeDepth holds no
// value bit, and the walk then fails closed.  The walk keeps the answer of
// each type.
// Complexity: O(kMostRanges log kMostRanges) at most, one time for each type.
const RangeFacts& value_ranges(tree type, PaddingFacts& facts, int depth) {
    static const RangeFacts kNoRange;
    type = TYPE_MAIN_VARIANT(type);
    auto cached = facts.value_ranges.find(type);
    if (cached != facts.value_ranges.end()) {
        return cached->second;
    }
    if (depth > kTypeDepth) {
        return kNoRange;
    }
    RangeFacts result;
    if (TYPE_REF_P(type)) {
        result.ranges.emplace_back(0, size_in_bits(ptr_type_node));
    } else if (TREE_CODE(type) == ARRAY_TYPE) {
        array_ranges(type, result, facts, depth);
    } else if (RECORD_OR_UNION_TYPE_P(type)) {
        record_ranges(type, result, facts, depth);
    } else if (TREE_CODE(type) == REAL_TYPE) {
        result.ranges.emplace_back(0, static_cast<std::uint64_t>(TYPE_PRECISION(type)));
    } else if (TREE_CODE(type) == COMPLEX_TYPE) {
        complex_ranges(type, result, facts, depth);
    } else if (std::uint64_t bits = size_in_bits(type); bits != 0 && TREE_CODE(type) != NULLPTR_TYPE) {
        result.ranges.emplace_back(0, bits);
    }
    if (result.is_complete) {
        join_ranges(result.ranges);
    } else {
        result.ranges.clear();
    }
    return facts.value_ranges.emplace(type, std::move(result)).first->second;
}

// The value bits of FIELD of a class or a union: the bits of a named
// bit-field, or the value bits of the type of the field.  A bit-field with no
// name, and a field with no constant size, hold no value bit.
std::uint64_t field_value_bits(tree field, PaddingFacts& facts, int depth) {
    if (!has_constant_size(field)) {
        return 0;
    }
    if (DECL_BIT_FIELD_TYPE(field) != NULL_TREE) {
        return DECL_NAME(field) != NULL_TREE ? tree_to_uhwi(DECL_SIZE(field)) : 0;
    }
    return value_bits(TREE_TYPE(field), facts, depth);
}

// The value bits of the union TYPE: the bits of the union of the value ranges
// of its members.  When the members have more than kMostRanges ranges, the
// union holds the value bits of its largest member, and the rule then fails
// closed.
std::uint64_t union_value_bits(tree type, PaddingFacts& facts, int depth) {
    const RangeFacts& ranges = value_ranges(type, facts, depth);
    std::uint64_t covered = 0;
    if (ranges.is_complete) {
        for (const BitRange& range : ranges.ranges) {
            covered = saturated_sum(covered, range.second - range.first);
        }
        return covered;
    }
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        covered = std::max(covered, field_value_bits(field, facts, depth + 1));
    }
    return covered;
}

// The number of the bits of an object of TYPE that hold a value (the rule
// padded-list).  The fields of a class do not overlap in their value bits,
// and the value bits of a class are then the sum of the value bits of its
// fields.  An array holds the value bits of each element, a complex type the
// value bits of its two parts, and a std::nullptr_t no value bit.  A type
// deeper than kTypeDepth holds no value bit, and the walk then fails closed.
// The walk keeps the answer of each type.
// Complexity: linear in the fields of the type, one time for each type.
std::uint64_t value_bits(tree type, PaddingFacts& facts, int depth) {
    type = TYPE_MAIN_VARIANT(type);
    auto cached = facts.value_bits.find(type);
    if (cached != facts.value_bits.end()) {
        return cached->second;
    }
    if (depth > kTypeDepth) {
        return 0;
    }
    std::uint64_t bits = 0;
    if (TYPE_REF_P(type)) {
        bits = size_in_bits(ptr_type_node);
    } else if (TREE_CODE(type) == ARRAY_TYPE) {
        bits = saturated_product(array_extent(type), value_bits(TREE_TYPE(type), facts, depth + 1));
    } else if (TREE_CODE(type) == UNION_TYPE || TREE_CODE(type) == QUAL_UNION_TYPE) {
        bits = union_value_bits(type, facts, depth);
    } else if (RECORD_OR_UNION_TYPE_P(type)) {
        for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
            bits = saturated_sum(bits, field_value_bits(field, facts, depth + 1));
        }
    } else if (TREE_CODE(type) == REAL_TYPE) {
        bits = static_cast<std::uint64_t>(TYPE_PRECISION(type));
    } else if (TREE_CODE(type) == COMPLEX_TYPE) {
        bits = saturated_product(2, value_bits(TREE_TYPE(type), facts, depth + 1));
    } else if (TREE_CODE(type) != NULLPTR_TYPE) {
        bits = size_in_bits(type);
    }
    facts.value_bits.emplace(type, bits);
    return bits;
}

// True when the search of a list enters the class TYPE: a specialization of
// a class template, such as std::array, or a class with no name.  A class
// with a name of its own is a list only where the code declares an array of
// it.
bool is_list_holder(tree type) {
    if (!CLASS_TYPE_P(type) || LAMBDA_TYPE_P(type)) {
        return false;
    }
    return TYPE_UNNAMED_P(type) || is_primary_specialization(type);
}

// Puts the list of COUNT elements of ELEMENT into LISTS.  LISTS keeps the
// longest list of each element type, in the order of the search.
// Complexity: linear in the lists of LISTS.
void merge_list(std::vector<PaddedList>& lists, tree element, std::uint64_t count) {
    for (PaddedList& list : lists) {
        if (list.element == element) {
            list.count = std::max(list.count, count);
            return;
        }
    }
    lists.push_back(PaddedList{element, count});
}

const std::vector<PaddedList>& lists_of(tree type, PaddingFacts& facts, int depth);

// The lists of the array type TYPE: the array of arrays to its first element
// that is no array, with the product of the counts.  The element is a list
// when it is a complete class or union with a padding bit.  A list in the
// element is a list of the product of the two counts.
void array_lists(tree type, std::vector<PaddedList>& found, PaddingFacts& facts, int depth) {
    std::uint64_t total = 1;
    tree leaf = type;
    for (; TREE_CODE(leaf) == ARRAY_TYPE; leaf = TYPE_MAIN_VARIANT(TREE_TYPE(leaf))) {
        std::uint64_t extent = array_extent(leaf);
        if (extent == 0) {
            return;
        }
        total = saturated_product(total, extent);
    }
    if (!RECORD_OR_UNION_TYPE_P(leaf) || !COMPLETE_TYPE_P(leaf)) {
        return;
    }
    std::uint64_t bits = size_in_bits(leaf);
    if (bits != 0 && value_bits(leaf, facts, depth + 1) < bits) {
        merge_list(found, leaf, total);
    }
    for (const PaddedList& inner : lists_of(leaf, facts, depth + 1)) {
        merge_list(found, inner.element, saturated_product(total, inner.count));
    }
}

// The lists of the class TYPE that is_list_holder enters: the lists of its
// bases and of its data members.
void holder_lists(tree type, std::vector<PaddedList>& found, PaddingFacts& facts, int depth) {
    if (tree binfo = TYPE_BINFO(type)) {
        for (unsigned index = 0; index < BINFO_N_BASE_BINFOS(binfo); ++index) {
            for (const PaddedList& inner : lists_of(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)), facts, depth + 1)) {
                merge_list(found, inner.element, inner.count);
            }
        }
    }
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) == FIELD_DECL && !DECL_FIELD_IS_BASE(field) && DECL_BIT_FIELD_TYPE(field) == NULL_TREE) {
            for (const PaddedList& inner : lists_of(TREE_TYPE(field), facts, depth + 1)) {
                merge_list(found, inner.element, inner.count);
            }
        }
    }
}

// The longest fixed list of each element type with a padding bit in one
// object of TYPE (the rulepadded-list).  The search reads an array, and the
// bases and the data members of a class that is_list_holder enters.  A type
// deeper than kTypeDepth holds no list.  The walk keeps the answer of each
// type, so a type that holds one class two times reads that class one time.
// Complexity: linear in the fields of the type times its lists, one time for
// each type.
const std::vector<PaddedList>& lists_of(tree type, PaddingFacts& facts, int depth) {
    static const std::vector<PaddedList> kNoList;
    type = TYPE_MAIN_VARIANT(type);
    auto cached = facts.lists.find(type);
    if (cached != facts.lists.end()) {
        return cached->second;
    }
    if (depth > kTypeDepth) {
        return kNoList;
    }
    std::vector<PaddedList> found;
    if (TREE_CODE(type) == ARRAY_TYPE) {
        array_lists(type, found, facts, depth);
    } else if (RECORD_OR_UNION_TYPE_P(type) && COMPLETE_TYPE_P(type) && is_list_holder(type)) {
        holder_lists(type, found, facts, depth);
    }
    return facts.lists.emplace(type, std::move(found)).first->second;
}

// True when the search can find a list in a declaration of TYPE: an array or
// a class, which no pointer and no reference holds.  The test reads no place.
bool can_hold_list(tree type) {
    if (type == NULL_TREE || type == error_mark_node || TYPE_REF_P(type) || TREE_CODE(type) == POINTER_TYPE) {
        return false;
    }
    tree main_type = TYPE_MAIN_VARIANT(type);
    return TREE_CODE(main_type) == ARRAY_TYPE || RECORD_OR_UNION_TYPE_P(main_type);
}

// True when LISTS holds a list that gives a line (is_long_list).
bool has_line(const std::vector<PaddedList>& lists) {
    return std::any_of(lists.begin(), lists.end(), [](const PaddedList& list) { return is_long_list(list.count); });
}

// One line at PLACE for each list of LISTS that gives a line (is_long_list,
// the rulepadded-list).  DECLARATION names the declaration in the entity.
void record_padded_lists(Kind kind, const Place& place, const std::vector<PaddedList>& lists,
                         const std::string& declaration, PaddingFacts& facts) {
    for (const PaddedList& list : lists) {
        if (!is_long_list(list.count)) {
            continue;
        }
        std::uint64_t holes = size_in_bits(list.element) - value_bits(list.element, facts, 0);
        record_property(kind, place,
                        declaration + ": " + type_text(list.element) + " | count=" + std::to_string(list.count)
                            + " holes=" + std::to_string(holes));
    }
}

// The place of the declaration DECL when the rule padded-list reads its file,
// or an empty place.
Place padded_list_place(tree decl) { return place_under(DECL_SOURCE_LOCATION(decl), kPaddedListDirectories); }

// The type of an alias, a variable or a data member DECL (the rule
// padded-list).  The function reads the place first, and a declaration
// outside the scope of the rule then reads no type.
void check_padded_declaration(tree decl, Kind kind, PaddingFacts& facts) {
    if (!can_hold_list(TREE_TYPE(decl))) {
        return;
    }
    Place place = padded_list_place(decl);
    if (place.file == nullptr) {
        return;
    }
    const std::vector<PaddedList>& lists = lists_of(TREE_TYPE(decl), facts, 0);
    if (has_line(lists)) {
        record_padded_lists(kind, place, lists, qualified_name(decl), facts);
    }
}

// True when the function FUNCTION returns or takes by value a type that can
// hold a list.  The test reads no place.
bool can_take_list(tree function) {
    if (can_hold_list(TREE_TYPE(TREE_TYPE(function)))) {
        return true;
    }
    for (tree type = FUNCTION_FIRST_USER_PARMTYPE(function); type != NULL_TREE && type != void_list_node;
         type = TREE_CHAIN(type)) {
        if (can_hold_list(TREE_VALUE(type))) {
            return true;
        }
    }
    return false;
}

// The return type and each parameter by value of the function FUNCTION (the
// rule padded-list).  A constructor and a destructor have no return type of
// their own, and a function that the compiler declares is no declaration of
// the code.  The function reads the place first, and a function outside the
// scope of the rule then reads no type.
void check_padded_signature(tree function, PaddingFacts& facts) {
    if (DECL_ARTIFICIAL(function)) {
        return;
    }
    Place place = padded_list_place(function);
    if (place.file == nullptr) {
        return;
    }
    std::string signature;
    auto signature_of = [&signature, function]() -> const std::string& {
        if (signature.empty()) {
            signature = function_signature(function);
        }
        return signature;
    };
    tree result = TREE_TYPE(TREE_TYPE(function));
    if (!DECL_CONSTRUCTOR_P(function) && !DECL_DESTRUCTOR_P(function) && can_hold_list(result)) {
        const std::vector<PaddedList>& lists = lists_of(result, facts, 0);
        if (has_line(lists)) {
            record_padded_lists(Kind::padded_return, place, lists, signature_of(), facts);
        }
    }
    int index = 0;
    for (tree type = FUNCTION_FIRST_USER_PARMTYPE(function); type != NULL_TREE && type != void_list_node;
         type = TREE_CHAIN(type), ++index) {
        if (!can_hold_list(TREE_VALUE(type))) {
            continue;
        }
        const std::vector<PaddedList>& lists = lists_of(TREE_VALUE(type), facts, 0);
        if (has_line(lists)) {
            record_padded_lists(Kind::padded_parameter, place, lists,
                                signature_of() + " parameter " + std::to_string(index + 1), facts);
        }
    }
}

// ── The reader of the family ────────────────────────────────────────────

// The reader of the family reads the rules of the family declaration
// property in the declarations that the walk of the declarations meets
// (DeclarationWalk).  VISITED holds each namespace, template, class and
// function that it read.
struct FamilyReader {
    std::unordered_set<tree> visited;
    StubFiles& stubs = stub_files;
    PaddingFacts padding;
    // Each class that an alias names, and True when a member function of the
    // class is a mint (aliased_mint_class).
    std::unordered_map<tree, bool> mint_classes;

    // Each rule of a function first asks a test that reads no place: its name,
    // its types or its attributes.  A pattern has template information, so
    // the test of an instantiation reads the scope of a pattern and not the
    // pattern itself.
    void function(tree function, bool is_pattern) {
        check_named_function(function);
        bool is_mint_name = is_mint(function);
        bool is_door = returns_raw(function);
        bool is_stub = has_stub_deprecation(function);
        bool is_marked = has_process_wide_marker(function);
        bool is_claimed = is_pattern && !lifetime_bound_parameters.empty();
        bool is_listed = !is_pattern && can_take_list(function);
        if (!is_mint_name && !is_door && !is_stub && !is_marked && !is_claimed && !is_listed) {
            return;
        }
        tree tested = is_pattern ? CP_DECL_CONTEXT(function) : function;
        if (!visited.insert(function).second || is_in_instantiation(tested)) {
            return;
        }
        if (is_mint_name) {
            check_mint(function, is_pattern);
        }
        if (is_door) {
            check_escape(function, DECL_INITIAL(function) != NULL_TREE || DECL_SAVED_TREE(function) != NULL_TREE);
        }
        if (is_stub && noted_stubs.insert(DECL_UID(function)).second) {
            note_stub(stubs, property_place(DECL_SOURCE_LOCATION(function)), function_signature(function), false);
        }
        if (is_marked) {
            check_marked_function(function);
        }
        if (is_claimed) {
            note_lifetime_claims(function);
        }
        if (is_listed) {
            check_padded_signature(function, padding);
        }
    }

    // A variable at namespace scope or a static data member.  IS_TEMPLATED
    // is true for a variable of a template.
    void variable(tree decl, bool is_templated) {
        check_named_variable(decl);
        if (DECL_CLASS_SCOPE_P(decl)) {
            check_permission_member(decl);
        }
        check_process_wide_variable(decl, is_templated);
        if (!is_templated) {
            check_padded_declaration(decl, Kind::padded_member, padding);
            check_static_reach(decl, property_place(DECL_SOURCE_LOCATION(decl)), qualified_name(decl));
        }
        if (is_honesty_marker(decl)) {
            note_stub(stubs, property_place(DECL_SOURCE_LOCATION(decl)), qualified_name(decl), true);
        }
    }

    // An alias or a typedef, which is no class that it names.  IS_PATTERN is
    // true for an alias template and for an alias of a class template.
    void alias(tree decl, bool is_pattern) {
        if (!DECL_ARTIFICIAL(decl) && !DECL_IMPLICIT_TYPEDEF_P(decl)) {
            check_named_alias(decl);
            check_mint_alias(decl, mint_classes);
            check_linear_alias(decl);
            if (!is_pattern) {
                check_padded_declaration(decl, Kind::padded_alias, padding);
            }
        }
    }

    // A class of a file that the family reads (the scope): the rules of the
    // class itself.
    void class_type(tree main_type) {
        check_witness(main_type);
        check_named_class(main_type);
        check_surface(main_type);
    }

    // A data member that is no anonymous member.  IS_PATTERN is true in the
    // pattern of a class template.
    void field(tree decl, bool is_pattern) {
        check_permission_member(decl);
        if (!is_pattern) {
            check_padded_declaration(decl, Kind::padded_member, padding);
        }
    }
};

// ── The walk of the declarations ────────────────────────────────────────

// A reader of the walk of the declarations (DeclarationWalk).
enum class Reader : std::uint8_t {
    quarantine = 1U << 0U,  // the rule quarantine (read_function and the others)
    family = 1U << 1U,  // the family declaration property (FamilyReader)
    contract = 1U << 2U,  // the contract rule (check_contracts of contract.cpp)
};

// A set of readers of the walk of the declarations.
class Readers {
public:
    constexpr Readers() = default;
    constexpr explicit Readers(Reader reader) : bits_(static_cast<std::uint8_t>(reader)) {}

    // Each reader.
    [[nodiscard]] static constexpr Readers each() {
        return Readers(Reader::quarantine).with(Reader::family).with(Reader::contract);
    }

    [[nodiscard]] constexpr bool has(Reader reader) const { return (bits_ & static_cast<std::uint8_t>(reader)) != 0; }
    [[nodiscard]] constexpr bool is_empty() const { return bits_ == 0; }

    [[nodiscard]] constexpr Readers with(Reader reader) const {
        return Readers(static_cast<std::uint8_t>(bits_ | static_cast<std::uint8_t>(reader)));
    }
    [[nodiscard]] constexpr Readers without(Reader reader) const {
        return Readers(static_cast<std::uint8_t>(bits_ & ~static_cast<std::uint8_t>(reader)));
    }
    [[nodiscard]] constexpr Readers without(Readers readers) const {
        return Readers(static_cast<std::uint8_t>(bits_ & ~readers.bits_));
    }

private:
    constexpr explicit Readers(std::uint8_t bits) : bits_(bits) {}

    std::uint8_t bits_ = 0;
};

// The file that opens a namespace: a file under the root, or a library file.
enum class Opener : std::uint8_t {
    root,
    library,
};

// True when the contract rule reads the declaration DECL: a declaration of a
// file under the root.  A declaration of a library file holds no specifier of
// the tree.
bool is_contract_decl(tree decl) {
    return decl != NULL_TREE && DECL_P(decl) && !DECL_IS_UNDECLARED_BUILTIN(decl) && !is_erroneous_decl(decl)
        && !in_library_file_at(DECL_SOURCE_LOCATION(decl));
}

// The walk of the declarations: each namespace, each class, and the pattern
// and the specializations of each template, at the end of the parse, for the
// reader of the quarantine rule, the reader of the family and the contract
// rule.  Each reader keeps the nodes that it read in a set of its own: the
// quarantine rule in state.walked, which the walk of a body shares, the family
// in FamilyReader::visited, and the contract rule in state.contract_walked.
// A node that the walk meets again is read only by the readers that did not
// read it, and each reader reads the members of a class or the pattern of a
// template only in a file that it reads.  Each reader then reads the nodes
// that a walk of its own reads.  The contract rule finds a function template,
// a member template and a member of a class template that has no definition:
// its two hooks see each other function (contract.cpp).
struct DeclarationWalk {
    // The reader of the family, or null for a walk of the quarantine rule
    // alone, as for a class of a body (walk_class).
    FamilyReader* family = nullptr;

    // The readers of READERS that did not read NODE.  They read it from now on.
    Readers enter(tree node, Readers readers) {
        Readers fresh;
        if (readers.has(Reader::quarantine) && state.walked.insert(node).second) {
            fresh = fresh.with(Reader::quarantine);
        }
        if (readers.has(Reader::family) && family->visited.insert(node).second) {
            fresh = fresh.with(Reader::family);
        }
        if (readers.has(Reader::contract) && state.contract_walked.insert(node).second) {
            fresh = fresh.with(Reader::contract);
        }
        return fresh;
    }

    // Each namespace, also one that a library file opens (member).
    void namespace_decl(tree ns, Readers readers) {
        readers = enter(ns, readers);
        if (readers.is_empty()) {
            return;
        }
        Opener opener =
            ns != global_namespace && in_library_file_at(DECL_SOURCE_LOCATION(ns)) ? Opener::library : Opener::root;
        for (tree decl = NAMESPACE_LEVEL(ns)->names; decl != NULL_TREE; decl = TREE_CHAIN(decl)) {
            member(decl, readers, opener);
        }
    }

    // A member DECL of a namespace that a file of OPENER opens.  A namespace
    // that a library file opens, such as std, holds the declarations of the
    // files under the root that open it again.  A file under the root can
    // also specialize a class template of the library there, such as
    // std::hash, and the specialization is no member of its namespace.  The
    // quarantine rule reads only the specializations of a declaration of a
    // library file in each namespace, and the family does so in a namespace
    // that a library file opens.  The contract rule reads no declaration of a
    // library file.  A function or a variable asks for its place only when a
    // test that reads no place admits it, so the walk reads no place for each
    // declaration of a file that no reader reads.
    void member(tree decl, Readers readers, Opener opener) {
        switch (TREE_CODE(decl)) {
            case NAMESPACE_DECL:
                if (DECL_NAMESPACE_ALIAS(decl) == NULL_TREE) {
                    namespace_decl(decl, readers);
                } else if (readers.has(Reader::quarantine)) {
                    read_namespace_alias(decl);
                }
                return;
            case TREE_LIST:
                if (TREE_VALUE(decl) != NULL_TREE && TREE_CODE(TREE_VALUE(decl)) != TREE_LIST) {
                    member(TREE_VALUE(decl), readers, opener);
                }
                return;
            case OVERLOAD:
                for (ovl_iterator candidate(decl, true); candidate; ++candidate) {
                    if (TREE_CODE(*candidate) != OVERLOAD) {
                        member(*candidate, readers, opener);
                    }
                }
                return;
            default:
                break;
        }
        if (!DECL_P(decl) || DECL_IS_UNDECLARED_BUILTIN(decl) || is_erroneous_decl(decl)) {
            return;
        }
        if (in_library_file_at(DECL_SOURCE_LOCATION(decl))) {
            readers = readers.without(Reader::contract);
            Readers specialized = opener == Opener::library ? readers : readers.without(Reader::family);
            if (!specialized.is_empty() && is_class_template(decl)) {
                specializations(decl, specialized);
            }
            readers = readers.without(specialized);
            if (readers.is_empty()) {
                return;
            }
        }
        bool const is_quarantine_read = readers.has(Reader::quarantine);
        bool const is_family_read = readers.has(Reader::family);
        if (TREE_CODE(decl) == FUNCTION_DECL && readers.has(Reader::contract)) {
            check_contracts(decl);
        }
        switch (TREE_CODE(decl)) {
            case TEMPLATE_DECL:
                template_decl(decl, readers);
                break;
            case TYPE_DECL:
                if (DECL_IMPLICIT_TYPEDEF_P(decl) && CLASS_TYPE_P(TREE_TYPE(decl))) {
                    class_type(TREE_TYPE(decl), false, readers);
                    break;
                }
                if (is_quarantine_read && !DECL_ARTIFICIAL(decl)) {
                    check_alias(decl);
                }
                if (is_family_read) {
                    family->alias(decl, false);
                }
                break;
            // A friend that a class template injects is an instantiation.
            case FUNCTION_DECL:
                if (has_lang_template_info(decl) && !DECL_TEMPLATE_SPECIALIZATION(decl)) {
                    break;
                }
                if (is_quarantine_read) {
                    read_function(decl, false);
                }
                if (is_family_read) {
                    family->function(decl, false);
                }
                break;
            // A variable that the front end declares, such as the object of a
            // template argument of a class type, is no declaration of the code.
            case VAR_DECL:
                if (has_lang_template_info(decl) || DECL_ARTIFICIAL(decl)) {
                    break;
                }
                if (is_quarantine_read) {
                    read_variable(decl, false);
                }
                if (is_family_read) {
                    family->variable(decl, false);
                }
                break;
            default:
                break;
        }
    }

    // The template TEMPLATE_DECL: its pattern, and each specialization of a
    // class template.  The quarantine rule reads the pattern only in a file
    // that it walks (is_worth_a_walk), and each reader reads the
    // specializations of a class template of each file.
    void template_decl(tree template_decl, Readers readers) {
        readers = enter(template_decl, readers);
        tree result = DECL_TEMPLATE_RESULT(template_decl);
        if (readers.is_empty() || result == NULL_TREE) {
            return;
        }
        bool const is_quarantine_read =
            readers.has(Reader::quarantine) && is_worth_a_walk(DECL_SOURCE_LOCATION(template_decl));
        bool const is_family_read = readers.has(Reader::family);
        if (TREE_CODE(result) == FUNCTION_DECL && readers.has(Reader::contract)) {
            check_contracts(result);
        }
        if (is_class_template(template_decl)) {
            if (is_quarantine_read) {
                read_class_template(template_decl, result);
            }
            Readers pattern_readers = is_quarantine_read ? readers : readers.without(Reader::quarantine);
            class_type(TREE_TYPE(result), true, pattern_readers);
            specializations(template_decl, readers);
            return;
        }
        if (is_quarantine_read) {
            read_template(template_decl, result);
        }
        if (!is_family_read) {
            return;
        }
        if (TREE_CODE(result) == FUNCTION_DECL) {
            family->function(result, true);
        } else if (VAR_P(result)) {
            family->variable(result, true);
        } else if (TREE_CODE(result) == TYPE_DECL && !DECL_IMPLICIT_TYPEDEF_P(result)) {
            family->alias(result, true);
        }
    }

    // The partial and the explicit specializations of the class template
    // TEMPLATE_DECL.  The template records them, and they are no members of
    // their namespace.  A quarantined file can specialize a template of fixy,
    // so the walk reads the specializations of each class template that it
    // meets.  The contract rule reads no explicit specialization: a member of
    // one is no template, and the hooks of the rule see it.
    void specializations(tree template_decl, Readers readers) {
        for (tree entry = DECL_TEMPLATE_SPECIALIZATIONS(template_decl); entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
            tree partial = TREE_VALUE(entry);
            if (partial != NULL_TREE && TREE_CODE(partial) == TEMPLATE_DECL) {
                this->template_decl(partial, readers);
            }
        }
        Readers const explicit_readers = readers.without(Reader::contract);
        for (tree entry = DECL_TEMPLATE_INSTANTIATIONS(template_decl);
             !explicit_readers.is_empty() && entry != NULL_TREE; entry = TREE_CHAIN(entry)) {
            tree specialization = TREE_VALUE(entry);
            if (specialization != NULL_TREE && CLASS_TYPE_P(specialization)
                && CLASSTYPE_TEMPLATE_SPECIALIZATION(specialization) && !uses_template_parms(specialization)) {
                class_type(specialization, false, explicit_readers);
            }
        }
    }

    // The class TYPE and its members.  The quarantine rule reads the members
    // of a class of a file that it walks (is_worth_a_walk), the family of a
    // file that it reads (property_place), and the contract rule of each class
    // that the walk gives it.  IS_PATTERN is true for the pattern of a class
    // template and for each class inside it.  A friend that a class template
    // defines is no member of a namespace, and the list of the class template
    // holds it.  The contract rule reads the friends of each class.
    void class_type(tree type, bool is_pattern, Readers readers) {
        tree main_type = TYPE_MAIN_VARIANT(type);
        if (!CLASS_TYPE_P(main_type) || LAMBDA_TYPE_P(main_type)) {
            return;
        }
        readers = enter(main_type, readers);
        tree decl = TYPE_MAIN_DECL(main_type);
        location_t location = decl != NULL_TREE ? DECL_SOURCE_LOCATION(decl) : UNKNOWN_LOCATION;
        if (readers.has(Reader::quarantine) && (decl == NULL_TREE || !is_worth_a_walk(location))) {
            readers = readers.without(Reader::quarantine);
        }
        if (readers.has(Reader::family) && (decl == NULL_TREE || property_place(location).file == nullptr)) {
            readers = readers.without(Reader::family);
        }
        if (readers.is_empty()) {
            return;
        }
        bool const is_quarantine_read = readers.has(Reader::quarantine);
        bool const is_family_read = readers.has(Reader::family);
        if (is_quarantine_read) {
            read_bases(main_type, location);
        }
        if (is_family_read) {
            family->class_type(main_type);
        }
        for (tree member = TYPE_FIELDS(main_type); member != NULL_TREE; member = DECL_CHAIN(member)) {
            class_member(member, is_pattern, readers);
        }
        for (tree entry = CLASSTYPE_DECL_LIST(main_type); readers.has(Reader::contract) && entry != NULL_TREE;
             entry = TREE_CHAIN(entry)) {
            if (TREE_PURPOSE(entry) == NULL_TREE) {
                contract_friend(TREE_VALUE(entry));
            }
        }
        if (!is_pattern) {
            return;
        }
        if (is_quarantine_read) {
            read_class_list(main_type);
        }
        for (tree entry = CLASSTYPE_DECL_LIST(main_type); is_family_read && entry != NULL_TREE;
             entry = TREE_CHAIN(entry)) {
            tree befriended = TREE_PURPOSE(entry) == NULL_TREE ? TREE_VALUE(entry) : NULL_TREE;
            if (befriended != NULL_TREE && TREE_CODE(befriended) == TEMPLATE_DECL) {
                template_decl(befriended, Readers(Reader::family));
            } else if (befriended != NULL_TREE && TREE_CODE(befriended) == FUNCTION_DECL) {
                family->function(befriended, true);
            }
        }
    }

    // One friend BEFRIENDED of a class, for the contract rule (class_type): a
    // function, a template, or a class of a file under the root.
    void contract_friend(tree befriended) {
        if (!is_contract_decl(befriended)) {
            return;
        }
        Readers const contract_only(Reader::contract);
        switch (TREE_CODE(befriended)) {
            case FUNCTION_DECL:
                check_contracts(befriended);
                break;
            case TEMPLATE_DECL:
                template_decl(befriended, contract_only);
                break;
            case TYPE_DECL:
                if (DECL_IMPLICIT_TYPEDEF_P(befriended) && !DECL_SELF_REFERENCE_P(befriended)
                    && CLASS_TYPE_P(TREE_TYPE(befriended))) {
                    class_type(TREE_TYPE(befriended), false, contract_only);
                }
                break;
            default:
                break;
        }
    }

    // One member MEMBER of a class, for READERS (class_type).  The contract
    // rule reads no member of a library file, and no data member.
    void class_member(tree member, bool is_pattern, Readers readers) {
        if (readers.has(Reader::contract) && TREE_CODE(member) != FIELD_DECL && !is_contract_decl(member)) {
            readers = readers.without(Reader::contract);
        }
        bool const is_quarantine_read = readers.has(Reader::quarantine);
        bool const is_family_read = readers.has(Reader::family);
        if (TREE_CODE(member) == FUNCTION_DECL && readers.has(Reader::contract)) {
            check_contracts(member);
        }
        switch (TREE_CODE(member)) {
            case FIELD_DECL:
                if (DECL_NAME(member) == NULL_TREE && ANON_AGGR_TYPE_P(TREE_TYPE(member))) {
                    class_type(TREE_TYPE(member), is_pattern, readers);
                } else if (!DECL_ARTIFICIAL(member)) {
                    if (is_quarantine_read) {
                        read_field(member, is_pattern);
                    }
                    if (is_family_read) {
                        family->field(member, is_pattern);
                    }
                }
                break;
            case VAR_DECL:
                if (is_quarantine_read) {
                    read_variable(member, is_pattern);
                }
                if (is_family_read) {
                    family->variable(member, is_pattern);
                }
                break;
            case FUNCTION_DECL:
                if (is_quarantine_read) {
                    read_function(member, is_pattern);
                }
                if (is_family_read) {
                    family->function(member, is_pattern);
                }
                break;
            case TYPE_DECL:
                if (DECL_SELF_REFERENCE_P(member)) {
                    break;
                }
                if (DECL_IMPLICIT_TYPEDEF_P(member) && CLASS_TYPE_P(TREE_TYPE(member))) {
                    class_type(TREE_TYPE(member), is_pattern, readers);
                    break;
                }
                if (is_quarantine_read && !DECL_ARTIFICIAL(member)) {
                    check_alias(member);
                }
                if (is_family_read) {
                    family->alias(member, is_pattern);
                }
                break;
            case TEMPLATE_DECL:
                template_decl(member, readers);
                break;
            case USING_DECL:
                if (is_quarantine_read) {
                    check_using(member);
                }
                break;
            default:
                break;
        }
    }
};

// The facts of the body of each function that is not a template, at
// PLUGIN_PRE_GENERICIZE (the walk).
void on_pre_genericize_property(void* gcc_data, void*) {
    tree function = static_cast<tree>(gcc_data);
    if (function == NULL_TREE) {
        return;
    }
    // A public getter of a class of a base file, for guards_storage (the
    // surface).
    tree owner = DECL_CONTEXT(function);
    if (DECL_LANG_SPECIFIC(function) != nullptr && DECL_IOBJ_MEMBER_FUNCTION_P(function) && is_public_member(function)
        && owner != NULL_TREE && CLASS_TYPE_P(owner) && can_hand_out(function) && in_base_file(function)
        && returns_only_public_subobjects(function, owner)) {
        subobject_getters.insert(static_cast<int>(DECL_UID(function)));
    }
    // A function with a name of kAccessors, and each member function that
    // hands out a raw reference or pointer, which a getter can call on a part
    // (the rule escape-doors, is_part_function).  The surface of a class of a
    // base file reads the functions of a public base in each file, so the fact
    // of a getter name has no file test.  A member function of a library file
    // with a different name gets no fact, so a chain through it fails closed.
    bool const is_member = DECL_LANG_SPECIFIC(function) != nullptr && DECL_OBJECT_MEMBER_FUNCTION_P(function);
    if (is_accessor_name(DECL_NAME(function))
        || (is_member && returns_raw(function) && !in_library_file_at(DECL_SOURCE_LOCATION(function)))) {
        getter_facts[DECL_UID(function)] = read_getter(function);
    }
    if (!is_mint(function) || is_in_instantiation(function)
        || property_place(DECL_SOURCE_LOCATION(function)).file == nullptr) {
        return;
    }
    state.defined_functions.insert(DECL_UID(function));
    if (is_borrow_projection(DECL_SAVED_TREE(function))) {
        state.projection_bodies.insert(DECL_UID(function));
    }
}

}  // namespace

void note_borrowed_parameter(tree function, tree parameter, int index) {
    note_borrow_claim(function, parameter, index);
}

bool is_lifetime_bound_parameter(tree parameter) { return is_marked_parameter(parameter); }

// The walk of the quarantine rule alone for the class TYPE of a body and for
// its members (DeclarationWalk).  IS_PATTERN is true in a template.
void walk_class(tree type, bool is_pattern) {
    DeclarationWalk walk;
    walk.class_type(type, is_pattern, Readers(Reader::quarantine));
}

// One walk of each namespace for the quarantine rule, the family declaration
// property and the contract rule (DeclarationWalk), at the end of the parse.
void walk_declarations() {
    FamilyReader family;
    DeclarationWalk walk{&family};
    walk.namespace_decl(global_namespace, Readers::each());
    report_stubs(family.stubs);
    report_lifetime_claims();
    report_borrow_claims();
}

// The error of one finding of the kind thread-bound-static or loan-key-static
// (the thread-bound statics, the loan-key statics), in each mode.  The message
// does not start with "quarantine: ", so a regex of a negative fixture reads
// it.
void report_static_reach(const Finding& finding) {
    if (finding.kind == Kind::loan_key_static) {
        error_at(finding.spelling,
                 "an object with static or thread storage duration reaches a loan key, a keyed owner or an owner of "
                 "the base through a path that is not const, so a body with no capture reaches it: %s",
                 finding.entity.c_str());
        inform(finding.spelling,
               "the gate of a frame door reads what the body captures, and a body that captures nothing reaches this "
               "object, so it could open a second frame of an owner, or end or replace an owner while a frame of the "
               "owner lends it");
        inform(finding.spelling,
               "keep the key and the owner in objects of automatic storage duration, or make the path const");
        return;
    }
    error_at(finding.spelling,
             "an object with static storage duration holds a value of a class that states %<thread_bound%> or "
             "%<no_static_storage%>, so each thread reaches it: %s",
             finding.entity.c_str());
    inform(finding.spelling,
           "one thread can park a value of one owner thread in the object, and a different thread can take it out "
           "with no door of %<foundation/Transfer.h%>");
    inform(finding.spelling, "keep the value in an object of automatic storage duration, give it to a door of "
                             "%<foundation/Transfer.h%>, or make the object %<thread_local%>");
    inform(finding.spelling, "a test of this refusal is a fixture that must not compile");
    inform(finding.spelling, "a run-time test of the check of a thread-bound object crosses the address as a number "
                             "word, which the rule does not see by design");
}

// Registers the attributes of the family, the hooks of the foreign symbols
// and of the facts of a body.
void register_declarations(const char* plugin_name) {
    register_callback(plugin_name, PLUGIN_ATTRIBUTES, on_register_attributes, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_DECL, on_finish_variable, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_PARSE_FUNCTION, on_finish_function, nullptr);
    register_callback(plugin_name, PLUGIN_PRE_GENERICIZE, on_pre_genericize_property, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_DECL, on_finish_stub_declaration, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_DECL, on_finish_lifetime_declaration, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_DECL, on_finish_instance_static, nullptr);
    register_callback(plugin_name, PLUGIN_START_PARSE_FUNCTION, on_start_function_property, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_PARSE_FUNCTION, on_finish_function_property, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_TYPE, on_finish_witness_type, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_TYPE, on_finish_lifetime_type, nullptr);
}

}  // namespace crucible_plugin

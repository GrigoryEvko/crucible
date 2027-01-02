// The family view escape: the rule view-escape.  A function returns a
// borrow, and the borrow names an object that ends with the frame of the
// function: a local, a parameter by value or a temporary.  A read of the
// result then reads a dead stack frame.  The rule refuses each such return.
//
// Borrow
//   A type holds a borrow when it is a reference or a pointer, or a class that
//   states refers{}, refers_unique{} or refers_deep{} of
//   include/foundation/Transfer.h, such as a View or a Ref, at each depth of
//   its bases and its members.  A class of the base that states by_arguments
//   owns an object of each type argument that the mark names, as a Box does,
//   so the walk reads those arguments and no member.  The rule trusts the mark
//   only in a class of the base, and reads the members of a marked class
//   outside it.  A class that states payload_cell{} holds the object of its
//   first type argument in its own bytes, as an Option does, so the walk reads
//   that argument too.  A class that states one of the three refers marks names
//   its target: the type that its statement names, as refers_deep{^^T} names T,
//   or else its first type argument (borrow_target of plugin.cpp).  A class of the
//   base that states owns_its_storage{} holds a borrow only through its type
//   arguments: its pointers name its own storage.  So a Box of an arena holds no
//   borrow, and the object of a door of the Box is the Box (the marked owners).
//   An owner of Views holds a borrow, also when its mark states the contrary.  A
//   class of the base that states refers_static{}, such as a StaticText, holds
//   no borrow: its pointers name static storage (the static texts).  The rule
//   reads each function whose return type holds a borrow.
//
// Origins
//   The origins of an expression are the objects that its borrow can name.
//   Each borrow of the base comes from a door of the base: to(), erase_brand(),
//   view(), get(), append(), and the constructors of a View and a Ref.  A
//   function or a constructor outside the base, a helper or a closure, can pass
//   such a borrow on.  So the rule follows a call of each function:
//     * an argument by reference names an object.  When the type of the
//       object holds a borrow, the result can carry that borrow on, as
//       expect() of a Result of a Ref does, so the origins are the origins of
//       the object.  Each other object, such as an owner or an int, is the
//       object that the result borrows.  So does the object parameter of a
//       member
//     * an argument at each other parameter of pointer type is a pointer
//       value, as the data of from_blob(void*) is.  When a borrow of the
//       result can carry on a borrow of the type of the parameter
//       (could_forward), the origins are the origins of the pointer.  So the
//       result of a pointer to void names the object of the pointer, and a
//       result whose target no int holds names no object of a pointer to int
//       (the pointer values)
//     * an argument by value whose type holds a borrow gives its own origins,
//       as the Ref of erase_brand(ref) does
//     * a constructor builds the object of its first argument, which is no
//       origin
//   A function of the namespace std that gives a reference, such as
//   std::move or std::as_const, gives the object of its first argument.  A
//   local that holds a borrow has the origins of its initializer, of each
//   assignment of it or of its members, of each constructor that builds it in
//   place, and of each call that can store into it (the stores into a holder).
//   A local reference keeps two sets: the objects that it names, and
//   the origins of the borrows that those objects hold.  A read of its value
//   has the second set, and the reference as a value has the first.  A call
//   that gives a reference to a value that holds a borrow, as the hook of a
//   structured binding and a door of a part do, names an argument that holds
//   that part, and a read through it has the origins of the part.  A class
//   that holds a borrow, such as a class with a pointer member, is also an
//   object that a result names when a target of the result is its own class,
//   as a Ref of it is, or a part that it holds in its bytes or its storage, as
//   a View of its elements is.  A borrow of a type of one byte, raw bytes or
//   characters, names the bytes of each object only at a parameter that takes
//   an object of each class, as bytes(T const&) does, through a byte borrow
//   that a call carries on, and at a char or byte pointer that a cast makes
//   from an object of another type (the byte reading of could_name).  At each
//   other call it names an object that holds such bytes.  An owner of the
//   namespace std with an end owns the storage of its pointers, as route.cpp
//   reads it, so it holds a borrow only through its type arguments.  A member
//   of an object has the origins of the object.  A conversion, a conditional,
//   a comma and a temporary pass their
//   origins on, and a pair of no value passes the origins of its two operands
//   on, as the return of a named object with an end sets a sentinel after the
//   value.
//
// Runs outside
//   A region of fixy/OwnedRegion.h holds a run in storage that it does not
//   own, such as an arena: its state states releases_nothing of
//   include/foundation/core/Owner.h, so the end of its core is trivial.  Only
//   the walk of the stores reads this property (OutsideRuns), and only on an
//   owner of the namespace foundation or fixy (outside_run_core): no element
//   of the run is a part of the region, and a run that a door takes from a
//   region names no region, also at a parameter that CRUCIBLE_LIFETIMEBOUND
//   marks.  So a constructor that consumes a region keeps its run, as
//   fixy/SharedRegion.h does.  In each walk such an owner holds a borrow of the
//   storage of its run.  mint_owned_region marks its arena, so a region of a
//   local arena leaves the frame through no return and no store.  A mint with
//   no mark hides the storage, as mint_foreign_owned_region does.  So the walk
//   of the returns keeps the region as an origin of its run too, and the return
//   of a run of a local region stays a finding.
//
// Marked owners
//   A parameter that CRUCIBLE_LIFETIMEBOUND marks states that the result
//   borrows its argument.  So the object of an argument at a marked parameter
//   of a door of the base is an origin of the call, also when the result names
//   no part of its type.  An arena gives a Ref of an int, and it holds no int.
//   The rule reads the mark only for an owner: an object that holds no borrow,
//   or a class that states owns_its_storage{} of
//   include/foundation/core/Owner.h, whose pointers name its own storage, and
//   whose type arguments hold no borrow (owns_storage_of_no_borrow).  The
//   result of a door that takes a View or a Ref borrows the target of that
//   borrow, which the origins above follow.  An arena that a Box holds is the
//   object of the door operator-> of the Box, so a Ref of such an arena has
//   the Box as its origin.  Only a class of the namespace foundation or fixy
//   drops its pointers from the borrow this way, and the rule base-namespace
//   keeps each such class in the base.
//
// Objects of the process and of a call
//   Only ref_of_static of foundation/core/Ref.h gives the brand of static storage,
//   and nothing ends its object.  Only the owner of a scope door, such as the arena of
//   with_bump_arena, gives a borrow the brand of the call of the door, and the object
//   lives to the end of that call.  So a return of a value whose each borrow has an owner
//   of one of the two brands gives no finding (can_hold_ending_borrow).  The rule reads
//   the brand at the position of the owner alone (owner_brand_of): an element of a View
//   can be a StaticStorageBrand, and that View names its elements and no object of the
//   process.  The scope door itself gives no value of its own brand back: LeavesScope of
//   foundation/core/ScopeMint.h refuses it, and the kind scope-return of linear.cpp asks
//   each scope mint for that gate.
//
// Finding
//   escaped-borrow   a return whose value has an origin that ends with the
//                    frame: a local of automatic storage, a parameter by
//                    value, a temporary of the full expression, a parameter
//                    by an rvalue reference to a value that holds no borrow,
//                    or a capture by value of a closure
//   stored-borrow    a store of a value with such an origin into an object
//                    that outlives the frame, and a store of a borrow of an
//                    object of the caller into an object of static or
//                    thread storage (the stores)
//   The entity is the object.  A parameter by an rvalue reference is often a
//   forwarding T&& that deduced a value: the caller gave a temporary, which
//   ends with the full expression of the call.  A result by an rvalue
//   reference forwards such a parameter on, as get of an rvalue Record does,
//   so it is no finding.  The rule reads the call operator of a closure as a
//   function, and a capture by value lives in the closure object, which a
//   call of a temporary closure ends with the full expression.  A function that returns a borrow of a
//   parameter by reference names an object of its caller, which is no
//   finding.  The kind missing-mark of the rule lifetime-twin asks such a
//   function to mark the parameter, so the caller cannot give a temporary.
//
// Limits
//   The rule reads one body.  A call reads the signature of its callee and not
//   its body, so a function that gives back a borrow of a second argument by
//   reference, or of an object that no argument names, hides that origin.  A
//   borrow that passes through a field of a closure that the function keeps
//   gives no origin.  The two exceptions of
//   the linear design hold: a function returns
//   a borrow of a parameter that it marks, and a class that cannot move or
//   copy holds a view of a member that it declares first.  Neither of the two
//   meets a return or a store of a borrow of a local.  A refers mark whose
//   statement names no type that the plugin can read, such as the unknown type
//   of an unresolved overloaded function, names the first type argument as its
//   target.
//
// Open bodies
//   A body can name an owner of a class that is incomplete there, and the unit
//   can complete the class later.  The rule cannot tell whether such an owner
//   holds a borrow, so it reads the body again at the end of the unit, on a copy
//   (the kept bodies of plugin.cpp).  Only the last reading gives findings.
//
// Kept answers
//   The rule keeps three answers to the end of the unit: whether a type holds a
//   borrow, whether it holds a borrow that the statics read, and whether a
//   whole holds a part of a type (holds_own_part).  The key of each answer is a
//   TYPE_UID, which no collection reuses, so no table holds a tree.  A table
//   keeps only an answer whose walk read each part, so no class that the unit
//   completes later changes it.  The argument kept-check of
//   plugin.cpp walks each kept answer again at each use, and gives an error at a
//   difference.  The targets and the held types of a type are kept answers of
//   route.cpp (the answers there).
//
// Stores
//   A function can also keep a borrow past its frame with no return: it
//   stores the borrow into an object that outlives the frame.  Such an object
//   is the object of a parameter by reference, an object of the caller that a
//   closure captures by reference, a member of the object of a member function
//   or of a constructor (a capture by value is a member of the closure object
//   of a call operator), or an object of static or thread storage, through its
//   members and its elements.  The rule reads each assignment and
//   initialization of such an object, each call of its assignment operator,
//   each constructor that builds it in place, and each call that can store
//   into it (the stores into a holder), when its type holds a borrow.  The
//   stored value has the origins of a returned value.  So an arm of a match
//   that stores a borrow of its payload into a keeper that it captures by
//   reference is a finding, as the same store through a parameter by
//   reference is.
//   The target of a store can also be a second name of such an object: a local
//   reference, a local pointer, the pointer this as a capture of a closure, a
//   name of a structured binding over a reference, or a reference or a pointer
//   that a call gives, as a Ref and its arrow do.  Then a walk of its own gives
//   each object that the name can name (name_store_objects), and one object
//   outside the frame makes the store count.  A name keeps each object that the
//   body gives it, in no order, so a pointer that first names an object of the
//   caller and then a local counts as a name of the two (fail closed).
//   A borrow that the caller gave names an object of the caller too.  It is a
//   parameter by value or a capture by value whose type is a pointer or states a
//   borrow, such as a Ref, or an object of the caller holds it.  Such a held
//   borrow is a member of the object of the member function, as in
//   `owner_->first = local.view()`, a member of a parameter, the pointer behind
//   the arrow of a class, or a pointer behind a pointer (outer_root).  The holder
//   can end with the frame, so the target is an origin of its own
//   (is_borrowed_target).  A body that gives a held pointer a local first is an
//   error too (fail closed).
//   Only the walk of the places asks whether an argument of a call can give a
//   place for writing (lends_only_for_reading).  So a key by a const reference
//   beside a local table is no place of the store.  The walks of the values and
//   of the returns do not ask it, because a borrow of a const local ends too.
//   This walk does not follow a name that comes out of a borrow: the element that a
//   range loop reads out of an Option or of a list of borrows of the caller, the
//   target of a pointer behind a local pointer, as `**second`, the result of std::ref,
//   and the reference that a call through a function pointer gives.  For these,
//   live.cpp reads the loans of the name, and it refuses the store when each object
//   that the name can stand for belongs to the caller (the borrows of a local).
//   The rule does not follow these names, and a store through one of them
//   compiles (fail open):
//     - the target of a pointer or of a borrow that an object of static storage
//       holds, such as the FILE behind stderr
//     - a reference member of a local object, as `link.to.first`.  The walk
//       follows a pointer member of a local object
//     - an element of a local array of pointers
//     - the result of std::tie, whose class holds the pointer of its argument,
//       and an iterator of a std::vector, also the one of a range loop
//     - an owner that moves out of an object of the caller and back into it
//     - the storage of a placement new
//     - a place that a callee gives through a const_cast of a const argument.
//       The kind const-cast of the rule banned refuses the cast in include/,
//       src/ and vessel/
//   The unit limits of the control control-live-limits pins most of these names, so
//   a change of the walk that follows one of them shows there.
//   The rule refuses a correct store behind a pointer member of a local object when
//   a second member of the object holds a pointer of the same class to an object of
//   the caller (fail closed).  The walk keeps one set of origins for a whole object.
//   The error then names the local, and two ways out: a store through the name of the
//   local itself, and a local object for each of the two pointers.
//   The rule refuses these correct stores into a local (fail closed), because
//   only the types of a call tell which argument its result names:
//     - a call that also takes a link of the same class with no const, as
//       `mine.after(before).kept` with a member `Linked* next`
//     - an algorithm of std over a local run whose closure captures an object of
//       that class by a reference with no const.  A const reference is enough
//       to read it
//     - a local that holds a link to the caller with no const, when a call gives
//       a part of the local itself, as `helper.row().kept` with a member
//       `Table* table`.  With a member `Table const* table` it compiles
//   A name of a structured binding over a reference stands for its part when
//   the walk cannot name the object of the part, such as an element behind a
//   cursor (add_bound_objects).  The object can be a local, so the borrow
//   counts as one of the frame (fail closed).
//   An object of static or thread storage also outlives each caller.  So for a
//   store into such an object, the walk gives the objects of the caller as
//   origins too: a parameter by reference, a capture by reference and the
//   object parameter this.  Such a store admits only an origin of static
//   storage, and a store into an object of thread storage also an origin of
//   thread storage.  So a static closure that captures a parameter by
//   reference, and a static reference bound to a parameter, are a finding: the
//   first call binds the static, and a later call reads the object of an
//   earlier caller after its end.  A store whose value has no origin, such as
//   the reference of a call with no argument, gives no finding.
//
// Stores into a holder
//   A call can store a borrow of one argument into the object of another
//   argument, a holder, as append of a list of Views stores its View.  The rule
//   does not read the body of the callee, so it reads each such call as a
//   store (fail closed).  A holder is an argument by a reference or a pointer
//   that is not const, also the object of a member function, of a type that
//   can hold a borrow (holder_class).  A const one is a holder only when its
//   class has a mutable member that holds a borrow.  The call can store
//   another argument when the type of its parameter, with no reference and no
//   const, holds a borrow and the class of the holder keeps a value of that
//   type: as a type argument, as the type of a member, or as such a type of a
//   base or of the class of a member, at each depth (carries_type).  So a call
//   that gives a View to an object with a list of Views as a member is a store.
//   Then the store copies the borrows of that argument.  An argument at a
//   parameter that CRUCIBLE_LIFETIMEBOUND marks is stored itself, also when the
//   holder keeps it only through a Ref: the mark states the store, and the kind
//   unmarked-store of the rule lifetime-twin asks a body that stores a parameter
//   for the mark.  A marked parameter by value ends with the call, so its mark
//   states that the callee keeps the borrow that the value holds.  Then a holder
//   that can carry this borrow on takes it, as a View that gets a second View
//   does.  The same mark can also state that only the result borrows the value,
//   and the rule cannot tell the two apart (fail closed).
//   A local holder takes those origins, and a holder outside the
//   frame is a store (the stores).  The holder itself is no origin of its own
//   store, because the call writes that storage.  The cost: a callee that
//   keeps the address of an argument by a reference in a raw pointer member
//   gives no origin.  Outside the base, such a member is a finding of the
//   rule quarantine.  A door that keeps no argument of such a type gives a
//   false origin, which a return of the holder shows.
//
// Statics
//   An object of static or thread storage duration lives past each frame, so
//   a borrow in it can name an object that ends first, whatever its brand: a
//   store can come from each function of the program, also through a member
//   function of the object, which the walk of the stores does not see.  So an
//   object of static or thread storage duration whose type holds a borrow
//   type of the base is the kind static-borrow: a variable of namespace
//   scope, a static data member and a static local, also a thread_local one.
//   A borrow type is a class that states refers, refers_unique or
//   refers_deep of foundation/Transfer.h.  The walk reads the bases and the
//   fields of a class and the type arguments that an owner holds, as the walk
//   of the borrow does.  It also reads the first type argument of a class that
//   states object_in_raw_words{}, as an Immortal does.  It reads no pointer and
//   no reference, which the rule quarantine counts.  Two borrows name an
//   object of static storage, and the kind admits them:
//     * a borrow type whose template arguments name StaticStorageBrand of
//       foundation/Brand.h, such as the Ref of ref_of_static, whose door
//       proves the static storage of its object
//     * a borrow in a const object whose constant initializer holds only
//       addresses of objects of static storage, or no address, and whose
//       type holds no mutable data member that holds a borrow.  The compiler
//       fixes such an address, and no store can change a const object, apart
//       from a store through a mutable member.
//   A const object with a dynamic initializer is a finding: its initializer
//   runs a function whose body the rule does not read.
//   A raw pointer in static storage is no borrow type.  A function that puts
//   an address out of a parameter there states it with CRUCIBLE_LIFETIMEBOUND
//   (the static stores of keep.cpp).  The mark states it only when the result
//   holds no borrow and no other parameter names an object that can keep one
//   (mark_states_static_store).  Then a call stores the object of that argument
//   in static storage.  So each object that does not live as long as the process
//   is the kind stored-borrow there: a local, a temporary, a capture, an object
//   of thread storage, and a parameter of the caller.  A parameter with the same
//   mark passes, because the caller of that function answers for the object.
//   The mark of a template is one text for all of its instances.  So for a
//   callee with no body in the unit it states no such store when the result or a
//   different parameter depends on a template argument, as the result of
//   with_arena_frame() does (is_mark_of_each_instance, fail open).
//
// Retirement
//   A View with a brand or a lifetime parameter would carry this fact in its
//   type, as a borrow of Rust carries its lifetime.  C++ gives neither today,
//   so the plugin holds it.
//
// Errors
//   The census of the tree, the parse presets and the units of bench-fuzz,
//   gave no finding.  So each finding is a compile error in each build and each
//   mode (is_each_mode_kind of plugin.h), and an opt-out region covers it.  The
//   message does not start with "quarantine: ", so the driver of the negative
//   fixtures keeps it.

#include "plugin.h"

namespace crucible_plugin {

namespace {

// The deepest walk of an expression.  It only guards the stack, as kTypeDepth
// of plugin.h guards the stack of a walk of a type, and each walk that reaches
// its bound fails closed.  A walk of the origins that reaches it gives the
// origin error_mark_node, an object behind the bound (is_beyond_bound).
constexpr int kEscapeDepth = kTypeDepth;

// True for the origin of an expression that lies deeper than kEscapeDepth: an
// object that the walk cannot name, so it can end with the frame.
bool is_beyond_bound(tree origin) { return origin == error_mark_node; }

// The marks of the borrow of the borrow.
struct EscapeNames {
    tree transfer = NULL_TREE;
    tree refers = NULL_TREE;
    tree refers_unique = NULL_TREE;
    tree refers_deep = NULL_TREE;
    tree owns_by_number = NULL_TREE;
    tree refers_by_number = NULL_TREE;
    tree refers_static = NULL_TREE;
    tree payload_cell = NULL_TREE;
    tree foundation = NULL_TREE;
    tree fixy = NULL_TREE;
    tree std_name = NULL_TREE;
};

EscapeNames escape_names;

// The answers of holds_borrow, of can_hold_ending_borrow and of
// holds_unstatic_borrow (ReachWalk), by TYPE_UID, which no collection reuses.  A
// walk keeps only a final answer, and no collection runs inside a walk, so the
// tables hold no tree and each answer holds to the end of the unit (the collections
// of plugin.h).
ReachAnswers borrow_classes;
ReachAnswers ending_borrow_classes;
ReachAnswers unstatic_borrow_classes;

bool carries_mark(tree type, tree name) {
    return carries_base_annotation(TYPE_ATTRIBUTES(type), name, escape_names.transfer);
}

}  // namespace

// True for a type or a declaration of the namespace foundation or fixy, or of
// a namespace inside them.  The rule base-namespace refuses a class of these
// namespaces in a file outside the base.
bool is_of_base_namespace(tree entity) {
    tree top = top_namespace(entity);
    return top != NULL_TREE && top != global_namespace
        && (DECL_NAME(top) == escape_names.foundation || DECL_NAME(top) == escape_names.fixy);
}

namespace {

// True for a class of the namespace foundation or fixy with a base OwnerCore
// of include/foundation/core/Owner.h, the template of the base: an owner of
// the base that holds its storage alone.  The core asks that its Owner is a
// class of the two namespaces, so a class outside the base is no owner on the
// core, and neither is a class on a template of another namespace with the
// name OwnerCore.
bool is_owner_core_class(tree type) {
    static tree const owner_core = get_identifier("OwnerCore");
    if (!is_of_base_namespace(type)) {
        return false;
    }
    tree binfo = TYPE_BINFO(type);
    for (unsigned index = 0; binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        tree base = BINFO_TYPE(BINFO_BASE_BINFO(binfo, index));
        tree info = base != NULL_TREE && CLASS_TYPE_P(base) ? CLASSTYPE_TEMPLATE_INFO(base) : NULL_TREE;
        if (info != NULL_TREE && DECL_NAME(TI_TEMPLATE(info)) == owner_core
            && is_of_base_namespace(TI_TEMPLATE(info))) {
            return true;
        }
    }
    return false;
}

}  // namespace

// The base OwnerCore of include/foundation/core/Owner.h of an owner of the
// namespace foundation or fixy whose core releases nothing at its end, or
// null.  The state of such a core states releases_nothing (ReleasesNothing),
// so the end of the core is trivial.  Such an owner, a region, holds a run in
// storage that it does not own, such as an arena.  No element of the run is
// a part of the owner, and the end of the owner ends no element (the runs
// outside).
tree outside_run_core(tree type) {
    static tree const owner_core = get_identifier("OwnerCore");
    type = TYPE_MAIN_VARIANT(type);
    if (!CLASS_TYPE_P(type) || !is_of_base_namespace(type)) {
        return NULL_TREE;
    }
    tree binfo = TYPE_BINFO(type);
    for (unsigned index = 0; binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        tree base = BINFO_TYPE(BINFO_BASE_BINFO(binfo, index));
        tree info = base != NULL_TREE && CLASS_TYPE_P(base) ? CLASSTYPE_TEMPLATE_INFO(base) : NULL_TREE;
        if (info != NULL_TREE && DECL_NAME(TI_TEMPLATE(info)) == owner_core
            && is_of_base_namespace(TI_TEMPLATE(info))) {
            return COMPLETE_TYPE_P(base) && !TYPE_HAS_NONTRIVIAL_DESTRUCTOR(base) ? base : NULL_TREE;
        }
    }
    return NULL_TREE;
}

namespace {

// True for a class that states owns_its_storage{} of
// include/foundation/core/Owner.h: its pointers name its own storage, and no
// door of it stores a borrow that a caller gives (the marked owners).
bool owns_its_storage(tree type) {
    static tree const mark = get_identifier("owns_its_storage");
    static tree const core = get_identifier("core");
    type = TYPE_MAIN_VARIANT(type);
    return CLASS_TYPE_P(type) && carries_base_annotation(TYPE_ATTRIBUTES(type), mark, core);
}

// True for a class of the namespace foundation or fixy that states
// owns_its_storage{} (the borrow).  The rule base-namespace refuses a class of
// these namespaces in a file outside the base, so only the base states the
// mark in this form.
bool is_base_storage_owner(tree type) { return owns_its_storage(type) && is_of_base_namespace(type); }

// True for a class that states owns_its_storage{} and whose type arguments
// hold no borrow: then no door of it stores a borrow that a caller gives.  A
// door of an owner of borrow elements stores the borrow of its caller, as
// append of a SegmentList of a View does, so the mark proves nothing there.
// Complexity: one reach of a borrow for each type argument.
bool owns_storage_of_no_borrow(tree type) {
    if (type == NULL_TREE || !owns_its_storage(type)) {
        return false;
    }
    bool is_held = false;
    visit_type_arguments(TYPE_MAIN_VARIANT(type), [&](tree argument) { is_held = is_held || holds_borrow(argument); });
    return !is_held;
}

// True for a class of the namespace foundation or fixy that states
// keeps_its_blocks{} of include/foundation/core/Owner.h: each member that is not
// const keeps each block.  The mark states nothing about the borrows that the
// class holds.  The rule trusts it only in the base, as it trusts
// owns_its_storage{}.
bool is_base_block_keeper(tree type) {
    static tree const mark = get_identifier("keeps_its_blocks");
    static tree const core = get_identifier("core");
    type = TYPE_MAIN_VARIANT(type);
    return CLASS_TYPE_P(type) && carries_base_annotation(TYPE_ATTRIBUTES(type), mark, core)
        && is_of_base_namespace(type);
}

// True for an owner of the standard library, such as a std::string or a
// std::vector: a class of the scope of std, or of a namespace inside it, with an
// end.  It owns the storage that its pointers name, so it holds a borrow only
// through its type arguments, as route.cpp reads it (the targets).  A class
// with a function type argument, such as a std::function, holds a callable
// whose type no argument names, so the walk reads its members.
bool is_standard_owner(tree type) {
    if (!CLASS_TYPE_P(type) || !TYPE_HAS_NONTRIVIAL_DESTRUCTOR(type) || TYPE_MAIN_DECL(type) == NULL_TREE
        || !is_std_scope(TYPE_MAIN_DECL(type))) {
        return false;
    }
    bool has_function_argument = false;
    visit_type_arguments(
        type, [&](tree argument) { has_function_argument = has_function_argument || FUNC_OR_METHOD_TYPE_P(argument); });
    return !has_function_argument;
}

// Which borrows a walk of the borrow reads:
//   each      a pointer, a reference and a borrow class (holds_borrow)
//   ending    the same without a borrow of the base whose owner has the brand
//             StaticStorageBrand or the brand of a call, which names no object of the
//             frame (can_hold_ending_borrow)
//   unstatic  a borrow class alone, without each class that names StaticStorageBrand
//             after its target (holds_unstatic_borrow).  The rule quarantine counts
//             each pointer and reference of a static
enum class BorrowReach : std::uint8_t {
    each,
    ending,
    unstatic,
};

// True when TYPE is StaticStorageBrand of foundation/Brand.h, with or without a
// const.
bool is_static_brand(tree type) {
    static tree const brand = get_identifier("StaticStorageBrand");
    tree const main = type != NULL_TREE && CLASS_TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
    return main != NULL_TREE && TYPE_IDENTIFIER(main) == brand && is_of_base_namespace(main);
}

// True when the class TYPE names StaticStorageBrand as a type argument after the first
// one (the statics).  The first one is the target of a borrow, so a View whose element is
// a StaticStorageBrand names no object of the process.
bool names_static_brand(tree type) {
    bool is_named = false;
    int position = 0;
    visit_type_arguments(type, [&](tree argument) {
        is_named = is_named || (position > 0 && is_static_brand(argument));
        ++position;
    });
    return is_named;
}

// The brand of the owner of the borrow class TYPE: the second type argument of a class
// of the base that states names_owner_second{} of foundation/core/TypeParts.h, as
// owner_brand of that header reads it.  Null for each other class, such as a View, whose
// arguments name its element and no owner.  Complexity: linear in the template
// arguments.
tree owner_brand_of(tree type) {
    static tree const mark = get_identifier("names_owner_second");
    static tree const core = get_identifier("core");
    if (!is_of_base_namespace(type) || !carries_base_annotation(TYPE_ATTRIBUTES(type), mark, core)) {
        return NULL_TREE;
    }
    tree brand = NULL_TREE;
    int position = 0;
    visit_type_arguments(type, [&](tree argument) {
        if (position == 1) {
            brand = argument;
        }
        ++position;
    });
    return brand;
}

// True for a class that states object_in_raw_words{} of foundation/core/Choice.h, such
// as an Immortal: an object of its first type argument stands in its raw words, and no
// member has the type of that object.
bool holds_object_in_raw_words(tree type) {
    static tree const mark = get_identifier("object_in_raw_words");
    static tree const core = get_identifier("core");
    return carries_base_annotation(TYPE_ATTRIBUTES(type), mark, core);
}

// The type arguments that a walk of the statics reads in the class TYPE: the
// positions of its by_arguments mark, which the walk trusts in each class
// because it also reads the bases and the members, the first argument of a
// payload cell and of a class with its object in raw words, and each argument
// of an owner on OwnerCore.
OwnedPositions unstatic_owned_arguments(tree type) {
    OwnedPositions owned = owned_positions(type);
    if (!owned.is_stated && (carries_mark(type, escape_names.payload_cell) || holds_object_in_raw_words(type))) {
        owned = OwnedPositions::first();
    }
    if (!owned.is_stated && is_owner_core_class(type)) {
        owned = OwnedPositions::each();
    }
    return owned;
}

// True when TYPE holds a borrow that REACH reads, in the walk WALK.  A borrow
// class ends the walk.  The walk of each borrow reads an owner of the base or of
// the standard library through its type arguments only.  The walk of the
// statics reads the owned arguments, the bases and the members.  A walk at the
// bound of its stack fails closed.  Complexity: linear in the classes that the
// type reaches (ReachWalk).
bool reaches_borrow(tree type, ReachWalk& walk, int depth, BorrowReach reach) {
    if (type == NULL_TREE || type == error_mark_node) {
        return false;
    }
    if (depth > kTypeDepth) {
        return true;
    }
    if (TREE_CODE(type) == REFERENCE_TYPE || TREE_CODE(type) == POINTER_TYPE) {
        return reach != BorrowReach::unstatic && TREE_CODE(TREE_TYPE(type)) != FUNCTION_TYPE
            && TREE_CODE(TREE_TYPE(type)) != METHOD_TYPE;
    }
    if (TREE_CODE(type) == ARRAY_TYPE) {
        return reaches_borrow(TREE_TYPE(type), walk, depth + 1, reach);
    }
    type = TYPE_MAIN_VARIANT(type);
    if (!CLASS_TYPE_P(type)) {
        return false;
    }
    ReachWalk::Step const step = walk.enter(type);
    if (step != ReachWalk::Step::read) {
        return step == ReachWalk::Step::yes;
    }
    // The pointers of a class of the base that states refers_static{}, such as
    // a StaticText, name static storage, so it holds no borrow.
    if (reach != BorrowReach::unstatic && names_static_storage(type)) {
        return walk.leave(type, false);
    }
    // A borrow of the base with the brand of static storage names an object that nothing
    // ends, as a StaticText does.  Only ref_of_static of foundation/core/Ref.h gives that
    // brand.  A borrow of the base with the brand of a call names an object of that call
    // (is_call_brand).  A class of the program can take each brand and name a local.  A
    // brand that names a call only in an argument of its own, such as the
    // ScopedObjectBrand of a local of an inner call, is no brand of a call.
    if (is_borrow_class(type)) {
        tree const owner = owner_brand_of(type);
        bool const outlives_frame =
            reach == BorrowReach::unstatic ? names_static_brand(type) : is_static_brand(owner) || is_call_brand(owner);
        return walk.leave(type, reach == BorrowReach::each || !outlives_frame);
    }
    bool is_held = false;
    auto const read = [&](tree argument) { is_held = is_held || reaches_borrow(argument, walk, depth + 1, reach); };
    if (reach != BorrowReach::unstatic) {
        // The pointers of an owner of its storage in the base, such as an arena
        // or a SegmentList, name its own blocks, so they hold no borrow.  Its
        // elements can hold one, so the walk reads its type arguments, as for an
        // owner of the standard library: a SegmentList of a View holds a borrow.
        if (is_base_storage_owner(type)) {
            visit_type_arguments(type, read);
            return walk.leave(type, is_held);
        }
        // An owner whose run lives outside it, such as a region, names the storage
        // of another owner, so it holds a borrow of that storage (the runs outside).
        if (outside_run_core(type) != NULL_TREE) {
            return walk.leave(type, true);
        }
        // An owner holds its pointers, and a value of each type argument that it
        // owns, so the walk reads those arguments and no member.
        OwnedPositions const owned = held_owner_arguments(type);
        if (owned.is_stated) {
            visit_owned_arguments(type, owned, read);
            return walk.leave(type, is_held);
        }
        if (is_standard_owner(type)) {
            visit_type_arguments(type, read);
            return walk.leave(type, is_held);
        }
    } else {
        // An owner of the standard library holds a value of each type argument
        // in the storage that its pointers name, as route.cpp reads it, so a
        // static std::vector of Views holds a borrow.
        if (is_standard_owner(type)) {
            visit_type_arguments(type, read);
        }
        visit_owned_arguments(type, unstatic_owned_arguments(type), read);
    }
    tree binfo = TYPE_BINFO(type);
    for (unsigned index = 0; !is_held && binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        is_held = reaches_borrow(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)), walk, depth + 1, reach);
    }
    for (tree field = TYPE_FIELDS(type); !is_held && field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) == FIELD_DECL && !DECL_ARTIFICIAL(field)) {
            is_held = reaches_borrow(TREE_TYPE(field), walk, depth + 1, reach);
        }
    }
    return walk.leave(type, is_held);
}

// How the reading in progress takes an open question about a class (the kept
// bodies of plugin.cpp): as a "no", or as the two answers at once.  A wide
// reading gives each origin that an answer of each open question can give.  So a
// body with no finding and no borrowed parameter in it needs no second reading.
enum class OpenAnswer : std::uint8_t {
    no,
    each,
};

OpenAnswer open_answer = OpenAnswer::no;

// True after a wide reading that can note a borrowed parameter.
bool has_wide_parameter = false;

// The answer of the question whether a type holds a borrow (the borrow).  A wide
// reading takes an open question as the two answers.
struct BorrowAnswer {
    bool can_hold = false;
    bool can_hold_none = false;
    bool is_open = false;
};

// The answer of a walk of the borrows of TYPE that REACH reads, with the
// answers ANSWERS: whether the type holds such a borrow, and whether the "no"
// can change.  Complexity: linear in the classes that the type reaches
// (ReachWalk).
struct ReachResult {
    bool holds = false;
    bool is_open = false;
};

ReachResult walk_reach(tree type, ReachAnswers& answers, BorrowReach reach) {
    ReachWalk walk(answers);
    bool const holds = reaches_borrow(type, walk, 0, reach);
    return ReachResult{holds, !holds && walk.is_open()};
}

// The answer of REACH for TYPE from the kept table ANSWERS.  Under the argument
// kept-check of plugin.cpp, a walk with a new table gives the answer again,
// and a difference is an error.  That walk leaves the count of the unread parts
// as it was.
ReachResult kept_reach(tree type, ReachAnswers& answers, BorrowReach reach) {
    ReachResult const kept = walk_reach(type, answers, reach);
    if (checks_kept_answers) {
        unsigned const unread = unread_parts;
        ReachAnswers fresh;
        ReachResult const again = walk_reach(type, fresh, reach);
        unread_parts = unread;
        if (again.holds != kept.holds || again.is_open != kept.is_open) {
            error("quarantine: a kept answer of the borrows of view-escape differs from a new walk of its type; a "
                  "fact that the answer read changed after the walk (the kept answers of escape.cpp)");
        }
    }
    return kept;
}

// Complexity: linear in the classes that the type reaches (ReachWalk).
BorrowAnswer borrow_answer(tree type) {
    ReachResult const reach = kept_reach(type, borrow_classes, BorrowReach::each);
    return BorrowAnswer{reach.holds || (reach.is_open && open_answer == OpenAnswer::each), !reach.holds, reach.is_open};
}

// True when TYPE can hold a borrow, and true when it can hold none.
bool can_hold_borrow(tree type) { return borrow_answer(type).can_hold; }
bool can_hold_no_borrow(tree type) { return borrow_answer(type).can_hold_none; }

// True when TYPE can hold a borrow of an object that ends with a frame.  The return of a
// value of another type gives no finding, whatever the arguments of the call are that
// gives the value: a Ref of an object of the process or of an outer call names no local
// (the frame doors of foundation/core/Array.h).
bool can_hold_ending_borrow(tree type) {
    ReachResult const reach = kept_reach(type, ending_borrow_classes, BorrowReach::ending);
    return reach.holds || (reach.is_open && open_answer == OpenAnswer::each);
}

// True for a function of the namespace std that gives a reference.
bool is_standard_reference(tree function) {
    tree top = top_namespace(function);
    tree type = TREE_TYPE(TREE_TYPE(function));
    return top != global_namespace && DECL_NAME(top) == escape_names.std_name && type != NULL_TREE
        && TREE_CODE(type) == REFERENCE_TYPE;
}

// True for std::bit_cast, a bit copy: its result holds the bits of its
// argument, so it names the objects that the argument names, and not the
// argument object, which it takes by a const reference.  A function of std
// takes no mark, so the rule holds this name as text.
bool is_bit_copy(tree function) {
    static tree const name = get_identifier("bit_cast");
    tree const top = top_namespace(function);
    return DECL_NAME(function) == name && top != global_namespace && DECL_NAME(top) == escape_names.std_name;
}

// The classes that one walk of the parts of a type read.  The walk reads each
// class one time, so it stays linear at each depth.
using ReadClasses = std::unordered_set<tree>;

}  // namespace

// True for a class of the namespace foundation or fixy that states that it
// owns the storage of its pointer members: owns_its_storage{} of
// include/foundation/core/Owner.h, or the member type owner_state_mark of a
// state of an OwnerCore (MarksOwnerState of the same header).  The rule trusts
// the two statements only in the base, as it trusts the mark.  Complexity:
// linear in the members of the class.
bool states_its_storage(tree type) {
    static tree const state_mark = get_identifier("owner_state_mark");
    static tree const mark_class = get_identifier("OwnerStateMark");
    if (!CLASS_TYPE_P(type) || !is_of_base_namespace(type)) {
        return false;
    }
    if (owns_its_storage(type)) {
        return true;
    }
    for (tree member = TYPE_FIELDS(type); member != NULL_TREE; member = DECL_CHAIN(member)) {
        bool const is_state_mark = TREE_CODE(member) == TYPE_DECL && DECL_NAME(member) == state_mark;
        tree const named = is_state_mark ? TREE_TYPE(member) : NULL_TREE;
        tree const marked = named != NULL_TREE && CLASS_TYPE_P(named) ? TYPE_MAIN_VARIANT(named) : NULL_TREE;
        if (marked != NULL_TREE && TYPE_IDENTIFIER(marked) == mark_class && is_of_base_namespace(marked)) {
            return true;
        }
    }
    return false;
}

// True for a class of the namespace foundation or fixy that states
// names_data_bytes{} of include/foundation/core/Frame.h, when no public member
// function of the class can give an object back: a member function template
// that is no constructor, or a member function whose result is a pointer, or a
// reference to a type other than the class.  The rule trusts the statement as
// states_data_bytes_ of Frame.h trusts it, and the check file of the header of
// the class answers for each friend.  Complexity: linear in the members of the
// class.
bool states_data_bytes(tree type) {
    static tree const mark = get_identifier("names_data_bytes");
    static tree const core = get_identifier("core");
    type = type != NULL_TREE && CLASS_TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
    if (type == NULL_TREE || !is_of_base_namespace(type)
        || !carries_base_annotation(TYPE_ATTRIBUTES(type), mark, core)) {
        return false;
    }
    auto const gives_object_back = [type](tree member) {
        if (TREE_PRIVATE(member) || TREE_PROTECTED(member)) {
            return false;
        }
        if (TREE_CODE(member) == TEMPLATE_DECL) {
            tree const result = DECL_TEMPLATE_RESULT(member);
            return result != NULL_TREE && TREE_CODE(result) == FUNCTION_DECL && !DECL_CONSTRUCTOR_P(result);
        }
        if (TREE_CODE(member) != FUNCTION_DECL || DECL_CONSTRUCTOR_P(member) || DECL_DESTRUCTOR_P(member)) {
            return false;
        }
        tree const result = TREE_TYPE(TREE_TYPE(member));
        return TREE_CODE(result) == POINTER_TYPE
            || (TREE_CODE(result) == REFERENCE_TYPE && TYPE_MAIN_VARIANT(TREE_TYPE(result)) != type);
    };
    for (tree member = TYPE_FIELDS(type); member != NULL_TREE; member = DECL_CHAIN(member)) {
        if (gives_object_back(member)) {
            return false;
        }
    }
    return true;
}

namespace {

// The walk of the stores reads an owner whose run lives outside it (OutsideRuns
// of plugin.h) as no holder of the run, and the walk of the returns ignores that
// property, so it stays closed for a run in a local arena (the runs outside).
// The reading of an origin that an argument holds, in the walk of the stores
// and of the returns (add_named_origins), stops at a borrow class (PartsOfBorrow
// of plugin.h), as reaches_own_part does: a value that holds a Ref names the
// target of the Ref, and a list of such values holds the Ref, and not its
// target.  That reading keeps the rest of the reading of holds_part, and not
// holds_own_part, because holds_own_part reads a number member as no part: a
// store of a View of an int member of a local would pass.  The reading of the
// object of an argument itself enters the type arguments of a borrow class.

// True when an answer of route.cpp that a question read between the count
// BEFORE of the unread parts and now can still change: a class that it read is
// incomplete, and the unit goes on.  A wide reading takes such an answer as the
// two answers (OpenAnswer).
bool is_open_since(unsigned before) { return unread_parts != before && !state.is_unit_parsed; }

// True when the held types of WHOLE (held_types of route.cpp) hold the type ID
// under the reading RUNS and BORROWS, or when the answer is open and the reading
// is wide.
bool holds_type(tree whole, unsigned id, OutsideRuns runs, PartsOfBorrow borrows) {
    unsigned const before = unread_parts;
    const TypeSet& held = held_types(whole, runs, borrows);
    return std::binary_search(held.begin(), held.end(), id)
        || (open_answer == OpenAnswer::each && is_open_since(before));
}

// True when WHOLE holds a part of the type PART: the type itself, the element
// of an array, a base, a member, or a type argument of a class template, which
// an owner holds in its bytes or on the heap (held_types of route.cpp).
// Complexity: one walk of the held types of WHOLE for each reading, which
// route.cpp keeps, and a search of its set.
bool holds_part(tree whole, tree part, OutsideRuns runs, PartsOfBorrow borrows = PartsOfBorrow::enter) {
    if (whole == NULL_TREE || whole == error_mark_node || part == NULL_TREE) {
        return false;
    }
    tree const element = element_class(part);
    return element != NULL_TREE && holds_type(whole, TYPE_UID(element), runs, borrows);
}

// True when WHOLE holds a part of the type PART in its own bytes, or in the
// storage of an owner of the base through the type arguments that the owner
// holds (held_owner_arguments): the type itself, the element of an array, a
// base or a member.  A borrow class names its target and holds no part of it,
// so a type argument of a View is no part.  A value that is no class is a
// part only as an element of a run, so a count beside a View does not meet the
// target of the View.  The walk at the bound of its stack fails closed.
enum class PartPlace : std::uint8_t {
    member,
    element,
};

bool reaches_own_part(tree whole, tree part, ReadClasses& read, int depth, PartPlace place) {
    if (whole == NULL_TREE || whole == error_mark_node) {
        return false;
    }
    if (depth > kTypeDepth) {
        return true;
    }
    whole = TYPE_MAIN_VARIANT(whole);
    if (whole == part) {
        return CLASS_TYPE_P(whole) || place == PartPlace::element;
    }
    if (TREE_CODE(whole) == ARRAY_TYPE) {
        return reaches_own_part(TREE_TYPE(whole), part, read, depth + 1, PartPlace::element);
    }
    if (!CLASS_TYPE_P(whole)) {
        return false;
    }
    if (!COMPLETE_TYPE_P(whole)) {
        ++unread_parts;
        return false;
    }
    if (is_borrow_class(whole) || !read.insert(whole).second) {
        return false;
    }
    // An owner holds a part through an argument that it holds in its own bytes,
    // as a FixedArray does, or that its end ends, as a Box does.  A word with
    // no end that names an object, such as a BoxCell, holds no part of it.
    OwnedPositions const owned = held_owner_arguments(whole);
    if (owned.is_stated) {
        bool const has_end = TYPE_HAS_NONTRIVIAL_DESTRUCTOR(whole);
        const TypeSet& inline_held = inline_types(whole);
        bool is_held = false;
        visit_owned_arguments(whole, owned, [&](tree argument) {
            tree const element = element_class(argument);
            bool const is_inline =
                element != NULL_TREE
                && std::binary_search(inline_held.begin(), inline_held.end(), static_cast<unsigned>(TYPE_UID(element)));
            is_held = is_held
                   || ((has_end || is_inline) && reaches_own_part(argument, part, read, depth + 1, PartPlace::element));
        });
        return is_held;
    }
    tree binfo = TYPE_BINFO(whole);
    for (unsigned index = 0; binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        if (reaches_own_part(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)), part, read, depth + 1, PartPlace::member)) {
            return true;
        }
    }
    for (tree field = TYPE_FIELDS(whole); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) == FIELD_DECL && !DECL_ARTIFICIAL(field)
            && reaches_own_part(TREE_TYPE(field), part, read, depth + 1, PartPlace::member)) {
            return true;
        }
    }
    return false;
}

// The answers of holds_own_part by the pair of the TYPE_UID of the main
// variant of the whole and the TYPE_UID of the part, which no collection
// reuses.  A walk that counts no unread part read only complete classes and
// closed answers of inline_types, which reads no lazy member, so its answer
// holds to the end of the unit.  Only such an answer is kept.
std::unordered_map<std::uint64_t, bool> own_part_answers;

// The answer of a walk of reaches_own_part with a new set of read classes.
bool walk_own_part(tree whole, tree part) {
    ReadClasses read;
    return reaches_own_part(whole, part, read, 0, PartPlace::member);
}

// True when WHOLE holds a part of the type PART (reaches_own_part), from the
// kept answers.  Under the argument kept-check of plugin.cpp, a new walk gives
// a kept answer again, and a difference is an error.  That walk leaves the
// count of the unread parts as it was.  Complexity: one search of the table,
// and on a miss linear in the classes and the parts that the type reaches.
bool holds_own_part(tree whole, tree part) {
    if (whole == NULL_TREE || whole == error_mark_node || part == NULL_TREE) {
        return false;
    }
    std::uint64_t const key = (static_cast<std::uint64_t>(TYPE_UID(TYPE_MAIN_VARIANT(whole))) << 32) | TYPE_UID(part);
    auto const found = own_part_answers.find(key);
    if (found == own_part_answers.end()) {
        unsigned const unread = unread_parts;
        bool const holds = walk_own_part(whole, part);
        if (unread_parts == unread) {
            own_part_answers.emplace(key, holds);
        }
        return holds;
    }
    if (checks_kept_answers) {
        unsigned const unread = unread_parts;
        bool const again = walk_own_part(whole, part);
        bool const is_open_again = unread_parts != unread;
        unread_parts = unread;
        if (again != found->second || is_open_again) {
            error("quarantine: a kept answer of the own parts of view-escape differs from a new walk of its pair "
                  "of types; a fact that the answer read changed after the walk (the kept answers of escape.cpp)");
        }
    }
    return found->second;
}

// How a reading takes a target of the bytes of each object (the byte
// reading).  A function that takes an object of each class, as bytes(T const&)
// does, can give a View of the bytes of that object, so there such a target
// names each object.  A function that knows the class of its object gives the
// bytes that the object holds, so there such a target names an object that
// holds bytes, as each other target does.
enum class ByteReading : std::uint8_t {
    held_bytes,
    each_object,
};

// How a call holds the object that an argument names: lent through a reference
// or a pointer, lent through a reference or a pointer to a const type, as the
// object parameter of a const member is, or as a temporary at a parameter by
// value, which the call passes by an invisible reference (the parameters by
// value).  Such a temporary is a parameter of the callee, so a borrow of it that
// the result keeps is an error of the callee, which the reading of its body
// gives (escaped-borrow or stored-borrow of the parameter).
enum class ObjectPlace : std::uint8_t {
    lent,
    lent_as_const,
    by_value_parameter,
};

// True when the bytes of an object of the type OBJECT can hold a byte that a
// View can read: an object of no empty class, of no borrow class and of no
// closure type.  A door calls a closure, and no door gives the bytes of one, so
// a generic door that takes a body names no body by its bytes.
bool has_readable_bytes(tree object) {
    tree const bare = object != NULL_TREE ? TYPE_MAIN_VARIANT(object) : NULL_TREE;
    bool const is_class = bare != NULL_TREE && CLASS_TYPE_P(bare);
    bool const is_empty = is_class && is_empty_class(bare);
    bool const is_borrow = bare != NULL_TREE && is_borrow_class(bare);
    bool const is_closure = is_class && LAMBDA_TYPE_P(bare);
    return !is_empty && !is_borrow && !is_closure;
}

// Calls VISIT with the type of each base and of each data member of the class TYPE, and
// with true for a mutable member.  Complexity: linear in the members of the class.
template <typename Visit>
void visit_bases_and_members(tree type, Visit visit) {
    tree const binfo = TYPE_BINFO(type);
    for (unsigned index = 0; binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        visit(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)), false);
    }
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) == FIELD_DECL) {
            visit(TREE_TYPE(field), DECL_MUTABLE_P(field));
        }
    }
}

// True when TYPE holds a mutable data member: a member of the class, of a base
// or of a member by value, at each depth, also through the element of an array
// and through a type argument that an owner of the base holds.  A door that
// takes such an object as const can still give a pointer with no const to that
// member, with no cast.  VISITED holds each class that the walk read, so a class
// is read one time.  The walk at the bound of its stack fails closed.
// Complexity: linear in the classes and the members that the type reaches.
bool holds_mutable_member(tree type, ReadClasses& visited, int depth) {
    while (type != NULL_TREE && TREE_CODE(type) == ARRAY_TYPE) {
        type = TREE_TYPE(type);
    }
    if (type == NULL_TREE || type == error_mark_node || !CLASS_TYPE_P(type)) {
        return false;
    }
    if (depth > kTypeDepth) {
        return true;
    }
    type = TYPE_MAIN_VARIANT(type);
    if (!COMPLETE_TYPE_P(type) || !visited.insert(type).second) {
        return false;
    }
    bool is_held = false;
    visit_owned_arguments(type, held_owner_arguments(type), [&](tree argument) {
        is_held = is_held || holds_mutable_member(argument, visited, depth + 1);
    });
    visit_bases_and_members(type, [&](tree held, bool is_mutable) {
        is_held = is_held || is_mutable || holds_mutable_member(held, visited, depth + 1);
    });
    return is_held;
}

// True when a borrow with the targets TARGETS (borrow_targets of route.cpp) can
// name an object of the type OBJECT at the place PLACE, whatever that type is
// (the rule of could_name): a target that names each object, or each object that
// the code can write with an object of a type with no const that the call lends
// with no const, or with an object of a class that holds a mutable member
// (holds_mutable_member), and under the byte reading each_object a target of one byte
// with an object that has readable bytes.  A target that names each object names
// no object of an empty class, which holds no byte to read, and no temporary at a
// parameter by value (the parameters by value).  It names no object of a borrow
// class either, such as a Ref, a View or a CallRef: a door of such an object
// gives a borrow of its target, which the borrows that it carries on name, as the
// byte reading states for a target of one byte.  A typed target still names each
// of them.
bool names_each_object(const TargetSet& targets, tree object, ByteReading reading, ObjectPlace place) {
    bool const names_bytes = targets.names_raw_bytes || targets.names_characters;
    tree const bare = object != NULL_TREE ? TYPE_MAIN_VARIANT(object) : NULL_TREE;
    bool const is_empty = bare != NULL_TREE && CLASS_TYPE_P(bare) && is_empty_class(bare);
    bool const is_borrow = bare != NULL_TREE && is_borrow_class(bare);
    bool const is_const = object == NULL_TREE || TYPE_READONLY(object) || place == ObjectPlace::lent_as_const;
    auto const is_writable = [&] {
        if (!is_const) {
            return true;
        }
        ReadClasses visited;
        return holds_mutable_member(object, visited, 0);
    };
    bool const names_each = targets.names_each || (targets.names_each_writable && is_writable());
    bool const is_lent = place != ObjectPlace::by_value_parameter;
    return (names_each && !is_empty && !is_borrow && is_lent)
        || (reading == ByteReading::each_object && names_bytes && has_readable_bytes(object));
}

// True when a borrow of the type TYPE has a target of the raw bytes of each
// object, as a View of std::byte, or a class with such a View or a raw pointer
// to bytes (the byte reading).  A text is no such borrow: a call that carries a
// text on gives a text of its characters.  Complexity: one kept answer of
// route.cpp.
bool is_byte_borrow(tree type) { return borrow_targets(type).names_raw_bytes; }

// True when the parameter at INDEX of the instance FUNCTION is a reference to a
// template type parameter that the call deduces, as T const& of
// bytes(T const&): the body knows no class of its argument (the byte reading).
// A parameter of the class of a member, as State const& of a constructor of
// OwnerCore<State, Owner>, names a class that the body knows.  The index
// counts the object parameter of a member first, as the arguments of a call
// do.  False for a function that is no function template.
bool takes_object_of_each_class(tree function, int index) {
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL || DECL_LANG_SPECIFIC(function) == nullptr
        || !DECL_TEMPLATE_INFO(function) || !DECL_TEMPLATE_INSTANTIATION(function)) {
        return false;
    }
    tree const general = most_general_template(DECL_TI_TEMPLATE(function));
    if (general == NULL_TREE || TREE_CODE(general) != TEMPLATE_DECL || !PRIMARY_TEMPLATE_P(general)) {
        return false;
    }
    tree const pattern = DECL_TEMPLATE_RESULT(general);
    if (pattern == NULL_TREE || TREE_CODE(pattern) != FUNCTION_DECL) {
        return false;
    }
    tree parameter = DECL_ARGUMENTS(pattern);
    for (int position = 0; parameter != NULL_TREE && position < index; ++position) {
        parameter = DECL_CHAIN(parameter);
    }
    tree const type = parameter != NULL_TREE ? TREE_TYPE(parameter) : NULL_TREE;
    tree const referred = type != NULL_TREE && TREE_CODE(type) == REFERENCE_TYPE ? TREE_TYPE(type) : NULL_TREE;
    return referred != NULL_TREE && TREE_CODE(referred) == TEMPLATE_TYPE_PARM
        && TEMPLATE_TYPE_LEVEL(referred) == TMPL_PARMS_DEPTH(DECL_TEMPLATE_PARMS(general));
}

// True when a borrow of the type RESULT can name the object of the type OBJECT
// or a part that it holds in its own bytes or in its storage (holds_own_part),
// as a View of the elements of an owner names the owner.  A target that a
// reading cannot name stands for each type, and under the byte reading
// each_object a target of one byte names each object (names_each_object).
bool could_name_own_part(tree result, tree object, ByteReading reading, ObjectPlace place) {
    const TargetSet& targets = borrow_targets(result);
    if (names_each_object(targets, object, reading, place)) {
        return true;
    }
    tree const bare = object != NULL_TREE ? TYPE_MAIN_VARIANT(object) : NULL_TREE;
    return std::any_of(targets.typed.begin(), targets.typed.end(),
                       [&](tree target) { return target == bare || holds_own_part(object, target); });
}

// True when the held types of WHOLE (holds_type) hold one type of TYPED, or
// when the answer is open and the reading is wide.  Complexity: a search of the
// held set for each type of TYPED.
bool holds_one_type(tree whole, const std::vector<tree>& typed, OutsideRuns runs, PartsOfBorrow borrows) {
    if (whole == NULL_TREE || whole == error_mark_node || typed.empty()) {
        return false;
    }
    unsigned const before = unread_parts;
    const TypeSet& held = held_types(whole, runs, borrows);
    bool const is_held = std::any_of(typed.begin(), typed.end(), [&](tree target) {
        return std::binary_search(held.begin(), held.end(), static_cast<unsigned>(TYPE_UID(target)));
    });
    return is_held || (open_answer == OpenAnswer::each && is_open_since(before));
}

// How a call can lend an object that an argument names (the origins).
// How a walk reads a call that gives a reference: as the value that a read
// through the reference copies, or as the address that the reference holds.
enum class CallRead : std::uint8_t {
    value,
    address,
};

enum class Lend : std::uint8_t {
    part,  // a door: an object that holds a target of the result
    exact,  // a constructor: an object of a target of the result
    forward_only,  // the borrows that the object holds, and not the object
};

// True when a borrow of the type RESULT can name an object of the type
// OBJECT: an object of a target of the result for Lend::exact, or an object
// that holds a target for Lend::part.  A door that gives a View of ints
// borrows an owner of ints, and not a key, a flag or an Option of an index.
// The target null stands for each type.  A target of one byte
// (is_one_byte_type) names the bytes of an object.  Under the byte reading
// each_object it names the bytes of each object: at a parameter that takes an
// object of each class (takes_object_of_each_class), as bytes(local) does, at
// a byte borrow that a call carries on, as mint_text_of_bytes(bytes(local))
// does, and at a char or byte pointer that a cast makes from the address of an
// object of another type.  At each other place a character target names
// characters, so a text or a format names no int.  But it names no object of
// an empty class: no member of such an object holds a byte that a View can
// read, as a tag such as
// BaseLayerRead{} holds none.  It names no object of a borrow class either,
// such as a View or a Ref: a door of such an object, as a window of a
// temporary byte View, gives a borrow of its target, which the borrows that it
// carries on name.  The cost: a byte View of the bytes of a View object
// itself, bytes(local_view), is no finding.  A struct with a View member stays
// an object that a byte View names.  A raw pointer member of a class that
// states its storage names that storage and no object (states_its_storage).
// At each other parameter, a function knows the class of its object, so the
// target names an object that holds bytes (held_bytes), as a View of ints
// names an object that holds ints.  The cost: a function that knows the class
// and gives the bytes of its argument, with no body in the unit, or a member
// that gives the bytes of its object, names no object.  A function with a body
// in the unit names its parameter at bytes(T const&), so the kind missing-mark
// of the rule lifetime-twin asks for the mark, and the marked owners then name
// the argument.  BORROWS is the reading of the parts of a borrow of the object
// (holds_part), and PLACE tells how the call holds the object.
//
// A pointer to void with no const, also the one of an erased address, names no
// object of a const type, and no object that the call lends as const, as the
// object parameter of a const member is (names_each_object), because no cast of
// the tree gives such a pointer from a const object.  The cost, a stated limit:
// the kind const-cast of the rule banned reads include/, src/ and vessel/ only,
// so a const_cast in test/ or bench/ in a callee with no body in the unit can
// give such a pointer, and an address that a number carries (std::bit_cast to an
// integer and back) is outside the rule by design.
//
// A target that names each object names no object of a borrow class, such as a
// Ref, a View or a CallRef (names_each_object).  The cost, a stated limit: a
// door that gives the address of a View or a Ref object itself as a pointer to
// void names no local.  And the walk reads no body of a closure at a call, so a
// door of a parameter by value that gives a pointer to void through a closure,
// as match of an Option does, names the parameter.  Such a door takes its
// parameter as const, so the call lends a const object.
bool could_name(tree result, tree object, Lend lend, OutsideRuns runs, ByteReading reading = ByteReading::held_bytes,
                PartsOfBorrow borrows = PartsOfBorrow::enter, ObjectPlace place = ObjectPlace::lent) {
    const TargetSet& targets = borrow_targets(result);
    if (names_each_object(targets, object, reading, place)) {
        return true;
    }
    if (lend != Lend::exact) {
        return holds_one_type(object, targets.typed, runs, borrows);
    }
    tree const bare = object != NULL_TREE ? TYPE_MAIN_VARIANT(object) : NULL_TREE;
    return std::find(targets.typed.begin(), targets.typed.end(), bare) != targets.typed.end();
}

// The object that a pointer, a reference or a borrow class of the type TYPE names,
// or null for each other type.
tree named_target(tree type) {
    if (type == NULL_TREE) {
        return NULL_TREE;
    }
    return POINTER_TYPE_P(type) ? TREE_TYPE(type) : borrow_target(type);
}

// True for a reference or a pointer to a type with no const, which names a place that
// the code can write.  A borrow class does not count: its mark can state a target
// with no const that the class only reads, as refers{} of a class with a member
// `T const& place` does.
bool names_writable_place(tree type) {
    return type != NULL_TREE && POINTER_TYPE_P(type) && !TYPE_READONLY(strip_array_types(TREE_TYPE(type)));
}

// True when a borrow of the type RESULT can carry on a borrow that the type
// HELD holds: the result names a part of a target of HELD, as a window of a
// View names a part of its run, or erase_brand gives the target of its Ref.
// A target that names each object, also each object that the code can write,
// meets each target of the other side, and so does a target of the bytes of
// each object, because a View of bytes can view the run that the other borrow
// names.  A text
// that HELD holds meets only a target of one byte of the result: a call that
// carries a text on gives a text of its characters (is_byte_borrow).
bool could_forward(tree result, tree held, OutsideRuns runs) {
    const TargetSet& results = borrow_targets(result);
    const TargetSet& helds = borrow_targets(held);
    if (results.ids.empty() || helds.ids.empty()) {
        return false;
    }
    bool const names_each_result = results.names_each || results.names_each_writable;
    bool const names_each_held = helds.names_each || helds.names_each_writable;
    if (names_each_result || names_each_held) {
        return true;
    }
    bool const names_result_bytes =
        helds.names_raw_bytes && std::any_of(results.typed.begin(), results.typed.end(), has_readable_bytes);
    bool const names_held_bytes = (results.names_raw_bytes || results.names_characters)
                               && std::any_of(helds.typed.begin(), helds.typed.end(), has_readable_bytes);
    return names_result_bytes || names_held_bytes
        || std::any_of(helds.typed.begin(), helds.typed.end(),
                       [&](tree target) { return holds_one_type(target, results.typed, runs, PartsOfBorrow::enter); });
}

tree strip_conversions(tree node);

// The object that a call of a function of std that gives a reference names,
// such as std::move(x) or std::as_const(x): the object of its first argument.
// Null for each other call.
tree standard_reference_object(tree call) {
    tree callee = cp_get_callee_fndecl_nofold(call);
    if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL || !is_standard_reference(callee)
        || argument_count(call) < 1) {
        return NULL_TREE;
    }
    tree argument = strip_conversions(argument_at(call, 0));
    if (argument != NULL_TREE && TREE_CODE(argument) == ADDR_EXPR) {
        return TREE_OPERAND(argument, 0);
    }
    return argument;
}

// The value of NODE with each conversion taken off.  A pointer plus an offset
// names the object of the pointer, as strip_value of live.cpp reads it.
tree strip_conversions(tree node) {
    for (int depth = 0; node != NULL_TREE && depth < kEscapeDepth; ++depth) {
        node = tree_strip_any_location_wrapper(node);
        switch (TREE_CODE(node)) {
            case NOP_EXPR:
            case CONVERT_EXPR:
            case VIEW_CONVERT_EXPR:
            case NON_LVALUE_EXPR:
            case SAVE_EXPR:
            case CLEANUP_POINT_EXPR:
            case EXPR_STMT:
            case POINTER_PLUS_EXPR:
                node = TREE_OPERAND(node, 0);
                continue;
            default:
                return node;
        }
    }
    return node;
}

// The source of a copy: the object that the argument of an assignment operator
// names.  The argument is a reference to the source, so an address gives its
// operand, and each other reference stays a reference (add_held_origins).  A
// copy copies the borrows that its source holds, and never a borrow of the
// source itself.  A reference that binds a member, as the initialization of a
// reference member does, is no copy: it names its object.
tree copy_source(tree argument) {
    tree const stripped = strip_conversions(argument);
    return stripped != NULL_TREE && TREE_CODE(stripped) == ADDR_EXPR ? TREE_OPERAND(stripped, 0) : argument;
}

bool holds_mutable_borrow(tree type, ReadClasses& visited, int depth);

// The type of the parameter of CALLEE at INDEX, which states whether the
// callee can write the object, as the object parameter of a const member
// cannot.  An argument of a pack of C varargs, or of a call with no known
// callee, has no parameter, so the type of the argument of CALL stands for it.
tree parameter_type_at(tree call, tree callee, int index) {
    bool const is_function = callee != NULL_TREE && TREE_CODE(callee) == FUNCTION_DECL;
    tree parameters = is_function ? TYPE_ARG_TYPES(TREE_TYPE(callee)) : NULL_TREE;
    for (int position = 0; parameters != NULL_TREE && position < index; ++position) {
        parameters = TREE_CHAIN(parameters);
    }
    if (parameters != NULL_TREE && parameters != void_list_node) {
        return TREE_VALUE(parameters);
    }
    tree const argument = argument_at(call, index);
    return argument != NULL_TREE ? TREE_TYPE(argument) : NULL_TREE;
}

// The walk of carries_type below HOLDER, with the classes that it read.
bool carries_type_in(tree holder, tree kept, ReadClasses& visited, int depth) {
    holder = holder != NULL_TREE ? TYPE_MAIN_VARIANT(holder) : NULL_TREE;
    if (holder == NULL_TREE || !CLASS_TYPE_P(holder) || depth > kTypeDepth || !visited.insert(holder).second) {
        return false;
    }
    bool is_carried = false;
    visit_type_arguments(holder,
                         [&](tree argument) { is_carried = is_carried || TYPE_MAIN_VARIANT(argument) == kept; });
    for (tree field = TYPE_FIELDS(holder); !is_carried && field != NULL_TREE; field = DECL_CHAIN(field)) {
        tree type = TREE_CODE(field) == FIELD_DECL ? TREE_TYPE(field) : NULL_TREE;
        while (type != NULL_TREE && TREE_CODE(type) == ARRAY_TYPE) {
            type = TREE_TYPE(type);
        }
        is_carried =
            type != NULL_TREE && (TYPE_MAIN_VARIANT(type) == kept || carries_type_in(type, kept, visited, depth + 1));
    }
    tree binfo = TYPE_BINFO(holder);
    for (unsigned index = 0; !is_carried && binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        is_carried = carries_type_in(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)), kept, visited, depth + 1);
    }
    return is_carried;
}

// True when the class HOLDER can keep a value of the type KEPT: KEPT is a type
// argument of HOLDER, the type of a member or the element of a member of an
// array type, or such a type of a base or of the class of a member, at each
// depth (the byte reading, and the stores into a holder).  So a class with a
// list of Views as a member keeps a View, as the list does.  Complexity: linear
// in the members and the bases of the classes that the walk reads, and it reads
// each class one time.
bool carries_type(tree holder, tree kept) {
    ReadClasses visited;
    return carries_type_in(holder, kept, visited, 0);
}

// True when CALLEE has a parameter at INDEX that CRUCIBLE_LIFETIMEBOUND marks.
// The index counts the object parameter of a member first, as the arguments
// of a call do.
bool is_marked_parameter_at(tree callee, int index) {
    if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL) {
        return false;
    }
    tree parameter = DECL_ARGUMENTS(callee);
    for (int position = 0; parameter != NULL_TREE && position < index; ++position) {
        parameter = DECL_CHAIN(parameter);
    }
    return parameter != NULL_TREE && TREE_CODE(parameter) == PARM_DECL && is_lifetime_bound_parameter(parameter);
}

// The class of the object that the argument at INDEX of CALL names, when the
// call can store a borrow into that object (the stores into a holder): a
// reference or a pointer that is not const, or a const one to a class with a
// mutable member that holds a borrow, of a type that can hold a borrow.  The
// class is the class of the object at the call, because a mixin can cast its
// object to the derived class.  Null for each other argument, and for the
// object that a constructor builds or that a copy or a move of its class writes,
// which their own arms read.  Each other assignment operator, such as += of a
// list, can store its argument as a member function does.
tree holder_class(tree call, tree callee, int index) {
    bool const is_function = callee != NULL_TREE && TREE_CODE(callee) == FUNCTION_DECL;
    bool const is_written_object =
        index == 0 && is_function && (DECL_CONSTRUCTOR_P(callee) || is_copy_of_class(callee));
    if (is_written_object) {
        return NULL_TREE;
    }
    // The class of the object comes first, from the argument, so an argument
    // of a class that can hold no borrow, the usual case, reads no parameter.
    tree const argument = argument_at(call, index);
    tree const stripped = strip_conversions(argument);
    bool const is_object_pointer =
        stripped != NULL_TREE && TREE_TYPE(stripped) != NULL_TREE && POINTER_TYPE_P(TREE_TYPE(stripped));
    if (is_object_pointer && !can_hold_borrow(TYPE_MAIN_VARIANT(TREE_TYPE(TREE_TYPE(stripped))))) {
        return NULL_TREE;
    }
    tree const type = parameter_type_at(call, callee, index);
    if (type == NULL_TREE || !POINTER_TYPE_P(type)) {
        return NULL_TREE;
    }
    tree const holder = TYPE_MAIN_VARIANT(is_object_pointer ? TREE_TYPE(TREE_TYPE(stripped)) : TREE_TYPE(type));
    if (!can_hold_borrow(holder)) {
        return NULL_TREE;
    }
    ReadClasses visited;
    bool const is_const = TYPE_READONLY(TREE_TYPE(type));
    return !is_const || holds_mutable_borrow(holder, visited, 0) ? holder : NULL_TREE;
}

// True when a public const member of the owner TYPE, or of a base of it, gives a place for
// writing, as operator* of a std::unique_ptr or of a WipeOnForkBox does.  The const of such
// an owner is not the const of what it owns.  The walk reads no member template.
// Complexity: linear in the members of the class and of its bases.
bool has_const_door_for_writing(tree type) {
    for (tree member = TYPE_FIELDS(type); member != NULL_TREE; member = DECL_CHAIN(member)) {
        bool const is_door = TREE_CODE(member) == FUNCTION_DECL && DECL_IOBJ_MEMBER_FUNCTION_P(member)
                          && !TREE_PRIVATE(member) && !TREE_PROTECTED(member);
        if (is_door && (type_memfn_quals(TREE_TYPE(member)) & TYPE_QUAL_CONST) != 0
            && names_writable_place(TREE_TYPE(TREE_TYPE(member)))) {
            return true;
        }
    }
    tree const binfo = TYPE_BINFO(type);
    bool is_found = false;
    for (unsigned index = 0; !is_found && binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        is_found = has_const_door_for_writing(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)));
    }
    return is_found;
}

// True when a const object of TYPE can give a place for writing with no cast: TYPE is a
// pointer, a reference or a borrow class with a target that is not const, or it holds such
// a borrow or a mutable member, at each depth, also behind a const target.  So a record
// with a link `Node const*` to its parent gives none.  An owner gives only what its type
// arguments give, because its own pointers name its storage, or what a const door of it
// gives (has_const_door_for_writing).  A class with no definition counts as one that gives a
// place (fail closed).  VISITED holds each class that the walk read, so the walk reads a
// class one time.  Complexity: linear in the classes and the members that the type reaches.
bool gives_writable_place(tree type, ReadClasses& visited, int depth) {
    type = type != NULL_TREE ? TYPE_MAIN_VARIANT(strip_array_types(type)) : NULL_TREE;
    if (type == NULL_TREE || type == error_mark_node || depth > kTypeDepth) {
        return true;
    }
    if (POINTER_TYPE_P(type) || is_borrow_class(type)) {
        tree const target = named_target(type);
        return target == NULL_TREE || !TYPE_READONLY(strip_array_types(target))
            || gives_writable_place(target, visited, depth + 1);
    }
    if (!CLASS_TYPE_P(type)) {
        return false;
    }
    if (!COMPLETE_TYPE_P(type)) {
        ++unread_parts;
        return true;
    }
    if (!visited.insert(type).second) {
        return false;
    }
    bool const is_standard = is_standard_owner(type);
    bool const is_owner = is_standard || is_base_storage_owner(type);
    bool is_given = is_owner && has_const_door_for_writing(type);
    auto const read = [&](tree held) { is_given = is_given || gives_writable_place(held, visited, depth + 1); };
    if (is_standard) {
        visit_type_arguments(type, read);
    } else {
        visit_owned_arguments(type, held_owner_arguments(type), read);
    }
    if (!is_owner) {
        visit_bases_and_members(type, [&](tree held, bool is_mutable) {
            is_given = is_given || is_mutable;
            read(held);
        });
    }
    return is_given;
}

// True when RESULT names a place for writing and the argument at INDEX of CALL can give no
// such place, as the key of `Entry& find(void const* key)` (gives_writable_place).  The
// caller gives up an object at a parameter by an rvalue reference, so the object itself is
// no such place either.  Two arguments always count as one that can give a place: the
// object of a const member of an owner, because its const is not the const of what it owns,
// as operator* of a WipeOnForkBox shows, and an argument at a parameter that
// CRUCIBLE_LIFETIMEBOUND marks.  Complexity: the walk of the type of the parameter.
bool lends_only_for_reading(tree call, tree callee, int index, tree result) {
    tree parameter = parameter_type_at(call, callee, index);
    if (parameter == NULL_TREE || !names_writable_place(result) || is_marked_parameter_at(callee, index)) {
        return false;
    }
    if (index == 0 && DECL_IOBJ_MEMBER_FUNCTION_P(callee) && POINTER_TYPE_P(parameter)) {
        tree const object = TYPE_MAIN_VARIANT(TREE_TYPE(parameter));
        if (CLASS_TYPE_P(object) && (states_its_storage(object) || is_standard_owner(object))) {
            return false;
        }
    }
    if (TREE_CODE(parameter) == REFERENCE_TYPE && TYPE_REF_IS_RVALUE(parameter)) {
        parameter = TREE_TYPE(parameter);
    }
    ReadClasses visited;
    return !gives_writable_place(parameter, visited, 0);
}

// True for the proxy of a capture by value: its value is a field of the
// closure that is no reference.  A capture by reference names an object of
// the caller.
bool is_value_capture(tree proxy) {
    tree value = tree_strip_any_location_wrapper(DECL_VALUE_EXPR(proxy));
    if (value == NULL_TREE || TREE_CODE(value) != COMPONENT_REF) {
        return false;
    }
    tree field = TREE_OPERAND(value, 1);
    return TREE_CODE(field) == FIELD_DECL && TREE_CODE(TREE_TYPE(field)) != REFERENCE_TYPE;
}

// True for the proxy of a capture by reference of a closure.  It names an
// object of the caller of the closure, as a parameter by reference does, and
// the front end reads it through a dereference too.
bool is_reference_capture(tree decl) {
    return decl != NULL_TREE && VAR_P(decl) && DECL_HAS_VALUE_EXPR_P(decl) && is_capture_proxy(decl)
        && !is_value_capture(decl);
}

// True for the proxy of a capture by value of a closure.  Its value is a field
// of the closure object, read through the object parameter of the call
// operator.
bool is_value_capture_proxy(tree decl) {
    return decl != NULL_TREE && VAR_P(decl) && DECL_HAS_VALUE_EXPR_P(decl) && is_capture_proxy(decl)
        && is_value_capture(decl);
}

// The member or the element that a name of a structured binding over a
// reference names, or null for each other object.  A name of a binding over a
// copy names a part of that copy, so it is a local.
tree bound_part(tree decl) {
    if (!VAR_P(decl) || !DECL_HAS_VALUE_EXPR_P(decl) || is_capture_proxy(decl) || !DECL_DECOMPOSITION_P(decl)
        || DECL_DECOMP_IS_BASE(decl)) {
        return NULL_TREE;
    }
    tree const hidden = DECL_DECOMP_BASE(decl);
    bool const is_reference = hidden != NULL_TREE && TREE_CODE(TREE_TYPE(hidden)) == REFERENCE_TYPE;
    return is_reference ? DECL_VALUE_EXPR(decl) : NULL_TREE;
}

// True for an origin that stands for the target of a borrow that the caller gave: the
// borrow is a parameter or a capture by value, or an object of the caller holds it.  The
// origin is a dereference of the declaration where the path to the borrow starts, with the
// type of the borrow (add_borrowed_target), and each other origin is a declaration.
bool is_borrowed_target(tree origin) { return origin != NULL_TREE && TREE_CODE(origin) == INDIRECT_REF; }

// The origins of the expressions of one function (the origins).
class OriginWalk {
public:
    OriginWalk(tree function, OutsideRuns runs) : function_{function}, runs_{runs} {}

    // True for an object that ends with the frame of the function: a local, a
    // parameter by value, a parameter by an rvalue reference to a value that
    // holds no borrow, and a capture by value of a closure (the finding).
    bool ends_with_frame(tree decl) const {
        if (is_beyond_bound(decl)) {
            return true;
        }
        if (TREE_CODE(decl) == PARM_DECL) {
            tree type = TREE_TYPE(decl);
            if (is_this_parameter(decl)) {
                return false;
            }
            return TREE_CODE(type) != REFERENCE_TYPE
                || (TYPE_REF_IS_RVALUE(type) && can_hold_no_borrow(TREE_TYPE(type)));
        }
        if (!VAR_P(decl) || TREE_STATIC(decl) || DECL_EXTERNAL(decl) || DECL_THREAD_LOCAL_P(decl)
            || decl_function_context(decl) != function_ || TREE_CODE(TREE_TYPE(decl)) == REFERENCE_TYPE) {
            return false;
        }
        return !is_capture_proxy(decl) || is_value_capture(decl);
    }

    // Records the origins of each local that holds a borrow, and the object of
    // each local reference, from the nodes NODES of the body
    // (collect_body_node).  A local can take its origins from a later local, so
    // the rounds run until no set grows.  A set only grows, and its origins are
    // objects of the body, so each round but the last adds an origin.
    // Complexity: one pass of NODES for each link of the longest chain of
    // locals, at most one more than the pairs of a local and an origin.
    void record_locals(const std::vector<tree>& nodes) {
        do {
            is_grown_ = false;
            for (tree node : nodes) {
                record_node(node);
            }
        } while (is_grown_);
    }

    // The origins of the value of EXPRESSION.
    void add_origins(tree expression, std::vector<tree>& out, int depth) {
        expression = strip_conversions(expression);
        if (expression == NULL_TREE) {
            return;
        }
        if (depth > kEscapeDepth || is_beyond_bound(expression)) {
            out.push_back(error_mark_node);
            return;
        }
        switch (TREE_CODE(expression)) {
            case TARGET_EXPR:
                add_origins(TARGET_EXPR_INITIAL(expression), out, depth + 1);
                return;
            case COMPOUND_EXPR:
                // A return of a named object with an end initializes the
                // result and then sets the sentinel of the return, in one
                // pair of no value.  So the walk reads each operand of a pair
                // of no value.
                if (VOID_TYPE_P(TREE_TYPE(expression))) {
                    add_origins(TREE_OPERAND(expression, 0), out, depth + 1);
                }
                add_origins(TREE_OPERAND(expression, 1), out, depth + 1);
                return;
            case COND_EXPR:
                add_origins(TREE_OPERAND(expression, 1), out, depth + 1);
                add_origins(TREE_OPERAND(expression, 2), out, depth + 1);
                return;
            case INIT_EXPR:
            case MODIFY_EXPR:
                add_origins(TREE_OPERAND(expression, 1), out, depth + 1);
                return;
            case PREINCREMENT_EXPR:
            case POSTINCREMENT_EXPR:
            case PREDECREMENT_EXPR:
            case POSTDECREMENT_EXPR:
                // A step of a pointer stays in the run of its object.
                add_origins(TREE_OPERAND(expression, 0), out, depth + 1);
                return;
            case ADDR_EXPR: {
                // A capture by reference of an object that holds a borrow, as
                // in a closure, carries on the borrows of the object.
                tree object = TREE_OPERAND(expression, 0);
                BorrowAnswer const answer = borrow_answer(TREE_TYPE(object));
                if (answer.can_hold) {
                    add_origins(object, out, depth + 1);
                }
                if (answer.can_hold_none) {
                    add_object(object, out, depth + 1);
                } else if (names_places_) {
                    add_local_object(object, out, depth + 1);
                }
                return;
            }
            case INDIRECT_REF:
                if (!add_borrowed_target(expression, out)) {
                    add_read_origins(TREE_OPERAND(expression, 0), TREE_TYPE(expression), out, depth);
                }
                return;
            case PARM_DECL:
                // A parameter by reference as a value names its object, as a
                // reference result of it does.
                if (TREE_CODE(TREE_TYPE(expression)) == REFERENCE_TYPE
                    && (reads_reference_parameters_ || ends_with_frame(expression))) {
                    out.push_back(expression);
                }
                // The object parameter this as a value names the object of the
                // caller, as a parameter by reference does.
                if (reads_object_parameter_ && is_this_parameter(expression)) {
                    out.push_back(expression);
                }
                add_borrowed_target(expression, out);
                return;
            case VAR_DECL:
            case RESULT_DECL: {
                // The front end gives a named return value the RESULT_DECL of
                // the function, so the result holds the origins of the local.
                // A name of a structured binding reads a member of its hidden
                // variable, so it holds the origins of that member.
                auto found = local_origins_.find(DECL_UID(expression));
                bool const is_noted = found != local_origins_.end();
                if (is_noted) {
                    out.insert(out.end(), found->second.begin(), found->second.end());
                }
                add_borrowed_target(expression, out);
                // A local reference as a value is the address of its object.
                if (TREE_CODE(TREE_TYPE(expression)) == REFERENCE_TYPE) {
                    add_object(expression, out, depth + 1);
                    return;
                }
                if ((!is_noted || open_answer == OpenAnswer::each) && VAR_P(expression)
                    && DECL_HAS_VALUE_EXPR_P(expression) && !is_capture_proxy(expression)) {
                    add_origins(DECL_VALUE_EXPR(expression), out, depth + 1);
                }
                return;
            }
            case COMPONENT_REF:
                // A member of an object that holds a borrow carries the origins
                // of the object, as a member of a local aggregate does.
                if (!add_borrowed_target(expression, out)) {
                    add_origins(TREE_OPERAND(expression, 0), out, depth + 1);
                }
                return;
            case CONSTRUCTOR: {
                unsigned index = 0;
                tree value = NULL_TREE;
                FOR_EACH_CONSTRUCTOR_VALUE(CONSTRUCTOR_ELTS(expression), index, value) {
                    add_origins(value, out, depth + 1);
                }
                return;
            }
            case CALL_EXPR:
            case AGGR_INIT_EXPR: {
                tree object = standard_reference_object(expression);
                if (object != NULL_TREE) {
                    add_origins(object, out, depth + 1);
                } else {
                    add_call_origins(expression, out, depth + 1);
                }
                return;
            }
            default:
                return;
        }
    }

    // The origins of a read of a value of the type READ through the address
    // ADDRESS.  A read through the address of a local, through a local
    // reference, or through std::move of a local, has the origins of the object
    // that it reads.  The front end gives a trivial move as such a read, and a
    // conditional of two lvalues as a conditional of their addresses, so a read
    // through such a conditional has the origins of each arm.
    void add_read_origins(tree address, tree read, std::vector<tree>& out, int depth) {
        tree const operand = strip_conversions(address);
        if (operand == NULL_TREE) {
            return;
        }
        tree const moved = TREE_CODE(operand) == CALL_EXPR ? standard_reference_object(operand) : NULL_TREE;
        if (moved != NULL_TREE) {
            add_held_origins(moved, out, depth + 1);
        } else if (TREE_CODE(operand) == ADDR_EXPR) {
            add_origins(TREE_OPERAND(operand, 0), out, depth + 1);
        } else if (VAR_P(operand) && TREE_CODE(TREE_TYPE(operand)) == REFERENCE_TYPE) {
            // A read of the value of a local reference has the origins of
            // the borrows of the object that the reference names.
            add_held_origins(operand, out, depth + 1);
        } else if (TREE_CODE(operand) == CALL_EXPR && can_hold_borrow(read)) {
            // A read through a reference that a call gives, such as the
            // hook of a structured binding or a door of a part, has the
            // origins of the borrow of that part (add_call_origins).
            add_origins(operand, out, depth + 1);
        } else if (TREE_CODE(operand) == COND_EXPR) {
            add_read_origins(TREE_OPERAND(operand, 1), read, out, depth + 1);
            add_read_origins(TREE_OPERAND(operand, 2), read, out, depth + 1);
        }
    }

    // The objects that the lvalue OBJECT names.
    void add_object(tree object, std::vector<tree>& out, int depth) {
        object = strip_conversions(object);
        if (object == NULL_TREE) {
            return;
        }
        if (depth > kEscapeDepth || is_beyond_bound(object)) {
            out.push_back(error_mark_node);
            return;
        }
        switch (TREE_CODE(object)) {
            case VAR_DECL: {
                tree const part = bound_part(object);
                if (part != NULL_TREE) {
                    add_object(part, out, depth + 1);
                    if (!names_places_) {
                        add_bound_objects(object, reference_value(DECL_DECOMP_BASE(object)), out, depth + 1);
                    }
                    return;
                }
                // A capture by reference names an object of the caller, as a
                // parameter by reference does.
                if (reads_reference_parameters_ && is_reference_capture(object)) {
                    out.push_back(object);
                    return;
                }
                if (TREE_CODE(TREE_TYPE(object)) == REFERENCE_TYPE) {
                    auto found = reference_objects_.find(DECL_UID(object));
                    if (found != reference_objects_.end()) {
                        out.insert(out.end(), found->second.begin(), found->second.end());
                    }
                    return;
                }
                if (ends_with_frame(object)) {
                    out.push_back(object);
                }
                return;
            }
            case PARM_DECL:
                if (ends_with_frame(object)
                    || (reads_reference_parameters_ && TREE_CODE(TREE_TYPE(object)) == REFERENCE_TYPE)) {
                    out.push_back(object);
                }
                return;
            case TARGET_EXPR:
                out.push_back(TARGET_EXPR_SLOT(object));
                return;
            case COMPONENT_REF:
            case ARRAY_REF:
                add_object(TREE_OPERAND(object, 0), out, depth + 1);
                return;
            case INDIRECT_REF: {
                tree operand = strip_conversions(TREE_OPERAND(object, 0));
                if (operand != NULL_TREE && TREE_CODE(operand) == PARM_DECL
                    && TREE_CODE(TREE_TYPE(operand)) == REFERENCE_TYPE
                    && (reads_reference_parameters_ || ends_with_frame(operand))) {
                    out.push_back(operand);
                    return;
                }
                add_pointed_objects(TREE_OPERAND(object, 0), out, depth + 1);
                return;
            }
            case CALL_EXPR:
            case AGGR_INIT_EXPR: {
                tree named = standard_reference_object(object);
                if (named != NULL_TREE) {
                    add_object(named, out, depth + 1);
                } else {
                    add_call_objects(object, out, depth + 1);
                }
                return;
            }
            case COMPOUND_EXPR:
                add_object(TREE_OPERAND(object, 1), out, depth + 1);
                return;
            case COND_EXPR:
                add_object(TREE_OPERAND(object, 1), out, depth + 1);
                add_object(TREE_OPERAND(object, 2), out, depth + 1);
                return;
            default:
                return;
        }
    }

    // The locals that the lvalue OBJECT names, for the address of an object that holds a
    // borrow in the walk of the places.  A local is no place of a store that counts, so it
    // changes no judgement.  It only gives the error the local that a name can also name
    // (StorePlace::local).  Complexity: the walk of OBJECT.
    void add_local_object(tree object, std::vector<tree>& out, int depth) {
        std::vector<tree> named;
        add_object(object, named, depth);
        for (tree one : named) {
            if (!is_beyond_bound(one) && VAR_P(one) && ends_with_frame(one)) {
                out.push_back(one);
            }
        }
    }

    // The initializer of the local reference DECL, or null when the walk noted none.  GCC
    // keeps an initializer with a call in the statement, and not in the declaration.
    tree reference_value(tree decl) const {
        auto const found = reference_values_.find(DECL_UID(decl));
        return found != reference_values_.end() ? found->second : NULL_TREE;
    }

    // True when the lvalue NODE names an object of the caller or of static storage by a path
    // of members, elements and references, through no call.  A pointer can name a local, so a
    // path through a pointer other than the object parameter this proves nothing.  A local
    // reference binds one time, so its initializer goes on with the path.  Complexity: linear
    // in the path.
    // With Path::pointers, the path also goes through pointers, and it can start at a
    // parameter or at a capture by value.  The object of such a path is a target of a borrow
    // that the caller gave, unless the body changed a pointer on the way (fail closed for a
    // place of a store).  The caller gives no borrow of static storage, so such a path does not
    // start there.  Gives the declaration at the start of the path, or null.
    enum class Path : std::uint8_t {
        references,
        pointers,
    };
    tree outer_root(tree node, Path path) const {
        for (int step = 0; step < kEscapeDepth; ++step) {
            node = strip_conversions(node);
            if (node == NULL_TREE || is_this_parameter(node) || is_reference_capture(node)) {
                return node;
            }
            bool const is_reference = TREE_TYPE(node) != NULL_TREE && TREE_CODE(TREE_TYPE(node)) == REFERENCE_TYPE;
            if (TREE_CODE(node) == ADDR_EXPR || TREE_CODE(node) == COMPONENT_REF || TREE_CODE(node) == ARRAY_REF) {
                node = TREE_OPERAND(node, 0);
            } else if (TREE_CODE(node) == INDIRECT_REF) {
                node = strip_conversions(TREE_OPERAND(node, 0));
                bool const is_pointer = node != NULL_TREE && TREE_CODE(TREE_TYPE(node)) != REFERENCE_TYPE;
                if (is_pointer && path == Path::references && !is_this_parameter(node)) {
                    return NULL_TREE;
                }
            } else if (VAR_P(node) && is_reference && !DECL_HAS_VALUE_EXPR_P(node)) {
                node = reference_value(node);
            } else {
                bool const is_static = VAR_P(node) && (TREE_STATIC(node) || DECL_EXTERNAL(node));
                bool const is_value = TREE_CODE(node) == PARM_DECL || is_value_capture_proxy(node);
                bool const is_start =
                    is_value ? is_reference || path == Path::pointers : is_static && path == Path::references;
                return is_start ? node : NULL_TREE;
            }
        }
        return NULL_TREE;
    }
    bool names_outer_path(tree node) const { return outer_root(node, Path::references) != NULL_TREE; }

    // The objects that NAME, a name of a structured binding over a reference, can name through
    // the arm VALUE of the initializer of that reference.  The part can end with the frame
    // when the walk cannot name its object, such as an element behind a cursor, so NAME stands
    // for it (fail closed).  An object of the caller or of static storage is no such object
    // when VALUE names it by its path (names_outer_path).  The initializer of
    // `auto& [first, second] = *pointer` is the pointer itself, and it can name each object.
    // Complexity: the walk of VALUE.
    void add_bound_objects(tree name, tree value, std::vector<tree>& out, int depth) {
        value = strip_conversions(value);
        if (value != NULL_TREE && TREE_CODE(value) == COND_EXPR && depth <= kEscapeDepth) {
            add_bound_objects(name, TREE_OPERAND(value, 1), out, depth + 1);
            add_bound_objects(name, TREE_OPERAND(value, 2), out, depth + 1);
            return;
        }
        bool const is_address = value != NULL_TREE && TREE_CODE(value) == ADDR_EXPR;
        bool const is_pointer = value != NULL_TREE && !is_address && TREE_CODE(value) != CALL_EXPR
                             && !is_this_parameter(value) && TREE_CODE(TREE_TYPE(value)) == POINTER_TYPE;
        if (!is_pointer && names_outer_path(value)) {
            return;
        }
        std::size_t const before = out.size();
        if (!is_pointer) {
            add_object(is_address ? TREE_OPERAND(value, 0) : value, out, depth + 1);
        }
        if (out.size() == before) {
            out.push_back(name);
        }
    }

    // The answer of QUESTION about CALL.  The walk keeps each answer until a set of
    // the locals grows (add_new).  The answer about a call asks two questions about a
    // call inside it, so a chain out.put(a).put(b) would double the walk at each link
    // with no memory.  An answer holds each origin one time, because two answers about
    // one call can hold the same origins.  An answer that ends at the depth bound stays
    // as it is, also for a later question from a smaller depth (fail closed).
    // Complexity: each call of the body one time for each question and each growth,
    // times the square of the origins of the call.
    enum class CallQuestion : std::uint8_t {
        objects,
        value,
        address,
    };
    void add_call_answer(tree call, CallQuestion question, std::vector<tree>& out, int depth) {
        std::pair const key{call, question};
        auto found = call_answers_.find(key);
        if (found == call_answers_.end()) {
            note_call_read();
            std::vector<tree> read;
            if (question == CallQuestion::objects) {
                read_call_objects(call, read, depth);
            } else {
                read_call_origins(call, read, depth,
                                  question == CallQuestion::value ? CallRead::value : CallRead::address);
            }
            std::vector<tree> answer;
            for (tree origin : read) {
                if (std::find(answer.begin(), answer.end(), origin) == answer.end()) {
                    answer.push_back(origin);
                }
            }
            found = call_answers_.emplace(key, std::move(answer)).first;
        }
        out.insert(out.end(), found->second.begin(), found->second.end());
    }

    // Counts one read of a call.  The count above the argument call-reads-limit of
    // plugin.cpp is an error of the body, so a plant can hold the cost of the walk.
    void note_call_read() {
        ++call_reads_;
        if (state.call_reads_limit != 0 && call_reads_ == state.call_reads_limit + 1) {
            error_at(DECL_SOURCE_LOCATION(function_),
                     "quarantine: the walk of the origins reads more than %wu calls of this body",
                     state.call_reads_limit);
        }
    }

    // The objects that a call that gives a reference or a pointer names: the object
    // of each argument by reference whose type holds a part of the type of the
    // result (holds_own_part), such as the parts of a local that a door of a part
    // gives, or the object behind the arrow of a Box.  An object that holds no
    // borrow also names each part that it holds through its type arguments
    // (holds_part).  A member names only its object.  An argument that the call
    // lends only for reading names no place for writing (lends_only_for_reading).
    // A call that gives another value names the origins of the value.
    void add_call_objects(tree call, std::vector<tree>& out, int depth) {
        add_call_answer(call, CallQuestion::objects, out, depth);
    }
    void read_call_objects(tree call, std::vector<tree>& out, int depth) {
        tree callee = cp_get_callee_fndecl_nofold(call);
        if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL || DECL_CONSTRUCTOR_P(callee)) {
            add_call_origins(call, out, depth);
            return;
        }
        tree const result = TREE_TYPE(TREE_TYPE(callee));
        if (result == NULL_TREE || !POINTER_TYPE_P(result)) {
            add_call_origins(call, out, depth);
            return;
        }
        tree const part = TYPE_MAIN_VARIANT(TREE_TYPE(result));
        bool const is_member = DECL_IOBJ_MEMBER_FUNCTION_P(callee);
        int const count = argument_count(call);
        for (int index = 0; index < count && (!is_member || index == 0); ++index) {
            tree stripped = strip_conversions(argument_at(call, index));
            if (stripped == NULL_TREE || TREE_TYPE(stripped) == NULL_TREE || !POINTER_TYPE_P(TREE_TYPE(stripped))) {
                continue;
            }
            tree const object_type = TYPE_MAIN_VARIANT(TREE_TYPE(TREE_TYPE(stripped)));
            // An empty object, such as a key or a tag, holds no part.
            bool const is_empty = CLASS_TYPE_P(object_type) && is_empty_class(object_type);
            // An owner of std names its elements only through its type arguments.
            bool const reads_arguments = can_hold_no_borrow(object_type) || is_standard_owner(object_type);
            bool const is_named = object_type == part
                               || (!is_empty
                                   && (holds_own_part(object_type, part)
                                       || (reads_arguments && holds_part(object_type, part, runs_))));
            if (!is_named || (names_places_ && lends_only_for_reading(call, callee, index, result))) {
                continue;
            }
            bool const is_address = TREE_CODE(stripped) == ADDR_EXPR;
            if (!is_address && TREE_CODE(TREE_TYPE(stripped)) == POINTER_TYPE) {
                add_pointed_objects(stripped, out, depth + 1);
            } else {
                add_object(is_address ? TREE_OPERAND(stripped, 0) : stripped, out, depth + 1);
            }
        }
        // The reference can also name an object that an argument borrows, as
        // the element of a cursor of a list does.
        add_call_origins(call, out, depth, CallRead::address);
    }

    // The origins of the borrows that the object OBJECT holds.  A local reference
    // keeps the origins of the borrows of the object that it names (note_value),
    // and each other object gives the origins of its value.
    void add_held_origins(tree object, std::vector<tree>& out, int depth) {
        tree stripped = strip_conversions(object);
        // std::move and its kin name the object of their first argument.
        for (int step = 0; stripped != NULL_TREE && step < kEscapeDepth; ++step) {
            tree const named = TREE_CODE(stripped) == CALL_EXPR ? standard_reference_object(stripped) : NULL_TREE;
            if (named == NULL_TREE) {
                break;
            }
            stripped = strip_conversions(named);
        }
        if (stripped != NULL_TREE && VAR_P(stripped) && TREE_CODE(TREE_TYPE(stripped)) == REFERENCE_TYPE) {
            auto found = reference_origins_.find(DECL_UID(stripped));
            if (found != reference_origins_.end()) {
                std::vector<tree> const origins = found->second;
                out.insert(out.end(), origins.begin(), origins.end());
            }
            return;
        }
        add_origins(object, out, depth);
    }

    // The origins of a call with no declaration of its callee, as a call through a
    // function pointer is.  No parameter of such a callee can carry a mark, so the
    // result borrows each argument that its type can name (the origins).  Complexity:
    // linear in the arguments, times the walk of each one.
    void add_unknown_call_origins(tree call, std::vector<tree>& out, int depth, CallRead read) {
        tree const function = callee_of(call);
        tree type = function != NULL_TREE ? TREE_TYPE(function) : NULL_TREE;
        type = type != NULL_TREE && POINTER_TYPE_P(type) ? TREE_TYPE(type) : type;
        if (type == NULL_TREE || !FUNC_OR_METHOD_TYPE_P(type)) {
            return;
        }
        tree result = TREE_TYPE(type);
        if (read == CallRead::value && TREE_CODE(result) == REFERENCE_TYPE && can_hold_borrow(TREE_TYPE(result))) {
            result = TREE_TYPE(result);
        }
        tree parameters = TYPE_ARG_TYPES(type);
        for (int index = 0; index < argument_count(call); ++index) {
            tree const parameter = parameters != NULL_TREE ? TREE_VALUE(parameters) : NULL_TREE;
            parameters = parameters != NULL_TREE ? TREE_CHAIN(parameters) : NULL_TREE;
            tree const argument = argument_at(call, index);
            if (argument == NULL_TREE || parameter == NULL_TREE || VOID_TYPE_P(parameter)) {
                continue;
            }
            if (!POINTER_TYPE_P(parameter)) {
                if (can_hold_borrow(parameter) && forwards(result, parameter)) {
                    add_named_origins(argument, result, out, depth + 1);
                }
                continue;
            }
            if (TREE_CODE(parameter) == POINTER_TYPE) {
                add_forwarded_pointer(argument, parameter, result, out, depth + 1);
                continue;
            }
            Lend const lend = TYPE_REF_IS_RVALUE(parameter) ? Lend::forward_only : Lend::part;
            ObjectPlace const place =
                TYPE_READONLY(TREE_TYPE(parameter)) ? ObjectPlace::lent_as_const : ObjectPlace::lent;
            add_reference_argument(argument, lend, result, out, depth + 1, ByteReading::held_bytes, place);
        }
    }

    // The origins of a call (the origins).  RESULT is the type that the call
    // makes: the class of a constructor, or the return type.  A function
    // outside the base can pass a borrow on as a door of the base does, so the
    // walk reads the call of each function.
    void add_call_origins(tree call, std::vector<tree>& out, int depth, CallRead read = CallRead::value) {
        add_call_answer(call, read == CallRead::value ? CallQuestion::value : CallQuestion::address, out, depth);
    }
    void read_call_origins(tree call, std::vector<tree>& out, int depth, CallRead read) {
        tree callee = cp_get_callee_fndecl_nofold(call);
        if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL) {
            add_unknown_call_origins(call, out, depth, read);
            return;
        }
        int const count = argument_count(call);
        // The call operator of a closure has no parameter that the rule asks for a mark,
        // so its result borrows each argument, and not only the closure object.
        bool const is_closure_call = LAMBDA_FUNCTION_P(callee);
        bool const is_constructor = DECL_CONSTRUCTOR_P(callee);
        bool const is_member = DECL_IOBJ_MEMBER_FUNCTION_P(callee) && !is_constructor;
        tree result = is_constructor ? DECL_CONTEXT(callee) : TREE_TYPE(TREE_TYPE(callee));
        // A reference to a value that holds a borrow names a part of an
        // argument, as the hook of a structured binding and a door of a part
        // do, and a read through it copies the borrow of that part.  So the
        // walk reads the call as a call that gives the value.
        if (read == CallRead::value && TREE_CODE(result) == REFERENCE_TYPE && can_hold_borrow(TREE_TYPE(result))) {
            result = TREE_TYPE(result);
        }
        bool const is_rvalue_object = is_member && FUNCTION_RVALUE_QUALIFIED(TREE_TYPE(callee));
        // A member lends its object, and each other function lends its first
        // argument by reference that holds a value, as to(object) does.  An
        // object that the call takes by an rvalue reference goes into the
        // result together with each borrow of it, as a Box and a Ref of its
        // object do, so it is no origin of this call.  A bit copy lends no
        // object (is_bit_copy).
        bool const lends_no_object = is_bit_copy(callee);
        bool is_lend_taken = false;
        std::size_t const first_found = out.size();
        std::vector<tree> moved;
        // A constructor that stores an address of its own object in a member of
        // it lends the object that it builds (stores_own_part).  The route of a
        // class to itself is a copy of its borrows, so the built object is an
        // origin here, as the object of a door of a part of it is.  Only a named
        // local counts: a temporary that the call builds in the place of its
        // result, as return Runs{} does, carries the borrow of itself to the
        // object of the caller, which it is.
        if (is_constructor && stores_own_part(callee)) {
            tree const built = strip_conversions(built_object_address(call));
            tree const object = built != NULL_TREE && TREE_CODE(built) == ADDR_EXPR
                                  ? strip_conversions(TREE_OPERAND(built, 0))
                                  : NULL_TREE;
            if (object != NULL_TREE && VAR_P(object) && !DECL_ARTIFICIAL(object)) {
                add_object(object, out, depth + 1);
            }
        }
        for (int index = 0; index < count; ++index) {
            if (is_built_object_argument(callee, index)) {
                continue;
            }
            tree argument = argument_at(call, index);
            tree type = argument != NULL_TREE ? TREE_TYPE(argument) : NULL_TREE;
            if (type == NULL_TREE || (names_places_ && lends_only_for_reading(call, callee, index, result))) {
                continue;
            }
            if (!POINTER_TYPE_P(type)) {
                if (can_hold_borrow(type) && forwards(result, type)) {
                    add_named_origins(argument, result, out, depth + 1);
                }
                continue;
            }
            bool const is_moved =
                (index == 0 && is_rvalue_object) || (TREE_CODE(type) == REFERENCE_TYPE && TYPE_REF_IS_RVALUE(type));
            bool const may_lend =
                !is_moved && !lends_no_object && (is_closure_call || (is_member ? index == 0 : !is_lend_taken));
            Lend const lend = !may_lend ? Lend::forward_only : (is_constructor ? Lend::exact : Lend::part);
            // A door that keeps the class of its argument in its result, as
            // some(V&&) gives an Option<V>, copies the argument, so its byte
            // targets are the borrows of the copy, and not the bytes of the
            // argument (the byte reading).
            bool const is_any_class = takes_object_of_each_class(callee, index);
            tree const argument_class = TYPE_MAIN_VARIANT(TREE_TYPE(type));
            bool const keeps_argument_class =
                is_any_class && (TYPE_MAIN_VARIANT(result) == argument_class || carries_type(result, argument_class));
            ByteReading const reading =
                is_any_class && !keeps_argument_class ? ByteReading::each_object : ByteReading::held_bytes;
            // A reference argument at a parameter that is no pointer and no
            // reference is a temporary that the call passes by an invisible
            // reference (the parameters by value).  A parameter of a pointer or
            // a reference to a const type, as the object parameter of a const
            // member, lends its object as const, also when the argument has
            // no const.
            tree const parameter = parameter_type_at(call, callee, index);
            bool const is_by_value = parameter != NULL_TREE && !POINTER_TYPE_P(parameter);
            bool const is_const_lend =
                parameter != NULL_TREE && POINTER_TYPE_P(parameter) && TYPE_READONLY(TREE_TYPE(parameter));
            ObjectPlace const place = is_by_value   ? ObjectPlace::by_value_parameter
                                    : is_const_lend ? ObjectPlace::lent_as_const
                                                    : ObjectPlace::lent;
            // An argument at a parameter of pointer type is a pointer value, as
            // the data of from_blob(void*) is: the result names what the pointer
            // names when a borrow of the result can carry on a borrow of the
            // parameter type (the pointer values).  The object parameter of a
            // member lends its object.
            bool const is_pointer_parameter =
                !(is_member && index == 0) && parameter != NULL_TREE && TREE_CODE(parameter) == POINTER_TYPE;
            bool is_value = true;
            if (is_pointer_parameter) {
                add_forwarded_pointer(argument, parameter, result, out, depth + 1);
            } else {
                is_value = add_reference_argument(argument, lend, result, out, depth + 1, reading, place);
            }
            is_lend_taken = is_lend_taken || is_value;
            if (is_moved) {
                add_object(argument_object(argument), moved, depth + 1);
            } else if (is_marked_owner_argument(callee, index, argument)) {
                add_object(argument_object(argument), out, depth + 1);
            }
        }
        // An answer can take an object out of the moved ones, so a wide reading
        // keeps each origin.
        if (open_answer == OpenAnswer::each) {
            return;
        }
        out.erase(std::remove_if(
                      out.begin() + static_cast<std::ptrdiff_t>(first_found), out.end(),
                      [&moved](tree origin) { return std::find(moved.begin(), moved.end(), origin) != moved.end(); }),
                  out.end());
    }

    // True when the argument at INDEX of a call of CALLEE names an owner at a
    // parameter that CRUCIBLE_LIFETIMEBOUND marks (the marked owners).  The
    // index counts the object parameter of a member first, as the arguments
    // of the call do.  In the walk of the stores, an owner whose run lives
    // outside it (the runs outside) is no such owner: the run that the call
    // gives names the storage of the run, and the end of the owner ends no
    // element of it.  The walk of the returns keeps it as an origin beside the
    // storage that the owner borrows.
    bool is_marked_owner_argument(tree callee, int index, tree argument) const {
        tree parameter = DECL_ARGUMENTS(callee);
        for (int position = 0; parameter != NULL_TREE && position < index; ++position) {
            parameter = DECL_CHAIN(parameter);
        }
        if (parameter == NULL_TREE || TREE_CODE(parameter) != PARM_DECL || !is_lifetime_bound_parameter(parameter)) {
            return false;
        }
        tree stripped = strip_conversions(argument);
        if (stripped == NULL_TREE || TREE_TYPE(stripped) == NULL_TREE || !POINTER_TYPE_P(TREE_TYPE(stripped))) {
            return false;
        }
        tree object_type = TREE_TYPE(TREE_TYPE(stripped));
        if (object_type == NULL_TREE) {
            return false;
        }
        if (outside_run_core(object_type) != NULL_TREE) {
            return runs_ != OutsideRuns::read;
        }
        return can_hold_no_borrow(object_type) || owns_storage_of_no_borrow(object_type);
    }

    // The object that an argument by reference names: the operand of an
    // address, through std::move and its kin.
    static tree argument_object(tree argument) {
        tree stripped = strip_conversions(argument);
        for (int depth = 0; stripped != NULL_TREE && depth < kEscapeDepth; ++depth) {
            if (TREE_CODE(stripped) == ADDR_EXPR) {
                return TREE_OPERAND(stripped, 0);
            }
            tree named = (TREE_CODE(stripped) == CALL_EXPR || TREE_CODE(stripped) == AGGR_INIT_EXPR)
                           ? standard_reference_object(stripped)
                           : NULL_TREE;
            if (named == NULL_TREE) {
                return stripped;
            }
            stripped = strip_conversions(named);
        }
        return stripped;
    }

    // The origins of EXPRESSION that a borrow of RESULT can name: an argument
    // such as a closure carries on the borrows of many objects, and the result
    // names only an object that holds a target of its borrow.  A byte borrow,
    // such as the View that bytes(local) gives, names the bytes of each of its
    // origins, so a result that carries it on names them too (the byte
    // reading).  The reading of an origin stops at a borrow class (the parts of
    // a borrow): an origin that is a Ref or a View, or a list of them, names its
    // target and holds no part of it, so a result that names that target names
    // no part of the origin.  A copy or a move of a class names each object that
    // its source names, also an origin of a pointer value (the pointer values),
    // so a carrier of the class of the result keeps each origin.
    void add_named_origins(tree expression, tree result, std::vector<tree>& out, int depth) {
        PartsOfBorrow const borrows = PartsOfBorrow::stop;
        tree carrier = expression != NULL_TREE ? TREE_TYPE(expression) : NULL_TREE;
        if (carrier != NULL_TREE && TREE_CODE(carrier) == REFERENCE_TYPE) {
            carrier = TREE_TYPE(carrier);
        }
        bool const is_copy_of_result = carrier != NULL_TREE && result != NULL_TREE && CLASS_TYPE_P(carrier)
                                    && TYPE_MAIN_VARIANT(carrier) == TYPE_MAIN_VARIANT(result);
        // The walk of the targets of the carrier runs only for an origin that
        // the held reading does not name, and at most one time.
        enum class CarrierBytes : std::uint8_t {
            unread,
            byte_borrow,
            other
        };
        CarrierBytes carrier_bytes = CarrierBytes::unread;
        auto const names_by_bytes = [&](tree type) {
            if (carrier_bytes == CarrierBytes::unread) {
                bool const is_bytes = carrier != NULL_TREE && is_byte_borrow(carrier);
                carrier_bytes = is_bytes ? CarrierBytes::byte_borrow : CarrierBytes::other;
            }
            return carrier_bytes == CarrierBytes::byte_borrow
                && could_name(result, type, Lend::part, runs_, ByteReading::each_object, borrows);
        };
        std::vector<tree> found;
        add_held_origins(expression, found, depth);
        for (tree origin : found) {
            if (is_beyond_bound(origin)) {
                out.push_back(origin);
                continue;
            }
            if (is_borrowed_target(origin)) {
                if (is_copy_of_result || forwards(result, TREE_TYPE(origin))) {
                    out.push_back(origin);
                }
                continue;
            }
            tree type = origin != NULL_TREE ? TREE_TYPE(origin) : NULL_TREE;
            if (type != NULL_TREE && TREE_CODE(type) == REFERENCE_TYPE) {
                type = TREE_TYPE(type);
            }
            // An owner of its storage, such as an arena, holds objects of each
            // type, so it can hold each target of the result (the marked
            // owners).
            bool const holds_each_type = type != NULL_TREE && owns_its_storage(type);
            bool const is_named = is_copy_of_result || holds_each_type
                               || could_name(result, type, Lend::part, runs_, ByteReading::held_bytes, borrows)
                               || names_by_bytes(type);
            if (origin != NULL_TREE && is_named) {
                out.push_back(origin);
            }
        }
    }

    // The origins of an argument by reference or by pointer, under LEND: the
    // borrows that the object holds, when RESULT can carry them on, and the
    // object itself when LEND and the type of the object let the result name
    // it (could_name).  The object of the address of an lvalue is that lvalue,
    // the object of a reference is its referent, and the object of a pointer
    // value is what the pointer names, whose origins are the origins of the
    // value.  An object of an empty class, such as a key or a tag, holds
    // nothing that a borrow can name, so it is an origin only when the result
    // can name its class.  READING is the byte reading of the parameter
    // (takes_object_of_each_class), and PLACE tells how the call holds the
    // object (the parameters by value).  Returns true when the argument names
    // an object that holds a value.
    bool add_reference_argument(tree argument, Lend lend, tree result, std::vector<tree>& out, int depth,
                                ByteReading reading = ByteReading::held_bytes, ObjectPlace place = ObjectPlace::lent) {
        tree stripped = strip_conversions(argument);
        if (stripped == NULL_TREE || TREE_TYPE(stripped) == NULL_TREE || !POINTER_TYPE_P(TREE_TYPE(stripped))) {
            return false;
        }
        tree object_type = TREE_TYPE(TREE_TYPE(stripped));
        // An empty object holds no part that a borrow can name, but a result can name
        // the object itself, as a closure that captures it by reference does.
        if (object_type != NULL_TREE && CLASS_TYPE_P(object_type) && is_empty_class(object_type)
            && !could_name(result, object_type, Lend::exact, runs_, ByteReading::held_bytes, PartsOfBorrow::enter,
                           place)) {
            return false;
        }
        // A cast that makes a pointer to a type of one byte from the address of
        // an object of another type gives the bytes of that object, as a cast
        // through void to a char pointer does (the byte reading).
        tree const given = argument != NULL_TREE ? TREE_TYPE(argument) : NULL_TREE;
        tree const given_target =
            given != NULL_TREE && POINTER_TYPE_P(given) ? TYPE_MAIN_VARIANT(TREE_TYPE(given)) : NULL_TREE;
        if (is_one_byte_type(given_target) && given_target != element_class(object_type)) {
            reading = ByteReading::each_object;
        }
        // The front end gives a conditional of two lvalues as a conditional of
        // their addresses, as in a return of one of two named holders that the
        // call moves.  So each arm is an argument of its own.
        if (TREE_CODE(stripped) == COND_EXPR) {
            bool const is_first_value =
                add_reference_argument(TREE_OPERAND(stripped, 1), lend, result, out, depth + 1, reading, place);
            bool const is_second_value =
                add_reference_argument(TREE_OPERAND(stripped, 2), lend, result, out, depth + 1, reading, place);
            return is_first_value || is_second_value;
        }
        bool const is_address = TREE_CODE(stripped) == ADDR_EXPR;
        bool const is_pointer_value = !is_address && TREE_CODE(TREE_TYPE(stripped)) == POINTER_TYPE;
        if (is_pointer_value) {
            add_forwarded_pointer(stripped, TREE_TYPE(stripped), result, out, depth + 1);
            return true;
        }
        tree object = is_address ? TREE_OPERAND(stripped, 0) : stripped;
        BorrowAnswer const answer = borrow_answer(object_type);
        if (answer.can_hold && forwards(result, object_type)) {
            add_named_origins(object, result, out, depth + 1);
        }
        // A class that holds a borrow, such as a class with a pointer member, is
        // also an object that a result can name by its own class, as a Ref of it
        // does.  A View or a Ref that a door gives also names the object by a
        // part that the class holds, as a View of its elements does.
        bool const is_lent = lend != Lend::forward_only;
        bool const is_door_borrow = lend == Lend::part && result != NULL_TREE && is_borrow_class(result);
        auto const names = [&](Lend how) {
            return could_name(result, object_type, how, runs_, reading, PartsOfBorrow::enter, place);
        };
        bool const is_named_itself =
            answer.can_hold && is_lent
            && (names(Lend::exact) || (is_door_borrow && could_name_own_part(result, object_type, reading, place)));
        if (is_named_itself || (answer.can_hold_none && is_lent && names(lend))) {
            add_object(object, out, depth + 1);
        }
        // An incomplete class can be empty, so a wide reading also lends the next
        // argument.
        return open_answer == OpenAnswer::no || !CLASS_TYPE_P(object_type) || COMPLETE_TYPE_P(object_type);
    }

    // The origins of the borrows that CALL can store into the object of the
    // argument at HOLDER_INDEX, of the class HOLDER (the stores into a holder).
    // Another argument is stored when the type of its parameter, with no
    // reference and no const, holds a borrow and HOLDER keeps a value of that
    // type (carries_type).  Then the store copies the borrows of the argument,
    // also through a const reference, as set(View const&) does into a member.
    // An argument by a reference to a value that holds no borrow is no origin.
    // The walk does not read the body of the callee, so it reads each such
    // argument as stored (fail closed).  An argument at a parameter that
    // CRUCIBLE_LIFETIMEBOUND marks is stored itself, also when HOLDER keeps it
    // only through a Ref, as put(holder, local) with h.ref = some(to(p)) does:
    // the mark states that the callee keeps a borrow of it.  The unit of the
    // body of such a callee gives the kind unmarked-store of the rule
    // lifetime-twin when the body stores a borrow of a parameter with no mark.
    // ValueMark::ignore gives what stays when no parameter by value has a mark.
    enum class ValueMark : std::uint8_t {
        read,
        ignore,
    };
    void add_store_origins(tree call, int holder_index, tree holder, std::vector<tree>& out, int depth,
                           ValueMark mark = ValueMark::read) {
        tree const callee = cp_get_callee_fndecl_nofold(call);
        int const count = argument_count(call);
        for (int index = 0; index < count; ++index) {
            tree const argument = argument_at(call, index);
            tree const type = argument != NULL_TREE ? TREE_TYPE(argument) : NULL_TREE;
            tree const parameter = index != holder_index ? parameter_type_at(call, callee, index) : NULL_TREE;
            bool const is_reference = parameter != NULL_TREE && TREE_CODE(parameter) == REFERENCE_TYPE;
            tree const value = is_reference ? TREE_TYPE(parameter) : parameter;
            tree const kept = value != NULL_TREE ? TYPE_MAIN_VARIANT(value) : NULL_TREE;
            bool const is_marked = parameter != NULL_TREE && is_marked_parameter_at(callee, index);
            bool const is_carried = kept != NULL_TREE && can_hold_borrow(kept) && carries_type(holder, kept);
            if (type == NULL_TREE || kept == NULL_TREE || (!is_marked && !is_carried)) {
                continue;
            }
            if (is_marked && is_reference && POINTER_TYPE_P(type)) {
                add_object(argument_object(argument), out, depth + 1);
            }
            // A parameter by value ends with the call.  So the mark on it states
            // that the callee keeps the borrow that the value holds, also when
            // HOLDER is a borrow itself and carries_type finds no value in it.
            bool const is_marked_value =
                is_marked && !is_reference && mark == ValueMark::read && could_forward(holder, kept, runs_);
            if (!is_carried && !is_marked_value) {
                continue;
            }
            // A value by a reference gives the borrows that it holds, and a
            // value, also a pointer, gives its own origins.  The store copies a
            // value of the kept type, so the borrows that it copies are the
            // ones that the kept type can name, and not the storage of the
            // holder, whose own pointers name its elements.  An origin holds a
            // target of the kept type only outside a borrow class (the parts
            // of a borrow, add_named_origins): an element of a local list of
            // values that hold a Ref names the target of the Ref, and not the
            // list.
            if (is_reference && POINTER_TYPE_P(type)) {
                add_reference_argument(argument, Lend::forward_only, kept, out, depth + 1);
            } else {
                add_named_origins(argument, kept, out, depth + 1);
            }
        }
    }

private:
    // One node of a round of record_locals.
    void record_node(tree current) {
        if (TREE_CODE(current) == DECL_EXPR) {
            tree decl = DECL_EXPR_DECL(current);
            if (VAR_P(decl) && DECL_INITIAL(decl) != NULL_TREE) {
                note_value(decl, DECL_INITIAL(decl));
            }
        } else if (TREE_CODE(current) == INIT_EXPR || TREE_CODE(current) == MODIFY_EXPR) {
            // An initialization of a member of a local gives its origins to the
            // local, as the front end splits a braced aggregate into one
            // initialization for each member.
            tree target = strip_conversions(TREE_OPERAND(current, 0));
            while (target != NULL_TREE && TREE_CODE(target) == COMPONENT_REF) {
                target = strip_conversions(TREE_OPERAND(target, 0));
            }
            if (target != NULL_TREE && (VAR_P(target) || TREE_CODE(target) == RESULT_DECL)) {
                note_value(target, TREE_OPERAND(current, 1));
            }
        } else if (TREE_CODE(current) == CALL_EXPR || TREE_CODE(current) == AGGR_INIT_EXPR) {
            // A call that builds a class in place writes its slot, as the
            // initializer of a local of a class type does.
            tree slot =
                TREE_CODE(current) == AGGR_INIT_EXPR ? strip_conversions(AGGR_INIT_EXPR_SLOT(current)) : NULL_TREE;
            if (slot != NULL_TREE && (VAR_P(slot) || TREE_CODE(slot) == RESULT_DECL)) {
                note_value(slot, current);
            }
            tree callee = cp_get_callee_fndecl_nofold(current);
            // An assignment operator writes its object, also a member or an
            // element of a local, as a store into a member does.  Only the
            // address of a member or an element names the local.  A pointer
            // value, such as the slot of a pointer member plus an offset,
            // names the storage of the pointer, and not the local that holds
            // the pointer.
            if (callee != NULL_TREE && TREE_CODE(callee) == FUNCTION_DECL && DECL_ASSIGNMENT_OPERATOR_P(callee)
                && argument_count(current) == 2) {
                tree target = strip_conversions(argument_at(current, 0));
                if (target != NULL_TREE && TREE_CODE(target) == ADDR_EXPR) {
                    target = strip_conversions(TREE_OPERAND(target, 0));
                    while (target != NULL_TREE
                           && (TREE_CODE(target) == COMPONENT_REF || TREE_CODE(target) == ARRAY_REF)) {
                        target = strip_conversions(TREE_OPERAND(target, 0));
                    }
                }
                if (target != NULL_TREE && (VAR_P(target) || TREE_CODE(target) == RESULT_DECL)) {
                    note_value(target, copy_source(argument_at(current, 1)));
                }
            }
            note_holder_stores(current, callee);
            // A constructor that a declaration with a parenthesized or braced
            // initializer calls builds the local in place through its object
            // argument, also a member or a base of the local.  So the local
            // takes the origins of the call.
            if (TREE_CODE(current) == CALL_EXPR && callee != NULL_TREE && TREE_CODE(callee) == FUNCTION_DECL
                && DECL_CONSTRUCTOR_P(callee) && argument_count(current) >= 1) {
                tree target = strip_conversions(argument_at(current, 0));
                target = target != NULL_TREE && TREE_CODE(target) == ADDR_EXPR
                           ? strip_conversions(TREE_OPERAND(target, 0))
                           : NULL_TREE;
                while (target != NULL_TREE && TREE_CODE(target) == COMPONENT_REF) {
                    target = strip_conversions(TREE_OPERAND(target, 0));
                }
                if (target != NULL_TREE && (VAR_P(target) || TREE_CODE(target) == RESULT_DECL)) {
                    note_value(target, current);
                }
            }
        }
    }

    // Adds the origins of VALUE to the local DECL: the borrows of a local
    // that holds a borrow.  A local reference keeps two sets: the objects that
    // it names, and the origins of the borrows that those objects hold.
    void note_value(tree decl, tree value) {
        if (decl_function_context(decl) != function_ || TREE_STATIC(decl)) {
            return;
        }
        if (TREE_CODE(TREE_TYPE(decl)) == REFERENCE_TYPE) {
            reference_values_.emplace(DECL_UID(decl), value);
            std::vector<tree> objects;
            std::vector<tree> origins;
            add_reference_value(value, objects, origins, 0);
            add_new(reference_objects_[DECL_UID(decl)], objects);
            add_new(reference_origins_[DECL_UID(decl)], origins);
            return;
        }
        if (!can_hold_borrow(TREE_TYPE(decl))) {
            return;
        }
        if (names_places_ && TREE_CODE(TREE_TYPE(decl)) == POINTER_TYPE) {
            std::vector<tree> places;
            add_places(value, places, 0);
            add_new(pointer_places_[DECL_UID(decl)], places);
        }
        // A reference value gives the borrows of the object that it names
        // (add_held_origins), and an address also names its object, as the
        // initialization of a reference member binds it.  The arm of an
        // assignment operator gives the source of its copy (copy_source).
        std::vector<tree> found;
        bool const is_reference_value = TREE_TYPE(value) != NULL_TREE && TREE_CODE(TREE_TYPE(value)) == REFERENCE_TYPE;
        if (is_reference_value) {
            add_held_origins(value, found, 0);
        } else {
            add_origins(value, found, 0);
        }
        add_new(local_origins_[DECL_UID(decl)], found);
    }

    // The stores into a holder: a call that takes a local, through its members
    // and its elements, by a reference or a pointer that holder_class accepts
    // gives the local the origins that the call can store into it
    // (add_store_origins), as append of a list of Views stores its View.  The
    // local itself is no origin of its own store: the call writes that storage.
    // Complexity: the square of the arguments of the call, times the walk of
    // one argument.
    void note_holder_stores(tree call, tree callee) {
        int const count = argument_count(call);
        for (int index = 0; count >= 2 && index < count; ++index) {
            tree const holder = holder_class(call, callee, index);
            std::vector<tree> holders;
            if (holder != NULL_TREE) {
                add_holder_objects(argument_at(call, index), holders);
            }
            if (holders.empty()) {
                continue;
            }
            std::vector<tree> found;
            add_store_origins(call, index, holder, found, 0);
            for (tree decl : holders) {
                std::vector<tree> stored;
                for (tree origin : found) {
                    if (origin != decl) {
                        stored.push_back(origin);
                    }
                }
                if (decl_function_context(decl) == function_ && !TREE_STATIC(decl)
                    && can_hold_borrow(TREE_TYPE(decl))) {
                    add_new(local_origins_[DECL_UID(decl)], stored);
                }
            }
        }
    }

    // The locals and the result of this frame that the argument ARGUMENT by a
    // reference or a pointer names (the stores into a holder): the object of
    // an address, through its members and its elements, the object of a local
    // reference, and the objects that a pointer value names.
    void add_holder_objects(tree argument, std::vector<tree>& out) {
        tree const stripped = strip_conversions(argument);
        if (stripped == NULL_TREE || TREE_TYPE(stripped) == NULL_TREE) {
            return;
        }
        std::vector<tree> named;
        if (TREE_CODE(stripped) != ADDR_EXPR && TREE_CODE(TREE_TYPE(stripped)) == POINTER_TYPE) {
            add_origins(stripped, named, 0);
        } else {
            tree root = argument_object(argument);
            while (root != NULL_TREE && (TREE_CODE(root) == COMPONENT_REF || TREE_CODE(root) == ARRAY_REF)) {
                root = strip_conversions(TREE_OPERAND(root, 0));
            }
            if (root != NULL_TREE && TREE_CODE(root) == RESULT_DECL) {
                named.push_back(root);
            } else {
                add_object(argument_object(argument), named, 0);
            }
        }
        for (tree object : named) {
            if (object != NULL_TREE && (VAR_P(object) || TREE_CODE(object) == RESULT_DECL)) {
                out.push_back(object);
            }
        }
    }

    // The objects that the initializer VALUE of a local reference names, and
    // the origins of the borrows that they hold.  The origins of a pointer
    // value are the objects that it names, so they go into the two sets.  The
    // front end gives a conditional of two lvalues as a conditional of their
    // addresses, so each arm is an initializer of its own.
    void add_reference_value(tree value, std::vector<tree>& objects, std::vector<tree>& origins, int depth) {
        tree stripped = strip_conversions(value);
        if (stripped == NULL_TREE || TREE_TYPE(stripped) == NULL_TREE || !POINTER_TYPE_P(TREE_TYPE(stripped))) {
            return;
        }
        if (depth > kEscapeDepth) {
            objects.push_back(error_mark_node);
            return;
        }
        if (TREE_CODE(stripped) == COND_EXPR) {
            add_reference_value(TREE_OPERAND(stripped, 1), objects, origins, depth + 1);
            add_reference_value(TREE_OPERAND(stripped, 2), objects, origins, depth + 1);
            return;
        }
        bool const is_address = TREE_CODE(stripped) == ADDR_EXPR;
        if (!is_address && TREE_CODE(TREE_TYPE(stripped)) == POINTER_TYPE) {
            add_pointed_objects(stripped, objects, 0);
            add_origins(stripped, origins, 0);
            return;
        }
        tree const object = is_address ? TREE_OPERAND(stripped, 0) : stripped;
        add_object(object, objects, 0);
        if (can_hold_borrow(TREE_TYPE(TREE_TYPE(stripped)))) {
            add_held_origins(object, origins, 0);
        }
    }

    // Adds each tree of ADDED that HELD does not hold to HELD, and notes the
    // growth for record_locals.  An answer about a call can read HELD, so a growth
    // drops the kept answers.  Complexity: the product of the two sizes.
    void add_new(std::vector<tree>& held, const std::vector<tree>& added) {
        for (tree origin : added) {
            if (std::find(held.begin(), held.end(), origin) == held.end()) {
                held.push_back(origin);
                is_grown_ = true;
                call_answers_.clear();
            }
        }
    }

    // The objects that the pointer value POINTER names.  The walk of the places reads its
    // places, and each other walk its origins, which also hold the borrows of the objects.
    void add_pointed_objects(tree pointer, std::vector<tree>& out, int depth) {
        if (names_places_) {
            add_places(pointer, out, depth);
        } else {
            add_origins(pointer, out, depth);
        }
    }

    // What a call with the result RESULT can carry on from POINTER, an argument of the type
    // TYPE: the objects that the pointer names, and in the walk of the places also the
    // objects that they borrow, when such a borrow can give a place.
    void add_forwarded_pointer(tree pointer, tree type, tree result, std::vector<tree>& out, int depth) {
        if (forwards(result, type)) {
            add_pointed_objects(pointer, out, depth);
        }
        if (names_places_ && forwards(result, TREE_TYPE(type))) {
            add_origins(pointer, out, depth);
        }
    }

    // True when RESULT can carry on a borrow that HELD holds (could_forward).  In the walk
    // of the places, a result that names a place for writing carries on no borrow of a const
    // object (gives_writable_place).
    bool forwards(tree result, tree held) const {
        ReadClasses visited;
        return could_forward(result, held, runs_)
            && (!names_places_ || !names_writable_place(result) || gives_writable_place(held, visited, 0));
    }

public:
    // The objects that the reference or the pointer value VALUE names as the
    // place of a store, in the walk of the places (the stores).  A local pointer
    // names each object whose address the body gives it.  Its origins also hold the
    // borrows of those objects, which are no place of the store, so the places have
    // a set of their own.  Complexity: linear in the nodes of VALUE.
    void add_places(tree value, std::vector<tree>& out, int depth) {
        tree const stripped = strip_conversions(value);
        if (stripped == NULL_TREE || TREE_TYPE(stripped) == NULL_TREE || !POINTER_TYPE_P(TREE_TYPE(stripped))) {
            return;
        }
        if (depth > kEscapeDepth) {
            out.push_back(error_mark_node);
        } else if (TREE_CODE(stripped) == ADDR_EXPR) {
            add_object(TREE_OPERAND(stripped, 0), out, depth + 1);
        } else if (TREE_CODE(TREE_TYPE(stripped)) == REFERENCE_TYPE) {
            add_object(stripped, out, depth + 1);
        } else if (TREE_CODE(stripped) == COND_EXPR) {
            add_places(TREE_OPERAND(stripped, 1), out, depth + 1);
            add_places(TREE_OPERAND(stripped, 2), out, depth + 1);
        } else if (TREE_CODE(stripped) == CALL_EXPR) {
            // A call that gives a pointer, as the arrow of a Ref or of a Box does.
            add_call_objects(stripped, out, depth + 1);
        } else if (TREE_CODE(stripped) == TARGET_EXPR) {
            add_places(TARGET_EXPR_INITIAL(stripped), out, depth + 1);
        } else if (TREE_CODE(stripped) == MODIFY_EXPR || TREE_CODE(stripped) == COMPOUND_EXPR) {
            // An assignment and a comma give their last operand.
            add_places(TREE_OPERAND(stripped, 1), out, depth + 1);
        } else if (TREE_CODE(stripped) == PREINCREMENT_EXPR || TREE_CODE(stripped) == POSTINCREMENT_EXPR
                   || TREE_CODE(stripped) == PREDECREMENT_EXPR || TREE_CODE(stripped) == POSTDECREMENT_EXPR) {
            // A step of a pointer stays in the run of its object.
            add_places(TREE_OPERAND(stripped, 0), out, depth + 1);
        } else if (is_this_parameter(stripped)) {
            out.push_back(stripped);
        } else if (VAR_P(stripped) || TREE_CODE(stripped) == PARM_DECL) {
            auto found = pointer_places_.find(DECL_UID(stripped));
            if (found != pointer_places_.end()) {
                out.insert(out.end(), found->second.begin(), found->second.end());
            }
            add_borrowed_target(stripped, out);
        } else if (!add_borrowed_target(stripped, out)) {
            // A pointer that a part of a local holds names what the local borrows.
            add_named_origins(stripped, TREE_TYPE(stripped), out, depth + 1);
        }
    }

    // The target of a borrow that the lvalue VALUE holds, in the walk of the places, when the
    // caller gave the object of VALUE or a borrow of it (outer_root).  That target outlives
    // the frame, as the owner behind `owner_->first` with a member `Ref<Owner> owner_` does.
    // A value that gives no place for writing has no such target (gives_writable_place).  Of a
    // parameter or a capture by value only a pointer or a borrow class counts, because an
    // owner by value ends with the frame together with its object.  One node stands for the
    // targets of one type and one declaration in each set, so a set that holds the node does
    // not grow.  Returns true when VALUE has such a path.
    bool add_borrowed_target(tree value, std::vector<tree>& out) {
        tree const root = names_places_ ? outer_root(value, Path::pointers) : NULL_TREE;
        if (root == NULL_TREE) {
            return false;
        }
        tree const given = TREE_TYPE(value);
        tree const type = TREE_CODE(given) == REFERENCE_TYPE ? TREE_TYPE(given) : given;
        bool const is_by_value = !is_this_parameter(root) && TREE_CODE(TREE_TYPE(root)) != REFERENCE_TYPE
                              && (TREE_CODE(root) == PARM_DECL || is_value_capture_proxy(root));
        bool const is_borrow = POINTER_TYPE_P(type) || is_borrow_class(type);
        ReadClasses visited;
        if ((is_borrow || !is_by_value) && can_hold_borrow(type) && gives_writable_place(type, visited, 0)) {
            std::pair const key{DECL_UID(root), TYPE_UID(TYPE_MAIN_VARIANT(type))};
            auto const [found, is_new] = borrowed_targets_.try_emplace(key, NULL_TREE);
            if (is_new) {
                found->second = build1(INDIRECT_REF, type, root);
            }
            out.push_back(found->second);
        }
        return true;
    }

    // True when the walk gives each parameter by reference that an origin
    // names too, for the borrowed parameters, and not only the objects that
    // end with the frame.
    bool reads_reference_parameters_ = false;
    // True when the walk gives the object parameter this as the origin of a
    // value of this, for the stores into an object of static or thread storage.
    bool reads_object_parameter_ = false;
    // True for the walk of the places, which names the places of the stores (add_places).
    // It gives the object that a parameter or a capture by value borrows too.  And it alone
    // asks whether a call can give a place for writing (lends_only_for_reading): a borrow
    // of a const local ends with the local, so a walk of a value must not ask it.
    bool names_places_ = false;

private:
    tree function_;
    // How the walk reads an owner whose run lives outside it.
    OutsideRuns runs_;
    bool is_grown_ = false;
    std::unordered_map<unsigned, std::vector<tree>> local_origins_;
    std::unordered_map<unsigned, std::vector<tree>> reference_objects_;
    std::unordered_map<unsigned, std::vector<tree>> reference_origins_;
    std::unordered_map<unsigned, tree> reference_values_;
    std::unordered_map<unsigned, std::vector<tree>> pointer_places_;
    std::map<std::pair<unsigned, unsigned>, tree> borrowed_targets_;
    // The kept answers about the calls (add_call_answer).  The walk of one body
    // holds them, so no collection runs between two reads of a key.
    std::map<std::pair<tree, CallQuestion>, std::vector<tree>> call_answers_;
    std::uint64_t call_reads_ = 0;
};

// The data of the walk of the returns of one function.
struct ReturnWalk {
    OriginWalk* origins = nullptr;
    tree function = NULL_TREE;
};

}  // namespace

// The text of an object of a finding.
std::string object_text(tree decl) {
    if (is_beyond_bound(decl)) {
        return "an object behind the depth bound of the walk";
    }
    if (DECL_NAME(decl) != NULL_TREE && VAR_P(decl) && is_capture_proxy(decl)) {
        return "the capture " + identifier_text(DECL_NAME(decl));
    }
    if (TREE_CODE(decl) == PARM_DECL && is_this_parameter(decl)) {
        return "the object of the member function";
    }
    if (DECL_ARTIFICIAL(decl) || DECL_NAME(decl) == NULL_TREE) {
        return "a temporary";
    }
    if (VAR_P(decl) && DECL_THREAD_LOCAL_P(decl)) {
        return "the thread_local " + identifier_text(DECL_NAME(decl));
    }
    return (TREE_CODE(decl) == PARM_DECL ? "the parameter " : "the local ") + identifier_text(DECL_NAME(decl));
}

namespace {

// True for a parameter by an rvalue reference.
bool is_rvalue_parameter(tree decl) {
    return TREE_CODE(decl) == PARM_DECL && TREE_CODE(TREE_TYPE(decl)) == REFERENCE_TYPE
        && TYPE_REF_IS_RVALUE(TREE_TYPE(decl));
}

// The check of one node of the body of a function: a return (the finding).
void check_return(const ReturnWalk& walk, tree current) {
    if (TREE_CODE(current) != RETURN_EXPR || TREE_OPERAND(current, 0) == NULL_TREE) {
        return;
    }
    std::vector<tree> found;
    walk.origins->add_origins(TREE_OPERAND(current, 0), found, 0);
    // A result by an rvalue reference forwards a parameter by an rvalue
    // reference on, as get of an rvalue Record does, and the caller reads it
    // in the full expression of the call.
    tree const result = TREE_TYPE(DECL_RESULT(walk.function));
    bool const is_forwarding = TREE_CODE(result) == REFERENCE_TYPE && TYPE_REF_IS_RVALUE(result);
    for (tree origin : found) {
        if (origin == NULL_TREE || !walk.origins->ends_with_frame(origin)
            || (is_forwarding && is_rvalue_parameter(origin))) {
            continue;
        }
        location_t location = EXPR_HAS_LOCATION(current) ? EXPR_LOCATION(current) : DECL_SOURCE_LOCATION(walk.function);
        Place place = place_of(location, Scope::quarantine);
        if (place.file != nullptr) {
            add_finding(Kind::escaped_borrow, nullptr, place, "borrow of " + object_text(origin));
        }
        break;
    }
}

// The place that a store writes (the stores).  OBJECT is the object outside the
// frame that the target names itself: the parameter by reference, the proxy of
// a capture by reference, the object parameter this, or the object of static or
// thread storage.  When OBJECT is null, NAME is the reference or the pointer
// value through which the target names its object, or null for a target that is
// an object of the frame.
struct StorePlace {
    tree object = NULL_TREE;
    tree name = NULL_TREE;
    // A local that NAME can name beside OBJECT, or null.  The store can be a correct one
    // into that local, so the error names the way out.
    tree local = NULL_TREE;

    // True for a place that can be an object outside the frame.
    bool can_be_outside() const { return object != NULL_TREE || name != NULL_TREE; }
};

// One store of a value that holds a borrow into an object that outlives the
// frame (the stores).  VALUE is the stored value, or the call of a constructor
// that builds the object in place.
struct Store {
    StorePlace place{};
    tree value = NULL_TREE;
    bool is_construction = false;
    location_t location = UNKNOWN_LOCATION;
    // VALUE is the argument of an assignment operator: a reference to the
    // object whose borrows the store copies.
    bool is_assignment = false;
    // VALUE is a call that can store into the object of its argument at
    // HOLDER_INDEX, of the class HOLDER (the stores into a holder), or -1.
    int holder_index = -1;
    tree holder = NULL_TREE;
    // VALUE is a call whose mark states that the callee keeps its argument at
    // KEPT_INDEX in static storage (mark_states_static_store), or -1.  Then the
    // place is the callee.
    int kept_index = -1;
};

// True for the object parameter of the call operator of a closure: the first
// parameter of a member function of a closure type.  The front end names it
// __closure and not this, so is_this_parameter does not read it.
bool is_closure_object_parameter(tree decl) {
    if (decl == NULL_TREE || TREE_CODE(decl) != PARM_DECL || !DECL_ARTIFICIAL(decl)) {
        return false;
    }
    tree const function = DECL_CONTEXT(decl);
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL || DECL_ARGUMENTS(function) != decl) {
        return false;
    }
    tree const owner = DECL_CONTEXT(function);
    return owner != NULL_TREE && TYPE_P(owner) && LAMBDA_TYPE_P(owner);
}

// True for the pointer this of a member function, also as a capture of a closure
// in its body.  A capture of the object itself holds a copy, and the front end
// gives that capture the address of the copy as its value.
bool is_this_pointer(tree decl) {
    if (decl == NULL_TREE || !is_this_parameter(decl) || TREE_CODE(TREE_TYPE(decl)) != POINTER_TYPE) {
        return false;
    }
    tree const value =
        VAR_P(decl) && DECL_HAS_VALUE_EXPR_P(decl) ? strip_conversions(DECL_VALUE_EXPR(decl)) : NULL_TREE;
    return value == NULL_TREE || TREE_CODE(value) != ADDR_EXPR;
}

// True for a declaration that names an object of the caller: a parameter by
// reference, the object parameter of a call operator, the pointer this, or a
// capture by reference of a closure.
bool names_object_of_caller(tree decl) {
    bool const is_parameter = decl != NULL_TREE && TREE_CODE(decl) == PARM_DECL
                           && (is_closure_object_parameter(decl) || TREE_CODE(TREE_TYPE(decl)) == REFERENCE_TYPE);
    return is_parameter || is_this_pointer(decl) || is_reference_capture(decl);
}

// The place that the reference or the pointer value VALUE names: the object of
// a declaration that names an object of the caller, or the name itself for
// each other value.
StorePlace place_of_name(tree value) {
    if (names_object_of_caller(value)) {
        return StorePlace{value, NULL_TREE};
    }
    bool const is_name = value != NULL_TREE && TREE_TYPE(value) != NULL_TREE && POINTER_TYPE_P(TREE_TYPE(value));
    return StorePlace{NULL_TREE, is_name ? value : NULL_TREE};
}

// The place that the lvalue TARGET names, through its members and its elements
// (StorePlace).  A capture by value is a member of the closure object, so its
// place is the object parameter of the call operator, and a name of a
// structured binding over a reference is a member of the object of that
// reference.  With IS_ADDRESS, TARGET is the address of the object, as the
// object argument of an assignment operator or a constructor is.  The front
// end reads a parameter by reference and a capture by reference through a
// dereference, and the address of the object is the parameter or the proxy
// itself.
StorePlace store_place_of(tree target, bool is_address) {
    target = strip_conversions(target);
    if (is_address) {
        if (target == NULL_TREE || TREE_CODE(target) != ADDR_EXPR) {
            return place_of_name(target);
        }
        target = strip_conversions(TREE_OPERAND(target, 0));
    }
    for (int depth = 0; target != NULL_TREE && depth < kEscapeDepth; ++depth) {
        tree const part = is_value_capture_proxy(target) ? DECL_VALUE_EXPR(target) : bound_part(target);
        if (part != NULL_TREE) {
            target = strip_conversions(part);
            continue;
        }
        if (TREE_CODE(target) != COMPONENT_REF && TREE_CODE(target) != ARRAY_REF) {
            break;
        }
        target = strip_conversions(TREE_OPERAND(target, 0));
    }
    if (target == NULL_TREE) {
        return StorePlace{};
    }
    if (TREE_CODE(target) == INDIRECT_REF) {
        return place_of_name(strip_conversions(TREE_OPERAND(target, 0)));
    }
    bool const is_static =
        VAR_P(target) && (TREE_STATIC(target) || DECL_EXTERNAL(target) || DECL_THREAD_LOCAL_P(target));
    return StorePlace{is_static ? target : NULL_TREE, NULL_TREE};
}

// Adds to STORES each store of the node CURRENT of a body into an object
// outside the frame, whose type holds a borrow (the stores): an assignment or
// an initialization, a call of an assignment operator, a call that builds such
// an object in place, and a call that can store into it (the stores into a
// holder).  A call that gives a class by value is an AGGR_INIT_EXPR, also the
// call of an assignment operator.
void collect_store(tree current, std::vector<Store>& stores) {
    location_t const location = EXPR_HAS_LOCATION(current) ? EXPR_LOCATION(current) : UNKNOWN_LOCATION;
    if (TREE_CODE(current) == INIT_EXPR || TREE_CODE(current) == MODIFY_EXPR) {
        tree target = TREE_OPERAND(current, 0);
        StorePlace const place = store_place_of(target, false);
        if (place.can_be_outside() && can_hold_borrow(TREE_TYPE(target))) {
            stores.push_back(Store{place, TREE_OPERAND(current, 1), false, location});
        }
        return;
    }
    if (TREE_CODE(current) == AGGR_INIT_EXPR) {
        StorePlace const place = store_place_of(AGGR_INIT_EXPR_SLOT(current), false);
        if (place.can_be_outside() && can_hold_borrow(TREE_TYPE(AGGR_INIT_EXPR_SLOT(current)))) {
            stores.push_back(Store{place, current, true, location});
        }
    } else if (TREE_CODE(current) != CALL_EXPR) {
        return;
    }
    tree callee = cp_get_callee_fndecl_nofold(current);
    // A call that takes an object outside the frame by a reference or a
    // pointer that holder_class accepts can store into it a borrow of each
    // other argument (the stores into a holder).
    for (int index = 0; argument_count(current) >= 2 && index < argument_count(current); ++index) {
        tree const holder = holder_class(current, callee, index);
        StorePlace const place = holder != NULL_TREE ? store_place_of(argument_at(current, index), true) : StorePlace{};
        if (place.can_be_outside()) {
            stores.push_back(Store{place, current, false, location, false, index, holder});
        }
    }
    if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL || argument_count(current) < 1) {
        return;
    }
    for (int index = 0; index < argument_count(current); ++index) {
        if (mark_states_static_store(callee, index)) {
            Store store{StorePlace{callee, NULL_TREE}, current, false, location};
            store.kept_index = index;
            stores.push_back(store);
        }
    }
    bool const is_assignment = DECL_ASSIGNMENT_OPERATOR_P(callee) && argument_count(current) == 2;
    bool const is_construction = TREE_CODE(current) == CALL_EXPR && DECL_CONSTRUCTOR_P(callee);
    if (!is_assignment && !is_construction) {
        return;
    }
    // The object argument of a member, and the first argument of an operator
    // of namespace scope such as operator^= of std::byte, is the address of
    // the target.
    tree object = argument_at(current, 0);
    tree object_type = object != NULL_TREE ? TREE_TYPE(object) : NULL_TREE;
    if (object_type == NULL_TREE || !POINTER_TYPE_P(object_type)) {
        return;
    }
    StorePlace const place = store_place_of(object, true);
    if (place.can_be_outside() && can_hold_borrow(TREE_TYPE(object_type))) {
        tree value = is_assignment ? argument_at(current, 1) : current;
        stores.push_back(Store{place, value, is_construction, location, is_assignment});
    }
}

}  // namespace

// The text of the object outside the frame of a store.
std::string place_text(tree place) {
    if (is_beyond_bound(place)) {
        return "an object behind the depth bound of the walk";
    }
    if (is_borrowed_target(place)) {
        tree const decl = TREE_OPERAND(place, 0);
        return is_value_capture_proxy(decl) ? "the target of the capture " + identifier_text(DECL_NAME(decl))
                                            : "the target of " + place_text(decl);
    }
    if (is_this_pointer(place)) {
        return "the object of the member function";
    }
    if (is_closure_object_parameter(place) || is_value_capture_proxy(place)) {
        return "the closure object";
    }
    std::string const name = DECL_NAME(place) != NULL_TREE ? identifier_text(DECL_NAME(place)) : "(unnamed)";
    if (TREE_CODE(place) == FUNCTION_DECL) {
        return "the static storage of " + name + "()";
    }
    if (TREE_CODE(place) == PARM_DECL) {
        return "the parameter " + name;
    }
    if (is_reference_capture(place)) {
        return "the capture " + name;
    }
    return (DECL_THREAD_LOCAL_P(place) ? "the thread_local " : "the static ") + name;
}

namespace {

// True when the object ORIGIN outlives the object of static or thread storage
// PLACE: an object of static storage, and for a place of thread storage also an
// object of thread storage (the stores).  The place of a callee whose mark
// states the store can be each object of static storage.
bool outlives_static_place(tree origin, tree place) {
    return VAR_P(origin) && (TREE_STATIC(origin) || DECL_EXTERNAL(origin))
        && (!DECL_THREAD_LOCAL_P(origin) || (VAR_P(place) && DECL_THREAD_LOCAL_P(place)));
}

// Adds to FOUND the origins of ARGUMENT, which a callee keeps in static storage:
// the object that it names, and the borrows that it holds.  The walk of the
// origins gives no object of thread storage, because it outlives the frame, so
// this names one itself.
void add_kept_origins(OriginWalk& origins, tree argument, std::vector<tree>& found) {
    tree object = strip_conversions(argument);
    if (object == NULL_TREE) {
        return;
    }
    if (TREE_CODE(object) == ADDR_EXPR) {
        origins.add_object(TREE_OPERAND(object, 0), found, 0);
        object = strip_conversions(TREE_OPERAND(object, 0));
        while (object != NULL_TREE && (TREE_CODE(object) == COMPONENT_REF || TREE_CODE(object) == ARRAY_REF)) {
            object = strip_conversions(TREE_OPERAND(object, 0));
        }
        if (object != NULL_TREE && VAR_P(object) && DECL_THREAD_LOCAL_P(object)) {
            found.push_back(object);
        }
    }
    origins.add_origins(argument, found, 0);
}

// True when ORIGIN is a parameter of FUNCTION whose own mark states the store
// into static storage, so the caller of FUNCTION answers for the object.
// Complexity: linear in the parameters.
bool is_kept_by_mark(tree origin, tree function) {
    int index = 0;
    tree parameter = DECL_ARGUMENTS(function);
    for (; parameter != NULL_TREE && parameter != origin; parameter = DECL_CHAIN(parameter)) {
        ++index;
    }
    return parameter != NULL_TREE && mark_states_static_store(function, index);
}

// The places of the findings whose store is a call that gives a borrow to an object
// (the stores into a holder), so the notes of the error tell why the call counts.
std::unordered_set<location_t> call_stores;

// The places of the findings whose store a body of the unit makes (the borrows of a local
// of live.cpp).
std::unordered_set<location_t> body_stores;

// The places of those findings that no type makes a store, but only the mark on a
// parameter by value, so the error tells that the mark can go.
std::unordered_set<location_t> marked_value_stores;

// The local of the frame that the name of the store of a finding can name too, by the
// place of the finding, so the error names the way out for a correct store into it.
std::unordered_map<location_t, std::string> locals_beside;

// A call that gives an object with an end to a parameter whose mark states a store into static
// storage, with the text of its finding (the statics).
struct StaticCall {
    unsigned callee = 0;  // the DECL_UID of the function
    int index = 0;  // the index of the parameter
    bool is_certain = false;  // the mark tells the same in each instance of the template
    Place place{};
    std::string text;
};
std::vector<StaticCall> static_calls;

// The place of a store through the reference or the pointer value NAME (the stores).  Its
// object is the one outside the frame that NAME names, or null.  A name can name more
// than one object, and one of them outside the frame is enough.  A capture by value is a
// member of the closure object, which outlives the call.  An object behind the depth
// bound of the walk counts as one outside the frame (fail closed).  Complexity: the walk
// of the name.
StorePlace place_behind_name(OriginWalk& places, tree name) {
    std::vector<tree> named;
    places.add_places(name, named, 0);
    StorePlace place{NULL_TREE, name};
    for (tree object : named) {
        bool const is_outer = is_beyond_bound(object) || is_borrowed_target(object) || names_object_of_caller(object)
                           || is_value_capture_proxy(object);
        if (is_outer && place.object == NULL_TREE) {
            place.object = object;
        } else if (!is_outer && place.local == NULL_TREE && VAR_P(object) && DECL_NAME(object) != NULL_TREE
                   && !DECL_ARTIFICIAL(object)) {
            place.local = object;
        }
    }
    return place;
}

// Gives each store of STORES through a name the object outside the frame that the name
// names, and takes a store with no such object out of STORES.  NODES are the nodes of the
// body of FUNCTION.  The walk of the places runs only for a body with such a store.
// Complexity: that walk (record_locals), and the walk of each name.
void name_store_objects(tree function, const std::vector<tree>& nodes, std::vector<Store>& stores) {
    auto const has_no_object = [](const Store& store) { return store.place.object == NULL_TREE; };
    if (std::none_of(stores.begin(), stores.end(), has_no_object)) {
        return;
    }
    OriginWalk places{function, OutsideRuns::read};
    places.reads_reference_parameters_ = true;
    places.reads_object_parameter_ = true;
    places.names_places_ = true;
    places.record_locals(nodes);
    for (Store& store : stores) {
        if (has_no_object(store)) {
            store.place = place_behind_name(places, store.place.name);
        }
    }
    stores.erase(std::remove_if(stores.begin(), stores.end(), has_no_object), stores.end());
}

// Gives the line stored-borrow for each store of STORES whose value has an
// origin that can end before the object of the store (the stores): an origin
// that ends with the frame, and for an object of static or thread storage each
// origin that does not outlive it, such as an object of the caller.  A store
// into the object of a move or a copy takes the borrows of its source
// parameter.  A store through a name of two or more objects of the caller gives
// one line, which names the first one.
void check_stores(OriginWalk& origins, const std::vector<Store>& stores, tree function) {
    for (const Store& store : stores) {
        tree const kept_in = store.place.object;
        std::vector<tree> found;
        if (store.holder_index >= 0) {
            origins.add_store_origins(store.value, store.holder_index, store.holder, found, 0);
        } else if (store.is_construction) {
            origins.add_call_origins(store.value, found, 0);
        } else if (store.is_assignment) {
            origins.add_held_origins(copy_source(store.value), found, 0);
        } else if (store.kept_index >= 0) {
            add_kept_origins(origins, argument_at(store.value, store.kept_index), found);
        } else {
            origins.add_origins(store.value, found, 0);
        }
        bool const is_static_place = store.kept_index >= 0 || (VAR_P(kept_in) && !is_capture_proxy(kept_in));
        for (tree origin : found) {
            bool const is_answered = store.kept_index >= 0 && is_kept_by_mark(origin, function);
            if (origin == NULL_TREE || origin == kept_in || is_answered) {
                continue;
            }
            bool const ends_first =
                origins.ends_with_frame(origin) || (is_static_place && !outlives_static_place(origin, kept_in));
            if (!ends_first) {
                continue;
            }
            location_t location = store.location != UNKNOWN_LOCATION ? store.location : DECL_SOURCE_LOCATION(function);
            Place place = place_of(location, Scope::quarantine);
            if (place.file != nullptr && store.kept_index >= 0) {
                tree const callee = DECL_CLONED_FUNCTION_P(kept_in) ? DECL_CLONED_FUNCTION(kept_in) : kept_in;
                static_calls.push_back(StaticCall{DECL_UID(callee), store.kept_index,
                                                  is_mark_of_each_instance(callee, store.kept_index), place,
                                                  "borrow of " + object_text(origin) + " into " + place_text(kept_in)});
            } else if (place.file != nullptr) {
                add_finding(Kind::stored_borrow, nullptr, place,
                            "borrow of " + object_text(origin) + " into " + place_text(kept_in));
                if (store.place.local != NULL_TREE) {
                    locals_beside.emplace(place.spelling, object_text(store.place.local));
                }
                if (store.holder_index >= 0) {
                    call_stores.insert(place.spelling);
                    std::vector<tree> unmarked;
                    origins.add_store_origins(store.value, store.holder_index, store.holder, unmarked, 0,
                                              OriginWalk::ValueMark::ignore);
                    if (std::find(unmarked.begin(), unmarked.end(), origin) == unmarked.end()) {
                        marked_value_stores.insert(place.spelling);
                    }
                }
            }
            break;
        }
    }
}

// True for a function that no overload set holds: an artificial function, and
// the call operator and the static thunk of a closure.
bool is_closure_function(tree function) {
    tree owner = DECL_CONTEXT(function);
    return DECL_ARTIFICIAL(function) || (owner != NULL_TREE && TYPE_P(owner) && LAMBDA_TYPE_P(owner));
}

// True when the parameter at INDEX of the pattern of the instance FUNCTION is
// a reference to a template parameter that is not const: T& of to(T&), or the
// forwarding T&&.  A temporary that is not const deduces no const lvalue
// reference there, and a const object deduces the const reference of the
// instance.  False for a function that is no instance.
bool is_deduced_lvalue_parameter(tree function, int index) {
    if (DECL_LANG_SPECIFIC(function) == nullptr || !DECL_TEMPLATE_INFO(function)
        || !DECL_TEMPLATE_INSTANTIATION(function)) {
        return false;
    }
    tree pattern = DECL_TEMPLATE_RESULT(most_general_template(DECL_TI_TEMPLATE(function)));
    if (pattern == NULL_TREE || TREE_CODE(pattern) != FUNCTION_DECL) {
        return false;
    }
    tree parameter = FUNCTION_FIRST_USER_PARM(pattern);
    for (int position = 0; parameter != NULL_TREE && position < index; ++position) {
        parameter = DECL_CHAIN(parameter);
    }
    tree type = parameter != NULL_TREE ? TREE_TYPE(parameter) : NULL_TREE;
    return type != NULL_TREE && TREE_CODE(type) == REFERENCE_TYPE && TREE_CODE(TREE_TYPE(type)) == TEMPLATE_TYPE_PARM
        && !TYPE_READONLY(TREE_TYPE(type));
}

// Gives each parameter by a const reference that an origin of a return names
// to the kind missing-mark (the borrowed parameters).  An assignment gives
// back its object by its convention, and an rvalue reference in the result
// forwards the parameter on, as get of an rvalue Record does, so the rule
// reads neither.  A parameter whose type holds a borrow lends the objects of
// its borrows, and an empty class holds nothing to borrow.  A reading that the
// end of the unit runs again notes none, and a wide reading only tells that it
// can note one.  NODES are the nodes of the body (collect_body_node).
void note_borrowed_parameters(tree function, const std::vector<tree>& nodes) {
    tree result = TREE_TYPE(DECL_RESULT(function));
    if (DECL_ASSIGNMENT_OPERATOR_P(function) || is_closure_function(function)
        || (TREE_CODE(result) == REFERENCE_TYPE && TYPE_REF_IS_RVALUE(result))) {
        return;
    }
    OriginWalk origins{function, OutsideRuns::ignore};
    origins.reads_reference_parameters_ = true;
    origins.record_locals(nodes);
    std::vector<tree> found;
    for (tree node : nodes) {
        if (TREE_CODE(node) == RETURN_EXPR && TREE_OPERAND(node, 0) != NULL_TREE) {
            origins.add_origins(TREE_OPERAND(node, 0), found, 0);
        }
    }
    std::vector<std::pair<tree, int>> borrowed;
    int index = 0;
    for (tree parameter = FUNCTION_FIRST_USER_PARM(function); parameter != NULL_TREE;
         parameter = DECL_CHAIN(parameter), ++index) {
        tree type = TREE_TYPE(parameter);
        if (TREE_CODE(type) != REFERENCE_TYPE || TYPE_REF_IS_RVALUE(type) || !TYPE_READONLY(TREE_TYPE(type))) {
            continue;
        }
        tree referred = TREE_TYPE(type);
        bool const is_value = can_hold_no_borrow(referred) && !(CLASS_TYPE_P(referred) && is_empty_class(referred));
        if (is_value && std::find(found.begin(), found.end(), parameter) != found.end()
            && !is_deduced_lvalue_parameter(function, index)) {
            borrowed.emplace_back(parameter, index);
        }
    }
    if (open_answer == OpenAnswer::each) {
        has_wide_parameter = has_wide_parameter || !borrowed.empty();
    } else if (!is_run_again()) {
        for (auto const& [parameter, place] : borrowed) {
            note_borrowed_parameter(function, parameter, place);
        }
    }
}

// The callback of the one walk of a body.  The rule reads a body only through
// the nodes of six codes: a declaration, an initialization, an assignment, a
// call, a call that builds a class in place, and a return.  One walk puts each
// such node in a list, and each reading of the body passes the list: the
// stores, each round of record_locals, the returns and the borrowed parameters.
// No reading sets walk_subtrees, gives back a tree that stops the walk, or
// changes a tree.  And visit_body gives each node one time, in the order of
// cp_walk_tree_without_duplicates.  So each reading sees the nodes that a
// walk of its own gave, in the same order and with the same rule for a node
// that two places share.  Complexity: linear in the nodes of the body.
tree collect_body_node(tree* node, int*, void* data) {
    switch (TREE_CODE(*node)) {
        case DECL_EXPR:
        case INIT_EXPR:
        case MODIFY_EXPR:
        case CALL_EXPR:
        case AGGR_INIT_EXPR:
        case RETURN_EXPR:
            static_cast<std::vector<tree>*>(data)->push_back(*node);
            break;
        default:
            break;
    }
    return NULL_TREE;
}

// The rule on the body of FUNCTION: the stores, the returns and the borrowed
// parameters.  The reading of route.cpp has the width of this reading, so a
// class that a wide reading cannot read names each object.
void read_body(tree function) {
    begin_route_reading(open_answer == OpenAnswer::each ? RouteReading::wide : RouteReading::narrow);
    tree body = DECL_SAVED_TREE(function);
    bool const returns_borrow = can_hold_ending_borrow(TREE_TYPE(DECL_RESULT(function)));
    std::vector<tree> nodes;
    visit_body(body, collect_body_node, &nodes);
    std::vector<Store> stores;
    for (tree node : nodes) {
        collect_store(node, stores);
    }
    name_store_objects(function, nodes, stores);
    // The walk of the stores reads the runs outside, and the walk of the
    // returns does not, so each one records the locals of its own reading.
    if (!stores.empty()) {
        // The walk of the stores gives the objects of the caller too, because
        // a store into an object of static or thread storage outlives them.
        OriginWalk store_origins{function, OutsideRuns::read};
        store_origins.reads_reference_parameters_ = true;
        store_origins.reads_object_parameter_ = true;
        store_origins.record_locals(nodes);
        check_stores(store_origins, stores, function);
    }
    if (!returns_borrow) {
        return;
    }
    OriginWalk origins{function, OutsideRuns::ignore};
    origins.record_locals(nodes);
    ReturnWalk const walk{&origins, function};
    for (tree node : nodes) {
        check_return(walk, node);
    }
    note_borrowed_parameters(function, nodes);
}

// The wide reading of the body of FUNCTION (BodyReader of plugin.h).  Returns
// true when an answer of the open questions can give a borrowed parameter.
bool read_body_wide(tree function) {
    open_answer = OpenAnswer::each;
    has_wide_parameter = false;
    read_body(function);
    open_answer = OpenAnswer::no;
    return has_wide_parameter;
}

void on_pre_genericize(void* gcc_data, void*) {
    tree function = static_cast<tree>(gcc_data);
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL || DECL_SAVED_TREE(function) == NULL_TREE
        || DECL_CLONED_FUNCTION_P(function) || !is_body_read_here(function, UNKNOWN_LOCATION)) {
        return;
    }
    // The constant evaluator refuses a read of an ended object in a consteval
    // function itself, so the rule reads no such function.
    if (DECL_RESULT(function) != NULL_TREE && !DECL_IMMEDIATE_FUNCTION_P(function)) {
        read_or_keep_body(function, BodyReader{&read_body, &read_body_wide, nullptr});
    }
}

// True when TYPE holds a borrow type of the base whose template arguments
// name no StaticStorageBrand (the statics).  Complexity: linear in the
// classes that the type reaches (ReachWalk).
bool holds_unstatic_borrow(tree type) { return kept_reach(type, unstatic_borrow_classes, BorrowReach::unstatic).holds; }

// The callback of cp_walk_tree that finds an address of an object that has no
// static storage in an initializer: a local, a parameter, a temporary or a
// thread_local object (the statics).
tree find_unstatic_address(tree* node, int* walk_subtrees, void*) {
    if (TREE_CODE(*node) != ADDR_EXPR) {
        return NULL_TREE;
    }
    *walk_subtrees = 0;
    tree base = get_base_address(TREE_OPERAND(*node, 0));
    bool const is_static =
        base != NULL_TREE
        && (TREE_CODE(base) == STRING_CST || TREE_CODE(base) == FUNCTION_DECL
            || (VAR_P(base) && (TREE_STATIC(base) || DECL_EXTERNAL(base)) && !DECL_THREAD_LOCAL_P(base)));
    return is_static ? NULL_TREE : *node;
}

// True when TYPE holds a mutable data member whose type holds a borrow type of
// the base (holds_unstatic_borrow): a member of the class, of a base or of a
// member by value, at each depth, also through the element of an array and
// through a type argument that an owner of the base holds.  A store through
// such a member changes a const object (the statics).  VISITED holds each
// class that the walk read, so a class is read one time.  A class that is not
// complete counts as an unread part, so the check waits for the end of the unit.
// The walk at the bound of its stack fails closed.  Complexity: linear in the classes and the
// members that the type reaches, plus the walk of each mutable member.
bool holds_mutable_borrow(tree type, ReadClasses& visited, int depth) {
    while (type != NULL_TREE && TREE_CODE(type) == ARRAY_TYPE) {
        type = TREE_TYPE(type);
    }
    if (type == NULL_TREE || type == error_mark_node || !CLASS_TYPE_P(type)) {
        return false;
    }
    if (depth > kTypeDepth) {
        return true;
    }
    type = TYPE_MAIN_VARIANT(type);
    if (!COMPLETE_TYPE_P(type)) {
        ++unread_parts;
        return false;
    }
    if (!visited.insert(type).second) {
        return false;
    }
    bool is_held = false;
    visit_owned_arguments(type, held_owner_arguments(type), [&](tree argument) {
        is_held = is_held || holds_mutable_borrow(argument, visited, depth + 1);
    });
    visit_bases_and_members(type, [&](tree held, bool is_mutable) {
        is_held =
            is_held || (is_mutable ? holds_unstatic_borrow(held) : holds_mutable_borrow(held, visited, depth + 1));
    });
    return is_held;
}

// True when DECL is const, its constant initializer holds only addresses of
// objects of static storage, or no address, and no mutable data member of its
// type holds a borrow (the statics).
bool has_static_constant_initializer(tree decl) {
    tree initial = DECL_INITIAL(decl);
    bool const is_const = TREE_READONLY(decl) || CP_TYPE_CONST_P(TREE_TYPE(decl));
    if (!is_const || initial == NULL_TREE || initial == error_mark_node
        || !(TREE_CONSTANT(initial) || DECL_INITIALIZED_BY_CONSTANT_EXPRESSION_P(decl))) {
        return false;
    }
    if (cp_walk_tree_without_duplicates(&initial, find_unstatic_address, nullptr) != NULL_TREE) {
        return false;
    }
    ReadClasses visited;
    return !holds_mutable_borrow(TREE_TYPE(decl), visited, 0);
}

}  // namespace

void note_body_store(location_t location) { body_stores.insert(location); }

bool holds_borrow(tree type) { return can_hold_borrow(type); }

// The memory keeps the answer of a walk that read each class that TYPE reaches.  A class that is
// complete only later can hold a borrow, so its walk runs again, and the body that asks waits for
// the end of the unit (unread_parts).
bool keeps_borrow_behind_const(tree type) {
    static std::unordered_map<unsigned, bool> answers;
    if (type == NULL_TREE || !TYPE_P(type)) {
        return false;
    }
    type = TYPE_MAIN_VARIANT(type);
    auto const found = answers.find(TYPE_UID(type));
    if (found != answers.end()) {
        return found->second;
    }
    unsigned const unread = unread_parts;
    ReadClasses visited;
    bool const is_kept = holds_mutable_borrow(type, visited, 0);
    if (unread_parts == unread) {
        answers.emplace(TYPE_UID(type), is_kept);
    }
    return is_kept;
}

bool names_process_objects(tree type) {
    return names_static_storage(type) || (is_borrow_class(type) && names_static_brand(type));
}

// The body answers where the unit has it, and the mark answers only for a callee with no body.
void judge_static_calls() {
    for (const StaticCall& call : static_calls) {
        bool const has_body = has_body_in_unit(call.callee);
        if (has_body ? keeps_in_static(call.callee, call.index) : call.is_certain) {
            add_finding(Kind::stored_borrow, nullptr, call.place, std::string(call.text));
        }
    }
    static_calls.clear();
}

// A consteval function keeps nothing in the static storage of the program.  Complexity: linear in the parameters.
bool mark_states_static_store(tree function, int index) {
    bool const gives_borrow = !is_marked_parameter_at(function, index) || DECL_CONSTRUCTOR_P(function)
                           || DECL_IMMEDIATE_FUNCTION_P(function) || can_hold_borrow(TREE_TYPE(TREE_TYPE(function)));
    if (gives_borrow) {
        return false;
    }
    bool has_holder = false;
    int position = 0;
    for (tree parameter = DECL_ARGUMENTS(function); !has_holder && parameter != NULL_TREE;
         parameter = DECL_CHAIN(parameter), ++position) {
        if (position == index) {
            continue;
        }
        // An object that holds a pointer to a place for writing leads to a holder, also when the object is const.
        // A parameter by value can be a hidden reference in a lowered body, and it stays an object of the call.
        tree const type = TREE_TYPE(parameter);
        bool const is_address = POINTER_TYPE_P(type) && !DECL_BY_REFERENCE(parameter);
        tree const object = TYPE_MAIN_VARIANT(POINTER_TYPE_P(type) ? TREE_TYPE(type) : type);
        bool const is_writable = is_address && !TYPE_READONLY(TREE_TYPE(type)) && can_hold_borrow(object);
        ReadClasses visited;
        ReadClasses followed;
        has_holder =
            is_writable || holds_mutable_borrow(object, visited, 0) || gives_writable_place(object, followed, 0);
    }
    return !has_holder;
}

// The result or a different parameter that depends on a template argument can keep the borrow in one of the instances.
// Complexity: linear in the parameters of the template.
bool is_mark_of_each_instance(tree function, int index) {
    if (DECL_LANG_SPECIFIC(function) == nullptr || DECL_TEMPLATE_INFO(function) == NULL_TREE) {
        return true;
    }
    tree const general = most_general_template(DECL_TI_TEMPLATE(function));
    tree const pattern =
        general != NULL_TREE && TREE_CODE(general) == TEMPLATE_DECL ? DECL_TEMPLATE_RESULT(general) : NULL_TREE;
    if (pattern == NULL_TREE || TREE_CODE(pattern) != FUNCTION_DECL) {
        return false;
    }
    bool is_same = uses_template_parms(TREE_TYPE(TREE_TYPE(pattern))) == 0;
    int position = 0;
    for (tree parameter = DECL_ARGUMENTS(pattern); is_same && parameter != NULL_TREE;
         parameter = DECL_CHAIN(parameter), ++position) {
        // A pack stands for many parameters.
        is_same = !DECL_PACK_P(parameter) && (position == index || uses_template_parms(TREE_TYPE(parameter)) == 0);
    }
    return is_same;
}

bool gives_place_for_writing(tree type) {
    ReadClasses visited;
    return gives_writable_place(type, visited, 0);
}

// A type argument that is incomplete at the first question counts as one with no mutable
// member (fail open).
bool can_change_behind_const(tree type) {
    static std::unordered_map<unsigned, bool> known;
    type = TYPE_MAIN_VARIANT(type);
    if (!CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type)) {
        return false;
    }
    auto const [found, is_new] = known.try_emplace(TYPE_UID(type), false);
    if (is_new) {
        ReadClasses visited;
        found->second = holds_mutable_member(type, visited, 0);
    }
    return found->second;
}

OwnedPositions held_owner_arguments(tree type) {
    type = TYPE_MAIN_VARIANT(type);
    if (!CLASS_TYPE_P(type)) {
        return OwnedPositions{};
    }
    if (is_base_storage_owner(type)) {
        return OwnedPositions{true, false, 0};
    }
    // The rule trusts by_arguments{} only in a class of the base, because the
    // owner gives no member to the walk.
    if (is_of_base_namespace(type)) {
        OwnedPositions const owned = owned_positions(type);
        if (owned.is_stated) {
            return owned;
        }
    }
    if (carries_mark(type, escape_names.payload_cell)) {
        return OwnedPositions::first();
    }
    return is_owner_core_class(type) ? OwnedPositions::each() : OwnedPositions{};
}

bool is_borrow_class(tree type) {
    type = TYPE_MAIN_VARIANT(type);
    return CLASS_TYPE_P(type)
        && (carries_mark(type, escape_names.refers) || carries_mark(type, escape_names.refers_unique)
            || carries_mark(type, escape_names.refers_deep));
}

bool is_unique_borrow_class(tree type) {
    type = TYPE_MAIN_VARIANT(type);
    return CLASS_TYPE_P(type) && carries_mark(type, escape_names.refers_unique);
}

bool is_number_owner_class(tree type) {
    type = type != NULL_TREE && TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
    return type != NULL_TREE && CLASS_TYPE_P(type) && carries_mark(type, escape_names.owns_by_number);
}

bool is_number_borrow_class(tree type) {
    type = type != NULL_TREE && TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
    return type != NULL_TREE && CLASS_TYPE_P(type) && carries_mark(type, escape_names.refers_by_number);
}

// The rule trusts refers_static{} only in a class of the base, as the store walk
// of foundation/core/CaptureStore.h does: check_refers_static_statement of
// foundation/Transfer.h checks each constructor and each part of such a class.
bool names_static_storage(tree type) {
    type = type != NULL_TREE && TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
    return type != NULL_TREE && CLASS_TYPE_P(type) && carries_mark(type, escape_names.refers_static)
        && is_of_base_namespace(type);
}

bool is_storage_owner(tree type) { return is_base_storage_owner(type); }

bool is_block_keeper(tree type) { return is_base_storage_owner(type) || is_base_block_keeper(type); }

bool is_outside_owner(tree type) { return outside_run_core(type) != NULL_TREE; }

bool holds_write_right(tree type) {
    return type != NULL_TREE && CLASS_TYPE_P(type) && is_outside_owner(type) && is_linear_class(type);
}

void set_wide_borrows(bool is_wide) { open_answer = is_wide ? OpenAnswer::each : OpenAnswer::no; }

void check_static_borrow(tree decl, const std::string& entity) {
    if (!holds_unstatic_borrow(TREE_TYPE(decl)) || has_static_constant_initializer(decl)) {
        return;
    }
    Place place = place_of(DECL_SOURCE_LOCATION(decl), Scope::quarantine);
    if (place.file != nullptr) {
        add_finding(Kind::static_borrow, nullptr, place, entity);
    }
}

void report_view_escape(const Finding& finding) {
    if (finding.kind == Kind::stale_borrow) {
        report_stale_borrow(finding);
        return;
    }
    if (finding.kind == Kind::two_names) {
        report_two_names(finding);
        return;
    }
    if (finding.kind == Kind::sibling_borrow) {
        report_sibling_borrow(finding);
        return;
    }
    if (finding.kind == Kind::moved_use) {
        report_moved_use(finding);
        return;
    }
    if (finding.kind == Kind::hidden_move) {
        report_hidden_move(finding);
        return;
    }
    if (finding.kind == Kind::number_borrow) {
        error_at(finding.spelling, "this borrow class names no object by a pointer: %s", finding.entity.c_str());
        inform(finding.spelling, "the rule view-escape follows a borrow to the objects that it names, so no end of "
                                 "an owner can reach a loan of this class");
        inform(finding.spelling,
               "a class that refers to a resource of the kernel by its number states "
               "%<::foundation::transfer::refers_by_number{}%>, and its first type argument names the resource");
        return;
    }
    if (finding.kind == Kind::static_borrow) {
        error_at(finding.spelling,
                 "an object of static or thread storage duration holds a borrow that names no object of static "
                 "storage: %s",
                 finding.entity.c_str());
        inform(finding.spelling, "a View, a Ref and a run own nothing, and the object lives past each frame, so its "
                                 "borrow can name an object that ended, whatever its brand");
        inform(finding.spelling,
               "keep the borrow in an object of automatic storage, take a Ref of a static object through "
               "%<ref_of_static%>, or make the object const with a constant initializer of static objects");
        return;
    }
    if (finding.kind == Kind::stored_borrow) {
        error_at(finding.spelling,
                 "this function stores a %s, and the borrowed object can end before the object that keeps the "
                 "borrow",
                 finding.entity.c_str());
        // The entity names the place of the store by place_text.
        if (finding.entity.find(" into the static ") != std::string::npos
            || finding.entity.find(" into the thread_local ") != std::string::npos) {
            inform(finding.spelling,
                   "an object of static or thread storage lives past each call, so a later read of the store reads "
                   "an object of an earlier caller or of a frame that ended");
            inform(finding.spelling, "keep the borrow in an object of automatic storage, or borrow an object of "
                                     "static storage, such as through %<ref_of_static%>");
        } else {
            inform(finding.spelling, "a View, a Ref and an address own nothing, so a later read of the store reads "
                                     "the dead stack frame of the call");
            inform(finding.spelling, "store a value that owns its storage, or a borrow of an object that outlives the "
                                     "store, such as an object of the caller behind a parameter that "
                                     "%<CRUCIBLE_LIFETIMEBOUND%> marks");
            auto const beside = locals_beside.find(finding.spelling);
            if (beside != locals_beside.end()) {
                inform(finding.spelling,
                       "the name of this store can also name %s.  When the store goes into that object, write it "
                       "through the name of the object itself, or keep the pointer to it in a local object that "
                       "holds no pointer to an object of the caller",
                       beside->second.c_str());
            }
            if (call_stores.count(finding.spelling) == 0 && body_stores.count(finding.spelling) != 0) {
                inform(finding.spelling, "a body that this call reaches keeps the borrow in that object");
            }
            if (call_stores.count(finding.spelling) != 0) {
                inform(
                    finding.spelling,
                    "the call counts as a store, because the object can keep a value of this type, in a member or in "
                    "a list that it holds, or because %<CRUCIBLE_LIFETIMEBOUND%> marks the parameter.  When the "
                    "callee keeps nothing, declare the member function const, or take the object by a reference to "
                    "const");
            }
            if (marked_value_stores.count(finding.spelling) != 0) {
                inform(finding.spelling,
                       "only the mark on a parameter by value makes this call a store.  When only the "
                       "result borrows the value, take the mark off: the types tell that borrow");
            }
        }
        inform(finding.spelling, "a test of this refusal is a fixture that must not compile");
        inform(finding.spelling, "a run-time test of a stored borrow takes a route that the plugin does not see by "
                                 "design, such as a number word");
        return;
    }
    error_at(finding.spelling, "this function gives back a %s, and that object ends with the frame of the function",
             finding.entity.c_str());
    inform(finding.spelling,
           "a View, a Ref and an address own nothing, so a read of the result reads the dead stack frame of the call");
    inform(finding.spelling,
           "return a value that owns its storage, or take the object by a reference that %<CRUCIBLE_LIFETIMEBOUND%> "
           "marks and give back a borrow of it");
    inform(finding.spelling, "a test of this refusal is a fixture that must not compile");
    inform(finding.spelling, "a run-time test of a returned borrow takes a route that the plugin does not see by "
                             "design, such as a number word");
}

void register_view_escape(const char* plugin_name) {
    escape_names.transfer = get_identifier("transfer");
    escape_names.refers = get_identifier("refers");
    escape_names.refers_unique = get_identifier("refers_unique");
    escape_names.refers_deep = get_identifier("refers_deep");
    escape_names.owns_by_number = get_identifier("owns_by_number");
    escape_names.refers_by_number = get_identifier("refers_by_number");
    escape_names.refers_static = get_identifier("refers_static");
    escape_names.payload_cell = get_identifier("payload_cell");
    escape_names.foundation = get_identifier("foundation");
    escape_names.fixy = get_identifier("fixy");
    escape_names.std_name = get_identifier("std");
    register_callback(plugin_name, PLUGIN_PRE_GENERICIZE, on_pre_genericize, nullptr);
}

}  // namespace crucible_plugin

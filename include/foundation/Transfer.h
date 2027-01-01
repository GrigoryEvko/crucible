#pragma once

// The transfer of a value between threads, derived from the structure of its
// type, as Rust derives its auto traits Send and Sync.
//
// Three properties
//     Sendable<T>      a value of T can move to another thread, and that
//                      thread can use it there.
//     Shareable<T>     two threads can read one object of T through a
//                      reference to const at the same time.
//     Synchronized<T>  two threads can write one object of T through a
//                      reference that is not const at the same time (the
//                      shared write).  C++ needs this third property where
//                      Rust needs two, because a T& of C++ is both the &mut T
//                      and the &T with interior mutability of Rust.
//     SendableBeside<T>
//                      a value of T can move to a thread that runs while its
//                      sender runs on, as the body of run_beside of
//                      fixy/os/ThreadTasks.h does.  The sender can still
//                      write each object that the value refers to, so each
//                      such object is Synchronized (the value beside its
//                      sender).
//     SendableOwned<T> a value of T holds no borrow of an object that ends, so
//                      it can move to a thread that uses it after its sender
//                      ends, as a value of a channel does (the value that
//                      outlives its sender).
//
// Rules
//     The walk asks one property of one type, and the first rule that applies
//     gives the answer.  A type that the walk meets again during the walk
//     counts as holding the property, so a type that reaches itself through a
//     Box ends the walk, as the auto traits of Rust do.
//
//     1. A reference to const T holds each property when T is Shareable.  A
//        reference to T that is not const holds each property when two
//        threads can write an object of T at the same time (the shared
//        write): the thread that gives the reference can still write the
//        object, and no type tells that only one of the two threads writes.
//        The target of a class that states refers{}, refers_unique{} or
//        refers_deep{} is the type that the statement names, or else the
//        first type argument (borrow_target_of).  A class that states
//        refers{}, such as a Ref, is a reference to its target, and this rule
//        applies to it.  A class that states refers_unique{}, such as a
//        ViewMut, is the one writer of the object of its target.  It is
//        Sendable when that type is Sendable.  It is Shareable only when two
//        threads can write that type, because a reference to const of it can
//        still write the object.  A class that states refers_deep{}, such as a
//        Link, refers to the object of its target as a reference does.  A
//        const object of the class gives only const access to the object.  It
//        is Shareable
//        when the target is Shareable.  A copy of an object that is not const
//        refers to the same object, so for each other property the class is a
//        reference to the object.  A class that states refers_deep{} and
//        copies from a const object holds no property, because the copy would
//        write the object, unless its statement names a const target.  Then
//        the copy gives only const access too, and the class is a reference
//        to const of the object, as a class that states refers{} is.  The
//        first type argument gives no copy from a const object, because a
//        class can take a const argument that is not its target.
//     2. A scalar, an enumeration, nullptr_t, a pointer to a function and a
//        pointer to a member hold each property.  A pointer to a function
//        names code, which no thread writes.
//     3. A pointer to an object holds no property.  The walk cannot see who
//        else holds the object.  A type that no rule names, such as a vector
//        type, holds no property either.
//     4. An array holds a property when its element holds it.
//     5. A class or a union that states a property holds it or not as it
//        states (the annotations).  A class that states thread_bound{} is not
//        Sendable, and a statement of sendable{} cannot move it: the check of
//        the statement stops the build when a part of the class reaches a
//        class that states thread_bound{}.
//     6. A class of the base that states by_arguments holds a property when
//        each type argument that it owns holds it, and the walk reads no
//        member of it.  The class owns an object of each such argument, so an
//        argument that is only declared holds only what its statement gives
//        (the opaque types), as the payload of a cell does.  The class holds
//        no value of its other type arguments, such as the authority of a
//        BoxWord, so the walk asks nothing of them.  The walk trusts the mark
//        only in a class of the base (is_class_of_the_base_ of
//        foundation/reflect/Members.h).  A class outside the base gets no
//        property from it, and rule 8 reads its members.
//     7. A class that holds state that the walk cannot read holds no property.
//        A lambda with captures has this shape on a compiler that shows no
//        field of a capture.  On a compiler that shows the fields, the
//        captures of a lambda are its members, and rule 8 reads them.
//     8. Each other class or union holds a property when each base and each
//        non-static data member holds it, and, for a specialization, when each
//        type argument holds it.  The arguments count because a class can
//        keep a value of an argument in bytes, as an Option does.  Such a
//        class cannot keep a value of a class that is only declared, so an
//        argument that is only declared holds each property: a tag type is
//        the usual case.  A member declared mutable makes the class not
//        Shareable, unless two threads can write the member at the same time,
//        because a read through a reference to const can write it.
//     9. The base class of a class family with a tag holds a property when each
//        member class of the family holds it too (foundation/core/ClassFamily.h).
//        A borrow of the base can name an object of each member class, and the
//        doors of the family give that object back.  The rule adds to the
//        others, also to a statement of the base.  The base subobject of a
//        member class is no such place, because the class of its object is
//        known.
//
// Shared write
//     T is Synchronized when T is a class that states synchronized{}, a cell
//     of a payload that is Sendable, such as the Atomic of the base, an array
//     of such a type, or a class whose each base and each member is
//     Synchronized or is const and Shareable.  For the base class of a class
//     family, each member class is Synchronized too (rule 9).  A statement of shareable{}
//     gives no shared write: the walk reads the parts of such a class as it
//     reads the parts of each other class.  A class that states
//     thread_bound{} is not Synchronized.  No write reaches a const member, so
//     a read is all it must allow.  A member that is a reference makes the
//     class not Synchronized.  A scalar is not Synchronized: two plain writes
//     of one scalar race.  An atomic of the standard library is not either:
//     the base quarantines it, and its Atomic takes its place.
//
// Value beside its sender
//     SendableBeside is Sendable with a stricter rule 1.  A reference, a class
//     that states refers{} and a class that states refers_unique{} hold it
//     only when two threads can write their target (the shared write), also
//     for a target that is const.  Each other rule is the rule of Sendable,
//     and sendable{}, not_sendable{} and thread_bound{} state it as they state
//     Sendable.  So a View of const int is Sendable, but it is not
//     SendableBeside: the sender can write the ints while the other thread
//     reads them, and no type tells that it does not.
//
//     A target that two threads can write can hold a borrow of a plain object
//     itself, such as an Atomic of an Option of a Ref.  The other thread takes
//     the borrow out of the target and reads the plain object while the sender
//     writes it.  So the target of a SendableBeside value is
//     SynchronizedBeside: it is Synchronized, each payload of a cell in it is
//     SendableBeside, and so is each const member.  A class that states
//     synchronized{} answers for the values that its own doors give.
//
// Value that outlives its sender
//     SendableOwned is Sendable with a rule 1 that refuses each borrow of an object
//     that can end.  A reference, and a class that states refers{}, refers_unique{} or
//     refers_deep{}, name an object that can end before the value does, so
//     they do not hold it.  Each other rule is the rule of Sendable, and
//     sendable{}, not_sendable{} and thread_bound{} state it as they state
//     Sendable.  So an owner, such as a Box, holds it when the object that it
//     owns holds it.  A channel asks it of its values: a producer can push a
//     value and end before a consumer on another thread pops the value.  Rust
//     asks Send and 'static of such a value for the same reason.
//
// Object of the process
//     One borrow has a rule 1 of its own for the two stricter properties: a Ref
//     with the brand of static storage, which only ref_of_static of
//     foundation/core/Ref.h gives.  Its object is in place for the whole process,
//     so it ends before no value.  The life of the object does not tell who
//     writes it, so one of these two conditions holds too:
//       - the target is const.  Such a Ref does not widen from a Ref with no
//         const, so the object itself is const and no thread writes it.  The
//         target is Shareable, and it holds the property of the goal itself, so
//         a View inside of it refuses, as in a value.
//       - two threads can write the target (the shared write), and each value in
//         a cell of it holds the property of the goal.
//     A View and a Ref with each other brand keep the rules above.
//
// Annotations
//     A class states a property that its fields hide with one annotation, the
//     named door that a search finds:
//
//         class [[= ::foundation::transfer::by_arguments{}]] Box { ... };
//
//     sendable{} and not_sendable{} state Sendable.  The walk checks a
//     statement of sendable{} each time that it reads it for a move: no base,
//     no member, no target of a reference or a pointer and no type argument
//     that a mark names as an object (an owned position, the payload of a
//     cell, the target of a borrow) reaches a class that states
//     thread_bound{}, at each depth, with no statement of a part honored.  A part that does stops the build, and the
//     diagnostic names the class and the bound class.  Limit: the walk follows one
//     pointer, so it does not see what a pointer to a pointer or an array of
//     pointers names (first_reached_class).  shareable{} and
//     not_shareable{} state Shareable: two threads read an object of the
//     class through a reference to const at the same time.  shareable{} does
//     not state a write.  synchronized{} states that two threads can write an
//     object of the class at the same time, and thus that two threads can read
//     it.  The walk checks the statement each time that it reads it: two
//     threads can write each base, and each data member that is not private is
//     no reference, and two threads can write it at the same time, or it is
//     const and Shareable.  A part that fails stops the build, and the
//     diagnostic names the class and the part.  A private member is state
//     that the code of the class orders, as the comment beside the statement
//     tells, and the check reads the doors of the class that write it (the
//     doors of a synchronized class).
//     by_arguments{} states that the class owns an object of each type
//     argument, behind its pointers, as a Box does, or in its own bytes with
//     no member of the type of the object.  by_arguments<0>{} names
//     the positions of the type arguments that the class owns, and its other
//     type arguments name no object that it holds, as the authority of a
//     BoxWord does.  A position is the index of an argument in the list of
//     the type and value arguments, where each argument of a pack counts as
//     one, and a template argument that is a template counts as none.  The
//     plugin counts the positions the same way.  A position that names no
//     type argument stops the build, and so do two statements on one class.
//     refers{} states that the class
//     refers to the object of its target, as a reference does.
//     refers_unique{} states that the class refers to that object as its one
//     writer, as a ViewMut does.  refers_deep{} states that the class refers
//     to that object, and that a const object of the class gives only const
//     access to it and does not copy, as a Link does.  A statement names the
//     target T as refers{^^T}, refers_unique{^^T} or refers_deep{^^T}.  A
//     statement that names no target takes the first type argument.  A const
//     object of a class whose statement of refers_deep names a const target
//     can copy, as a Link of a const target does.  Two statements of a borrow
//     on one class, and a named target that is no type, stop the build.
//     refers_static{} states that each pointer that the class holds as its
//     own data member names an object of static storage, as the pointer of a
//     StaticText does.  No frame holds such an object, so the pointer is no
//     borrow of a frame.  The walks of this header do not read the mark:
//     sendable{} and the other statements give the properties of such a
//     class.  The store check of foundation/core/CaptureStore.h reads such a
//     pointer as no borrow slot.  It reads the mark only on a class of the
//     base, and the read checks each constructor of the class (the
//     constructors of static storage).
//     thread_bound{} states that the class belongs to one owner thread: a
//     value does not move to another thread, and no other thread writes it.
//     The class then is not Sendable and two threads cannot write it, but it
//     is Shareable when its parts are, because a read through a reference to
//     const can be safe on each thread, as the read of a timing sink is.
//     payload_cell{} states that the class is a cell that hands values of its
//     first type argument from one thread to another, as the Atomic of the
//     base does.  Each step of the cell is atomic, but a value that one thread
//     stores, another thread loads.  So the class holds each property, the
//     shared write included, exactly when that argument is Sendable
//     (SendableBeside for SendableBeside).  A cell of a reference to an
//     object of one owner thread thus moves no such object.  Each statement is
//     a claim that the code of the class makes true, and the comment beside
//     it gives the reason.
//     owns_by_number{} states that the class owns a resource of the kernel by
//     its number, as a Handle owns a descriptor, and that its first type
//     argument names that resource.  refers_by_number{} states that the class
//     refers to such a resource by its number, as a HandleRef does.  No
//     pointer names the resource, so the quarantine plugin reads the two
//     marks: the end of the owner, or a call of a door of the owner that takes
//     it by an rvalue reference, ends each borrow of its number.  The walks of
//     this header follow no number.  A borrow class that holds no pointer and
//     no reference must state refers_by_number{} with its resource, and the
//     check of the numbers of foundation/core/TypeParts.h stops the build at
//     each other such class that a walk reads.
//
// Doors of a synchronized class
//     The check of a statement of synchronized{} also reads the member
//     functions of the class.  A class whose private parts are each
//     Synchronized, or const and Shareable, writes only cells that two
//     threads can write, so each door of it is safe.  When a private part is
//     plain, which is a reference or a part that two threads cannot write,
//     each door of the class is one of these, or the build stops:
//       - const.  A const door writes only mutable parts, and a mutable part
//         that two threads cannot write stops the build;
//       - a door that takes a proof of the class (the proof of a door);
//       - a claim door.  Its result is a proof of the class, an Option or a
//         Result of one, or an Option or a Result of a handle class whose own
//         member is a proof of the class.  A claim door makes its token with
//         one atomic step, such as the lend or the upgrade of a pool, and its
//         comment states the invariant that protects its plain writes: the
//         writes after the step happen only on the thread that won it, until
//         that thread gives the token back.  The claim doors of the base are
//         try_withdraw_producer_root(nondet) and claim_producer_root_at_rest
//         of a pooled PermissionedChannel, producer(nondet) of a merge,
//         claim_drain of a wire PermissionedChannel, and
//         try_withdraw_reader_root(ctx) and reader(ctx) of SwmrSession.
//     A door is a public or protected member function or member function
//     template that is not a constructor, not a destructor and not deleted.
//     A static one is a door when it takes the class through a reference
//     that is not const.  GCC 16 gives no parameters of a member function template,
//     so the check reads the specialization of each template for a probe
//     body, a class whose call takes each argument list, or else for a probe
//     context (the probe of a context door).  A template with no such
//     specialization stops the build, so the check fails closed.  A
//     friend and a free function are no member, and the check does not read
//     them: GCC 16 gives no friend of a class to reflection.  members_of of a
//     class lists no friend, and members_of of a namespace lists a friend only
//     when the namespace declares it too, with no query that tells a friend
//     apart.  So the kind synchronized-friend of the rule proof-routes of the
//     quarantine plugin refuses each friend function of a class that states
//     synchronized{}, and each friend class that can reach the class.  The
//     check reads the nested classes (the nested classes).
//
// Proof of a door
//     A parameter is a proof of the class when its bare type is a token and
//     the token is tied to the class.  A token is a class that carries the
//     annotation authority{} of foundation/Linear.h and does not copy, such as
//     a Permission, a SoleWriter and an ExclusiveLease, or a class that states
//     thread_bound{}, such as the claim of a producer.  A reference to const
//     of a token counts only when the token is not Shareable, so no two
//     threads read one token, and a share counts never (the share).  The token
//     is tied to the class when it is the class or a member class of it, or
//     when one of its type arguments is the class, a member class of it, or a
//     type that a member alias of the class names.  So a token of an unrelated class, or
//     of a tag that the class does not declare as its own, proves nothing
//     about the class.  A LoanKey carries no authority, so it never counts,
//     and neither does a QuiescenceProof, which each thread can make.  A
//     token counts only when no other thread can build one (the build of a
//     token).  The check reads the tie first and the build second, so a door
//     whose one tied token is open stops the build with its own message.
//
// Build of a token
//     A token proves that one thread holds it only when no thread can build a
//     second one from nothing.  So a token counts only when its class is
//     closed: no code outside its friends and its own members builds an
//     object of it.  The token then comes from a mint of its owner, such as a
//     root, a claim door or the split of a permission.  A class is closed
//     when it is not an aggregate, has no public constructor template, and
//     each of its public constructors other than a copy and a move
//     constructor takes a gating parameter.  A gating parameter has no
//     default argument, and its class is closed.  When it is an lvalue
//     reference, its class is also a token, or a key: a class whose public
//     constructors are only a copy and a move constructor.  So the key of a
//     Permission or of a SoleWriter gates the constructor that takes it, and
//     a reference to a channel, which each thread can hold, gates nothing.
//     An aggregate is closed when one part with no default member initializer
//     is closed.  GCC 16 shows no inherited constructor, so a public
//     constructor of a base that no parameter gates, other than a default
//     constructor, makes the class open.  A token that copies counts only
//     when it is not Shareable, so no other thread copies it out of a
//     reference to const.  A walk deeper than closed_walk_depth levels counts
//     the class as open.
//
// Nested classes
//     A nested class of a class that states synchronized{}, such as the
//     handle of a channel, can write the plain parts of the class, so the
//     check reads its doors too, at each depth.  A door of a nested class is
//     each public or protected member function or member function template
//     that is no destructor and not deleted, and each such constructor other
//     than a copy and a move constructor.  The door can write the class when
//     the nested class can write it, through a base, a member or the first
//     type argument of a class that refers to an object, or when a parameter
//     of the door can write it.  A reach through a reference or a pointer to
//     const writes no byte of that object.  The nested class also writes the
//     class when it holds a borrow that is not const, through a reference, a
//     pointer or a class that refers to an object, of a part that two threads
//     cannot write.  Such a borrow can name a plain private part of the class,
//     and no type tells which object it names.  An array hides neither one: the
//     check reads its elements (OwnerWriter and PlainBorrow).  A const hides
//     neither one: a const pointer, a const Ref and a pointer in a const object
//     still write what they name, so only the const of the target counts.  The
//     const of an object does not hold for its mutable members.  A class that
//     is only declared counts as a writer, also a const one, because the check
//     cannot read its members, and so does the target of a member of the type
//     void const*.  So the header of the nested class includes the
//     definition of each class that it borrows.  A value in a cell that
//     states handoff_cell{} belongs to the cell on its way between two sides,
//     so the pointer of an owner in it, such as a BoxCell, names the block of
//     that owner.  Such a door holds the rule when the nested class is a proof
//     holder, when it takes a proof of the class, or when it gives
//     the token of a claim door.  A const door gets no exemption, because a
//     pointer, a Ref or a binding of the nested class still writes the class.
//     A nested class is a proof holder when it is itself a proof of the class,
//     as the claim of a drain is, or when it holds one by value as its own
//     member.  A member counts exactly when a door parameter of the same type
//     would count, and a reference member counts never.  A nested class
//     template counts through one instance: its specialization for the probe
//     brand, an empty class, or else for the probe body or a probe context.
//     A template with no such instance stops the build, so the check fails
//     closed.  A base class of a nested class that reaches the class only
//     through a downcast, such as the base of the pops of a consumer handle,
//     is not read.
//
//     Three member templates are unreadable, so each one stops the build:
//       - a template with a pack before a defaulted brand.  substitute takes
//         explicit arguments only, and a pack that is not last takes no
//         default of the parameter after it;
//       - a template whose constraint names a form of its class, which is
//         false on each other form, such as requires(Form == wire) of a
//         channel of the form merge;
//       - a deleted template.  GCC 16 gives no is_deleted of a template, and
//         can_substitute gives no specialization of a deleted one, so a
//         deleted twin cannot stand on a class whose doors the check reads.
//
// Constructors of static storage
//     A class that states refers_static{} holds only pointers that a constant
//     expression made, when each of its parts passes, by induction on the
//     types.  Each data member is private and not mutable, and the class has
//     no base, so no caller writes a pointer of it.  Each constructor, and
//     each member function that can write the class (one that is static or
//     not const, other than a copy or a move assignment), passes one of these:
//       - it is consteval, a copy or a move constructor of the class, or
//         deleted.  A deleted template is consteval too, because GCC 16 gives
//         no is_deleted of a template;
//       - each of its parameters is a class whose own parts pass this rule,
//         as the Site of a StaticText is;
//       - it takes a key tied to the class: a closed class that no public
//         default constructor builds, such as atomic_word_key<StaticText>,
//         which only the cell of the class makes.
//     An aggregate, and a class with a default constructor that it does not
//     declare, fail.  The check proves the types only.  The body of each door
//     copies pointers only from its typed inputs, and the friends of the class
//     write no pointer of it, which is a stated trust of the base.  GCC 16
//     gives no query for consteval, so the check reads the word consteval in
//     the text of display_string_of.  A change of that text makes the check
//     refuse StaticText, so the check fails closed, and the check file of this
//     header pins the text.  The read of the mark in
//     foundation/core/TypeParts.h runs the check, and a part that fails stops
//     the build with the class and the part in the message.
//
// Share
//     Many holders hold a share of one pool at one time, so a share proves no
//     one writer.  A token that states shares{}, such as the guard of a share
//     of foundation/permissions/SharedPermission.h, is no proof of a door: as
//     a parameter of a door, and as a member of a nested class, it counts as
//     no proof.  A door whose class reaches the plain parts of the owner thus
//     takes another proof, and a class whose holders write the owner at the
//     same time, such as the producers of a merge channel, writes only parts
//     that two threads can write.  The result of a claim door keeps a share:
//     the door makes the share with one atomic step, and the share proves the
//     claim of that step.
//
// Opaque types
//     A class that is only declared, such as a handle whose definition is out
//     of view, holds no property, because the walk cannot read it.  The same
//     holds for such a class as the argument of an owner, such as the Box of
//     a pimpl class.  The header that declares such a class states its facts
//     beside the declaration, in a registry, as fixy/session/Registry.h does
//     for the combinators of a protocol.  An annotation cannot do it, because
//     a declaration that is not a definition keeps no annotation that the
//     walk can read.
//
//         namespace my_layer {
//         struct Handle;
//         namespace transfer_facts {
//         // No thread writes a handle after its build.
//         inline constexpr ::foundation::transfer::opaque_facts handle{
//             .type = ^^Handle, .is_sendable = true, .is_shareable = true};
//         inline constexpr ::foundation::transfer::opaque_seal seal{.count = 1};
//         }
//         }
//
//     The registry is the namespace transfer_facts in the namespace of the
//     class.  Each variable of type opaque_facts in it is one statement, and
//     its one variable of type opaque_seal counts the statements.  The comment
//     beside a statement gives its reason, as for an annotation.  A registry
//     with no seal, with two seals, or with a count that differs from its seal
//     stops the build at its first read, and so does a class with two
//     statements.  So each translation unit reads the same statements.
//
//     The walk reads a statement only while the class is only declared.  The
//     file that defines the class must check that its definition holds each
//     property that the statement gives, beside the definition:
//
//         static_assert(::foundation::transfer::holds_its_statement(^^Handle));
//
// Place of the parts
//     foundation/TransferMarks.h defines the annotations, the statements of a
//     registry, the readers of both, the test of a closed class (the build of a
//     token) and the check of refers_static{} (the constructors of static
//     storage).  None of them asks a property.  This header defines the walks
//     that ask the properties, and the concepts.  The parts of a class
//     (foundation/core/TypeParts.h) and the walk engine
//     (foundation/core/TypeWalk.h) include the marks alone, so this header
//     stands above them.  The walk of the four properties and the one of the
//     shared write are predicates of that engine (TransferRefusal and
//     SharedWriteRefusal).
//
// What the walk cannot see, stated rather than implied: a value behind type
// erasure, and a capture of a lambda on a compiler that shows no field of a
// capture (rule 7 refuses such a lambda).  The walk reads the bases, the
// members and the arguments of a class, and each capture field that the
// compiler shows, through
// member_components_of and argument_components_of of
// foundation/reflect/TypeComponents.h, and the annotations through
// carries_annotation of foundation/reflect/Annotation.h.  Complexity: linear
// in the number of distinct types that the walk reaches, times the cost of the
// scan of the visited list.

#include <foundation/BorrowStatement.h>
#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/TransferMarks.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/FamilyStatement.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>

namespace foundation::transfer {

// True when the type holds the property (the rules).  The definition follows
// first_refusal.
[[nodiscard]] consteval bool holds(std::meta::info type, Property property);

// Probe of a context door
//
// A member function template whose one template parameter is a context, such
// as load of a reader of fixy/channels/SwmrSession.h, has no specialization
// for the probe body of the door check, because its constraint asks for a
// context that owns a capability.  The check then reads its specialization for
// each probe context in turn, and it reads the first one that substitutes.  A
// context is no token, so a parameter of a context proves nothing, and the
// verdict of the door comes from its other parameters and its result.  A
// template with a parameter that no probe fills stops the build.
//
// foundation/effects/Ctx.h names the probe contexts: one variable of type
// door_probe_context in the namespace door_probe_contexts for each context,
// and one door_probe_seal that counts them.  Together the contexts own each
// capability atom.  The check reads the namespace in specialize_door, a
// function and no template, so no unit can specialize it.  A namespace with
// members and no seal, with two seals, or with a count that differs from its
// seal stops the build.
//
// A unit that does not include the effects header reads no probe context, so
// a door template of a context stops the build there, and the check fails
// closed.

// One probe context: the reflection of a context type.  It is a structural
// type, so the check reads a variable of it as a constant.
struct door_probe_context {
    std::meta::info context{};
};

struct door_probe_seal {
    std::size_t count = 0;
};

namespace door_probe_contexts {}

namespace detail {

// How the walk reaches the type of a goal.  A part is a base, a member, an
// element, a target or the root.  A type argument that a class owns behind its
// pointers (rule 6, and the payload of a cell) is a part too, because the
// class holds an object of it.  An incomplete part holds only what its
// statement gives (the opaque types).  A tag is a type argument that rule 8
// reads.  An incomplete tag holds each property, because no value of it can
// be inside the class: a tag type is the usual case.  A base subobject is the
// base part of an object whose class the walk reads.  So it is no object of
// another member class of a family that the base states (rule 9).
enum class Reach : unsigned char {
    Part = 0,
    Tag = 1,
    BaseSubobject = 2,
};

// One question of the walk: one property of one type.
struct Goal {
    std::meta::info type{};
    Property property = Property::Send;
    Reach reach = Reach::Part;
};

// The goals of one walk, in a growable array.  The list is a class and not
// std::vector, as TypeNodeList of foundation/reflect/TypeComponents.h is: a
// Goal holds a reflection, so a list exists only in a constant evaluation,
// where it allocates its array and frees it when it ends.  Complexity:
// amortized constant for each push, linear for holds.
class GoalList {
public:
    consteval GoalList() noexcept = default;
    GoalList(GoalList const&) = delete("a list owns its array, so a copy would free the array two times");
    GoalList& operator=(GoalList const&) = delete("a list owns its array, so a copy would free the array two times");
    // A destructor cannot be consteval, and a list exists only in a constant
    // evaluation, so the branch is the only path.
    constexpr ~GoalList() {
        if consteval {
            delete[] goals_;
        }
    }

    consteval void push(Goal goal) {
        if (size_ == capacity_) grow_();
        goals_[size_] = goal;
        ++size_;
    }

    // The last goal, which leaves the list.  The list is not empty.
    [[nodiscard]] consteval Goal pop() {
        --size_;
        return goals_[size_];
    }

    [[nodiscard]] consteval bool is_empty() const noexcept { return size_ == 0; }

    // What a walk still has to read for a goal of its visited list.
    enum class Left : unsigned char {
        Nothing = 0,
        // The walk read the class as a base subobject or as a tag, and the goal
        // is a part.  So only the member classes of its family are left (rule 9).
        Family = 1,
        WholeClass = 2,
    };

    // Enters the goal into the visited list of a walk, and tells what is left to
    // read for it.  The scan reads the members of the list one time, because each
    // read of a member in a constant evaluation counts as some operations.
    [[nodiscard]] consteval Left enter(Goal goal) {
        Goal* const goals = goals_;
        std::size_t const size = size_;
        std::meta::info const type = goal.type;
        for (std::size_t index = 0; index < size; ++index) {
            if (goals[index].type != type || goals[index].property != goal.property) continue;
            if (goal.reach != Reach::Part || goals[index].reach == Reach::Part) return Left::Nothing;
            goals[index].reach = Reach::Part;
            return Left::Family;
        }
        push(goal);
        return Left::WholeClass;
    }

    // True when the list holds a goal of the same type and property.  Only a goal
    // of a part asks for the member classes of a family (rule 9), so no other goal
    // answers a goal of a part.
    [[nodiscard]] consteval bool holds(Goal goal) const noexcept {
        Goal const* const goals = goals_;
        std::size_t const size = size_;
        std::meta::info const type = goal.type;
        for (std::size_t index = 0; index < size; ++index) {
            if (goals[index].type == type && goals[index].property == goal.property
                && (goals[index].reach == Reach::Part || goal.reach != Reach::Part)) {
                return true;
            }
        }
        return false;
    }

private:
    // Doubles the capacity, and moves each goal into the new array.
    consteval void grow_() {
        const std::size_t capacity = capacity_ == 0 ? 8 : 2 * capacity_;
        Goal* const goals = new Goal[capacity];
        for (std::size_t index = 0; index < size_; ++index)
            goals[index] = goals_[index];
        delete[] goals_;
        goals_ = goals;
        capacity_ = capacity;
    }

    Goal* goals_ = nullptr;
    std::size_t size_ = 0;
    std::size_t capacity_ = 0;
};

// The answer of first_refusal for a walk that runs inside another one.  open holds
// each question of the shared write that a walk around this one asks now
// (first_shared_write_refusal).  The definition follows check_sendable_statement.
[[nodiscard]] consteval std::meta::info first_refusal_in(std::meta::info root, Property property, GoalList& open);

// The reach of a part of a class: a base names no member.
[[nodiscard]] consteval Reach reach_of(::foundation::reflect::TypeNode const& part) {
    return part.member == std::meta::info{} ? Reach::BaseSubobject : Reach::Part;
}

// True when the complete class is the base class of a family that states its member classes.
// A final class has no member class, and that question costs less than a read of the marks.
[[nodiscard]] consteval bool states_a_family(std::meta::info type) {
    return !std::meta::is_final_type(type) && states(type, ^^::foundation::core::family_base);
}

// Puts each member class of the family that the class of the goal states on the
// list, for the property of the goal (rule 9).  The class is complete.
consteval void push_family_members(Goal goal, GoalList& pending) {
    if (goal.reach != Reach::Part || !states_a_family(goal.type)) return;
    for (const ::foundation::reflect::TypeNode& member : ::foundation::core::detail::family_members_of_(goal.type)) {
        pending.push(Goal{member.type, goal.property});
    }
}

// Stops the build when a class that states synchronized{} shows a part that
// a holder of a reference that is not const can write with no order (the
// shared write).  Such a part is a base that two threads cannot write, or a
// data member that is not private and that is a reference, or that two
// threads cannot write at the same time and that is not const and Shareable.
// A private member is state that the code of the class orders, as the comment
// beside the statement tells.  The diagnostic names the class and the part.
// The definition follows is_shared_writable.  Complexity: linear in the bases
// and the members, and the walk of each base and each member that is not
// private.  open is the list of first_refusal_in.
consteval void check_synchronized_statement(std::meta::info type, GoalList& open);

// The predicate of the shared write on the walk engine of foundation/core/TypeWalk.h.  A hit
// is the first type that two threads cannot write at the same time, in the order of the
// engine, and refused names it.  A class answers for a member that refuses, so refused names
// the class that holds a reference, or the class of a const member that is not Shareable.
//
//   whole_object    a node that is an object of its own: the root, a member or an element
//   base_subobject  the base part of an object whose class the walk reads, so it is no
//                   object of another member class of a family (rule 9)
//
// The list of the engine takes no scalar, so lists_refused judges each type that is no class
// before the list.
class SharedWriteRefusal {
public:
    using Walk = ::foundation::core::detail::TypeWalk;
    using Node = ::foundation::core::detail::WalkNode;
    using Region = ::foundation::core::detail::WalkRegion;

    static constexpr Region whole_object = Region::first;
    static constexpr Region base_subobject = Region::second;

    // moved is the property that each value in a cell of the object holds: Send,
    // SendBeside for an object beside its sender (the value beside its sender), or SendOwned
    // for an object of the process.  For the last two, each const member holds it too.  open
    // is the list of first_refusal_in.
    consteval SharedWriteRefusal(Property moved, GoalList& open) noexcept : moved_{moved}, open_{&open} {}

    [[nodiscard]] consteval std::meta::info refused() const noexcept { return refused_; }

    // Lists the class of the type, or of the elements of an array, in the region.  True for
    // each other type: two plain writes of one scalar race.
    [[nodiscard]] consteval bool lists_refused(Walk& walk, std::meta::info type, Region region) {
        std::meta::info held = ::foundation::reflect::bare_type(type);
        if (std::meta::is_array_type(held)) {
            held = ::foundation::reflect::bare_type(std::meta::remove_all_extents(held));
            region = whole_object;
        }
        if (!is_class_or_union(held)) return refuse_(held);
        walk.push_reached(held, region);
        return false;
    }

    [[nodiscard]] consteval bool visit(Walk& walk, Node const& node) { return (*this)(walk, node); }

    // The rule of one node.  It is an operator, because the analysis of the walk units
    // (loop derive walk-units) follows the operators of a class that a function builds, and no
    // member call.  The rule reaches the namespace door_probe_contexts through the check of
    // synchronized{}, and that analysis has to see it.
    [[nodiscard]] consteval bool operator()(Walk& walk, Node const& node) {
        const std::meta::info type = node.type;
        // A class that is only declared holds what its statement gives (the opaque types).
        if (!node.may_read) return !statement_of(type).is_synchronized && refuse_(type);
        // Rule 9, before each statement of the class, because no statement of a base tells of
        // its member classes.
        if (node.region == whole_object && states_a_family(type)) {
            for (const ::foundation::reflect::TypeNode& member : ::foundation::core::detail::family_members_of_(type)) {
                if (lists_refused(walk, member.type, whole_object)) return true;
            }
        }
        const StatedMarks marks{type};
        if (marks.has(^^not_shareable) || marks.has(^^thread_bound)) return refuse_(type);
        // A cell of a payload (the annotations).
        if (marks.has(^^payload_cell)) {
            const std::meta::info payload = payload_of_cell(type);
            return (payload == std::meta::info{} || first_refusal_in(payload, moved_, *open_) != std::meta::info{})
                && refuse_(type);
        }
        // A statement of the shared write, which the check reads (the annotations).
        if (marks.has(^^synchronized)) {
            check_synchronized_statement(type, *open_);
            return false;
        }
        return visits_parts_(walk, node);
    }

    // A class whose state reflection does not show holds state that the walk cannot read.
    consteval void on_unreadable(Node const& node) { refused_ = node.type; }

private:
    [[nodiscard]] consteval bool refuse_(std::meta::info type) {
        refused_ = type;
        return true;
    }

    // Each base and each member of the class, which states nothing of the shared write.
    [[nodiscard]] consteval bool visits_parts_(Walk& walk, Node const& node) {
        const ::foundation::reflect::TypeNodeList parts = walk.direct_parts(node);
        for (const ::foundation::reflect::TypeNode& part : parts) {
            // A member that is a reference is not held by value.
            if (!part.is_held_by_value) return refuse_(node.type);
            if (!part.was_const) {
                const bool is_base = reach_of(part) == Reach::BaseSubobject;
                if (lists_refused(walk, part.type, is_base ? base_subobject : whole_object)) return true;
                continue;
            }
            // No write reaches a const member, so a read is all it must allow.  Beside its
            // sender, the member also refers to no plain object, and after the end of its
            // sender, to no object that ends.
            if (first_refusal_in(part.type, Property::Share, *open_) != std::meta::info{}) return refuse_(node.type);
            if (moved_ != Property::Send && first_refusal_in(part.type, moved_, *open_) != std::meta::info{}) {
                return refuse_(node.type);
            }
        }
        // An empty class holds no state that a write can change.  A class that is not empty and
        // shows no part holds state that the walk cannot read.
        return parts.empty() && !std::meta::is_empty_type(node.type) && refuse_(node.type);
    }

    Property moved_ = Property::Send;
    GoalList* open_ = nullptr;
    std::meta::info refused_{};
};

// One walk of SharedWriteRefusal from the root.  Only first_shared_write_refusal calls it.
// Complexity: linear in the number of distinct parts, times the scan of the list.
[[nodiscard]] consteval std::meta::info walk_shared_write_(std::meta::info root, Property moved, Reach reach,
                                                           GoalList& open) {
    namespace engine = ::foundation::core::detail;
    const std::meta::info bare = ::foundation::reflect::bare_type(root);
    SharedWriteRefusal predicate{moved, open};
    engine::TypeWalk walk{bare, engine::unread_class_rule_v<SharedWriteRefusal>};
    const bool is_base = reach == Reach::BaseSubobject;
    const SharedWriteRefusal::Region region =
        is_base ? SharedWriteRefusal::base_subobject : SharedWriteRefusal::whole_object;
    if (!predicate.lists_refused(walk, bare, region) && !engine::drain_walk_(walk, predicate)) return std::meta::info{};
    // A walk that stopped at the bound of the engine names no part, and it gives no property.
    return predicate.refused() == std::meta::info{} ? bare : predicate.refused();
}

// The first type that two threads cannot write at the same time, or a null reflection when
// two threads can write an object of the root (the shared write, SharedWriteRefusal).  moved
// and open are those of SharedWriteRefusal.  reach tells whether the root is the base
// subobject of a class that a walk around this one reads (rule 9).
//
// A cell of a node can hold a Ref of a node of the same class, so the walk of the class can
// ask for the class again.  That question is open, and the walk that asked it first gives its
// answer.  So the second one finds no refusal.  A question leaves open when its walk ends.
[[nodiscard]] consteval std::meta::info first_shared_write_refusal(std::meta::info root, Property moved, GoalList& open,
                                                                   Reach reach = Reach::Part) {
    const Goal question{::foundation::reflect::bare_type(root), moved, reach};
    if (open.holds(question)) return std::meta::info{};
    open.push(question);
    const std::meta::info refusal = walk_shared_write_(root, moved, reach, open);
    static_cast<void>(open.pop());
    return refusal;
}

// True when two threads can write an object of the type at the same time
// (the shared write).  moved, open and reach are those of
// first_shared_write_refusal.
[[nodiscard]] consteval bool is_shared_writable(std::meta::info root, Property moved, GoalList& open,
                                                Reach reach = Reach::Part) {
    return first_shared_write_refusal(root, moved, open, reach) == std::meta::info{};
}

// The same for a question that no walk is around.
[[nodiscard]] consteval bool is_shared_writable(std::meta::info root) {
    GoalList open;
    return is_shared_writable(root, Property::Send, open);
}

// The refusal of a statement of synchronized{} (check_synchronized_statement).
// The walk reads a specialization of the variable below, which stops the
// build.  Its three messages give the rule, the class and the part that
// refuses: a member, or the type of a base.
template <std::meta::info Class, std::meta::info Part>
consteval bool refuse_synchronized_statement() {
    static_assert(Class == std::meta::info{},
                  "transfer: a class states synchronized{}, but a part of it that is not private is a reference, or "
                  "two threads cannot write the part at the same time and it is not const and Shareable.  A base "
                  "counts as such a part, also a private one.  Make the part private, or give it a type that two "
                  "threads can write, such as an Atomic (the shared write of foundation/Transfer.h).  The next two "
                  "messages name the class and the part");
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Class));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Part));
    return false;
}

template <std::meta::info Class, std::meta::info Part>
inline constexpr bool synchronized_statement_refusal = refuse_synchronized_statement<Class, Part>();

// Reads the refusal of the class for the part, which stops the build.
consteval void refuse_synchronized_part(std::meta::info type, std::meta::info part) {
    const std::meta::info arguments[] = {std::meta::reflect_constant(type), std::meta::reflect_constant(part)};
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^synchronized_statement_refusal, arguments)));
}

// The refusal of a private member that is mutable and that two threads cannot
// write (the doors of a synchronized class): a const door writes it.
template <std::meta::info Class, std::meta::info Part>
consteval bool refuse_mutable_part() {
    static_assert(Class == std::meta::info{},
                  "transfer: a class states synchronized{}, and a private member of it is mutable, but two threads "
                  "cannot write the member at the same time.  A const door of the class writes the member, so two "
                  "threads that call the door race.  Give the member a type that two threads can write, such as an "
                  "Atomic, or drop mutable (the doors of a synchronized class of foundation/Transfer.h).  The next "
                  "two messages name the class and the member");
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Class));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Part));
    return false;
}

template <std::meta::info Class, std::meta::info Part>
inline constexpr bool mutable_part_refusal = refuse_mutable_part<Class, Part>();

// The refusal of a door with no proof (the doors of a synchronized class).
template <std::meta::info Class, std::meta::info Door, std::meta::info Part>
consteval bool refuse_unproven_door() {
    static_assert(Class == std::meta::info{},
                  "transfer: a class states synchronized{} and holds a plain private part, but a door of it is not "
                  "const, takes no proof of the class and gives no proof of the class, so two threads that call the "
                  "door can write the part at the same time.  Give the door a proof tied to the class, such as a "
                  "Permission of a tag of the class, make it a claim door that gives the token of the class, or "
                  "make it const over parts that two threads can write (the doors of a synchronized class and the "
                  "proof of a door of foundation/Transfer.h).  The next three messages name the class, the door and "
                  "the first plain part");
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Class));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Door));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Part));
    return false;
}

template <std::meta::info Class, std::meta::info Door, std::meta::info Part>
inline constexpr bool unproven_door_refusal = refuse_unproven_door<Class, Door, Part>();

// The refusal of a door of a nested class with no proof (the nested classes).
template <std::meta::info Class, std::meta::info Door, std::meta::info Part>
consteval bool refuse_unproven_nested_door() {
    static_assert(Class == std::meta::info{},
                  "transfer: a class states synchronized{} and holds a plain private part, and a door of a nested "
                  "class of it can write the class, through this or a parameter.  The nested class holds no proof of "
                  "the class by value, and the door takes no proof and gives no proof of the class, so two threads "
                  "that call the door can write the part at the same time.  A const door gets no exemption, because "
                  "a pointer, a Ref or a binding of the nested class still writes the class.  Hold the proof in the "
                  "nested class by value, or give the door a proof of the class (the nested classes of "
                  "foundation/Transfer.h).  The next three messages name the class, the door and the first plain "
                  "part");
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Class));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Door));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Part));
    return false;
}

template <std::meta::info Class, std::meta::info Door, std::meta::info Part>
inline constexpr bool unproven_nested_door_refusal = refuse_unproven_nested_door<Class, Door, Part>();

// The refusal of a member function template with no specialization for the
// probe body and none for a probe context (the doors of a synchronized class):
// the check cannot read its parameters, so it fails closed.
template <std::meta::info Class, std::meta::info Door>
consteval bool refuse_unreadable_door() {
    static_assert(Class == std::meta::info{},
                  "transfer: a class states synchronized{} and holds a plain private part, and a member function "
                  "template of it has no specialization for the probe body, a class whose call takes each argument "
                  "list, and none for a probe context of foundation/effects/Ctx.h.  GCC 16 gives no parameters of a "
                  "template itself, so the check cannot read the proof of the door, and it refuses the door.  Give "
                  "the template one type parameter that a callable class or a context can fill, and a constraint "
                  "that the probe fills, include foundation/effects/Ctx.h for a context, or make the door a "
                  "function.  A deleted template is unreadable too: write its deleted form as a deleted overload "
                  "that is no template (the doors of a synchronized class and the probe of a context door of "
                  "foundation/Transfer.h).  The next two messages name the class and the template");
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Class));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Door));
    return false;
}

template <std::meta::info Class, std::meta::info Door>
inline constexpr bool unreadable_door_refusal = refuse_unreadable_door<Class, Door>();

// The refusal of a nested class template with no specialization for the
// probe brand, the probe body or a probe context (the nested classes): the
// check cannot read the doors of the template, so it fails closed.
template <std::meta::info Class, std::meta::info Nested>
consteval bool refuse_unreadable_nested_template() {
    static_assert(Class == std::meta::info{},
                  "transfer: a class states synchronized{} and holds a plain private part, and a nested class "
                  "template of it has no specialization for the probe brand, an empty class, none for the probe "
                  "body, and none for a probe context of foundation/effects/Ctx.h.  A door of an instance of the "
                  "template can write the class, so the check must read the doors of one instance, and it refuses "
                  "the template.  Give the template one type parameter that a brand, a callable class or a context "
                  "can fill, or make the nested class a class (the nested classes of foundation/Transfer.h).  "
                  "The next two messages name the class and the template");
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Class));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Nested));
    return false;
}

template <std::meta::info Class, std::meta::info Nested>
inline constexpr bool unreadable_nested_template_refusal = refuse_unreadable_nested_template<Class, Nested>();

// The refusal of a door whose one token another thread can build (the build
// of a token).
template <std::meta::info Class, std::meta::info Door, std::meta::info Token>
consteval bool refuse_open_token() {
    static_assert(Class == std::meta::info{},
                  "transfer: a class states synchronized{} and holds a plain private part, and a door of it takes "
                  "or gives a token of the class that each thread can build, through a public constructor or an "
                  "aggregate initialization.  Two threads that each build one call the door at the same time.  Give "
                  "the token a private constructor, and let only a mint of its owner build it: a root, a claim "
                  "door or the split of a permission (the build of a token of foundation/Transfer.h).  The next "
                  "three messages name the class, the door and the token");
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Class));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Door));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Token));
    return false;
}

template <std::meta::info Class, std::meta::info Door, std::meta::info Token>
inline constexpr bool open_token_refusal = refuse_open_token<Class, Door, Token>();

// The probe body of a member function template (the doors of a synchronized
// class): its call takes each argument list, gives nothing and does not
// throw.  It is no token, so a parameter of its type proves nothing.
struct door_probe_body final {
    template <class... Arguments>
    constexpr void operator()(Arguments&&... /*arguments*/) const noexcept {}
};

// The probe brand of a nested class template (the nested classes): an empty
// class, as a brand or a scope of a handle is.  It is no token, so a part of
// its type proves nothing.
struct door_probe_brand final {};

// Each function below has no constant definition.  A call to one stops the
// constant evaluation, and the diagnostic names it (the probe of a context
// door).
void the_door_probe_contexts_have_no_seal() noexcept;
void the_door_probe_contexts_have_two_seals() noexcept;
void a_door_probe_context_stands_outside_its_seal() noexcept;

// The specialization of a member function template for the probe body, or
// else for the first probe context of the namespace probes that substitutes,
// or a null reflection (the probe of a context door).  The caller gives the
// namespace door_probe_contexts as an argument, so GCC walks it at each call
// and not one time at the definition, when it holds no member.  A fault of
// the seal of the probe contexts stops the build.  Complexity: linear in the
// members of the namespace.
[[nodiscard]] consteval std::meta::info specialize_door(std::meta::info door, std::meta::info probes) {
    const std::meta::info body[] = {^^door_probe_body};
    if (std::meta::can_substitute(door, body)) return std::meta::substitute(door, body);
    std::size_t members = 0;
    std::size_t seals = 0;
    std::size_t sealed = 0;
    std::meta::info specialized{};
    static_cast<void>(::foundation::reflect::find_member(
        probes, std::meta::access_context::unprivileged(), [&](std::meta::info member) {
            if (is_variable_of(member, ^^door_probe_seal)) {
                ++seals;
                sealed = std::meta::extract<door_probe_seal>(member).count;
                return false;
            }
            ++members;
            if (specialized != std::meta::info{} || !is_variable_of(member, ^^door_probe_context)) return false;
            const std::meta::info context[] = {
                std::meta::dealias(std::meta::extract<door_probe_context>(member).context)};
            if (std::meta::can_substitute(door, context)) specialized = std::meta::substitute(door, context);
            return false;
        }));
    if (members != 0 && seals == 0) the_door_probe_contexts_have_no_seal();
    if (seals > 1) the_door_probe_contexts_have_two_seals();
    if (members != sealed) a_door_probe_context_stands_outside_its_seal();
    return specialized;
}

// True when the token can prove that one thread holds it (the build of a
// token): the class is closed, and a token that copies is not Shareable, so
// no other thread copies the token out of a reference to const.
[[nodiscard]] consteval bool is_closed_token(std::meta::info bare) {
    if (!is_closed_class(bare, closed_walk_depth)) return false;
    return !std::meta::is_copy_constructible_type(bare) || !::foundation::transfer::holds(bare, Property::Share);
}

// True when the class is a token (the proof of a door): it has the shape of a
// token, and no other thread can build one (the build of a token).
[[nodiscard]] consteval bool is_door_token(std::meta::info bare) {
    return has_token_shape(bare) && is_closed_token(bare);
}

// True when the bare type is a token tied to the owner (the proof of a door).
[[nodiscard]] consteval bool is_proof_type(std::meta::info bare, std::meta::info owner) {
    return is_door_token(bare) && is_tied_to(bare, owner);
}

// True when the bare type has the shape of a token and is tied to the owner,
// but another thread can build one (the build of a token), so it proves no
// one holder.
[[nodiscard]] consteval bool is_open_token_of(std::meta::info bare, std::meta::info owner) {
    return has_token_shape(bare) && is_tied_to(bare, owner) && !is_closed_token(bare);
}

// True when the node of a parameter is a proof of the owner (the proof of a
// door).  A reference to const of a token counts only when the token is not
// Shareable, and a share counts never (the share).
[[nodiscard]] consteval bool is_proof_parameter(::foundation::reflect::TypeNode parameter, std::meta::info owner) {
    if (!is_proof_type(parameter.type, owner) || states(parameter.type, ^^shares)) return false;
    if (!parameter.was_reference || !parameter.was_const) return true;
    return !::foundation::transfer::holds(parameter.type, Property::Share);
}

// True when the bare result of a door is the token of a claim door (the doors
// of a synchronized class): a proof of the owner, or a sum whose first type
// argument is a proof of the owner or a handle class whose own member is one.
// The read stops at the members of the handle, so the rule stays exact.
[[nodiscard]] consteval bool is_claim_result(std::meta::info result, std::meta::info owner) {
    namespace refl = ::foundation::reflect;
    if (is_proof_type(result, owner)) return true;
    if (!is_class_or_union(result) || !std::meta::has_template_arguments(result)
        || !states(result, ^^::foundation::linear::sum)) {
        return false;
    }
    const refl::TypeNodeList arguments = refl::argument_components_of(refl::TypeNode{result, true});
    if (arguments.empty() || arguments.begin()->is_value_argument) return false;
    const std::meta::info held = arguments.begin()->type;
    if (is_proof_type(held, owner)) return true;
    if (!is_class_or_union(held) || !std::meta::is_complete_type(held)) return false;
    for (const refl::TypeNode& part : refl::member_components_of(refl::TypeNode{held, true})) {
        if (part.member != std::meta::info{} && is_proof_type(part.type, owner)) return true;
    }
    return false;
}

// True when the member is a door (the doors of a synchronized class).  A
// static member is read too, because a parameter can give it the object.
[[nodiscard]] consteval bool is_door(std::meta::info member) {
    const bool is_template = std::meta::is_function_template(member);
    if (!std::meta::is_function(member) && !is_template) return false;
    if (std::meta::is_private(member)) return false;
    if (is_template) return true;
    return !std::meta::is_constructor(member) && !std::meta::is_destructor(member) && !std::meta::is_deleted(member);
}

// True when the node of a parameter of a static function names the owner
// through a reference that is not const, so the function can write the
// object as a door does.
[[nodiscard]] consteval bool reaches_owner(::foundation::reflect::TypeNode parameter, std::meta::info owner) {
    return parameter.was_reference && !parameter.was_const && parameter.type == owner;
}

// The open token of the owner in the bare result of a door (the build of a
// token), or a null reflection.  The read follows is_claim_result: the result,
// the first type argument of a sum, and the own members of that argument.
[[nodiscard]] consteval std::meta::info open_token_in_result(std::meta::info result, std::meta::info owner) {
    namespace refl = ::foundation::reflect;
    if (is_open_token_of(result, owner)) return result;
    if (!is_class_or_union(result) || !std::meta::has_template_arguments(result)
        || !states(result, ^^::foundation::linear::sum)) {
        return std::meta::info{};
    }
    const refl::TypeNodeList arguments = refl::argument_components_of(refl::TypeNode{result, true});
    if (arguments.empty() || arguments.begin()->is_value_argument) return std::meta::info{};
    const std::meta::info held = arguments.begin()->type;
    if (is_open_token_of(held, owner)) return held;
    if (!is_class_or_union(held) || !std::meta::is_complete_type(held)) return std::meta::info{};
    for (const refl::TypeNode& part : refl::member_components_of(refl::TypeNode{held, true})) {
        if (part.member != std::meta::info{} && is_open_token_of(part.type, owner)) return part.type;
    }
    return std::meta::info{};
}

// The verdict of a door: it holds the rule, it holds no proof, its one proof
// is a token that another thread can build, or the check cannot read the
// parameters of its template.
enum class DoorVerdict : unsigned char {
    proven = 0,
    unproven = 1,
    unreadable = 2,
    open_token = 3,
};

// The verdict of a door and the open token that it names, or a null
// reflection.
struct DoorFinding {
    DoorVerdict verdict = DoorVerdict::proven;
    std::meta::info token{};
};

// The type of a function reads as its return node, and then a node for each
// parameter (argument_components_of of foundation/reflect/TypeComponents.h).
// The tie of a token comes first, and then its build: a door whose only
// token of the owner is open has the verdict open_token.
[[nodiscard]] consteval DoorFinding verdict_of_door(std::meta::info door, std::meta::info owner) {
    namespace refl = ::foundation::reflect;
    std::meta::info function = door;
    if (std::meta::is_function_template(door)) {
        function = specialize_door(door, ^^door_probe_contexts);
        if (function == std::meta::info{} || !std::meta::is_function(function)) {
            return DoorFinding{.verdict = DoorVerdict::unreadable};
        }
        if (std::meta::is_constructor(function) || std::meta::is_destructor(function)
            || std::meta::is_deleted(function)) {
            return DoorFinding{};
        }
    }
    const bool is_static = std::meta::is_static_member(function);
    if (!is_static && std::meta::is_const(function)) return DoorFinding{};
    const refl::TypeNodeList parts = refl::argument_components_of(refl::TypeNode{std::meta::type_of(function), true});
    bool is_result = true;
    bool does_reach_owner = !is_static;
    bool has_proof = false;
    bool gives_proof = false;
    std::meta::info open_token{};
    for (const refl::TypeNode& part : parts) {
        if (is_result) {
            gives_proof = is_claim_result(part.type, owner);
            open_token = open_token_in_result(part.type, owner);
            is_result = false;
            continue;
        }
        if (is_static && reaches_owner(part, owner)) does_reach_owner = true;
        if (is_proof_parameter(part, owner)) has_proof = true;
        if (open_token == std::meta::info{} && is_open_token_of(part.type, owner)) open_token = part.type;
    }
    if (!does_reach_owner || has_proof || gives_proof) return DoorFinding{};
    if (open_token != std::meta::info{}) return DoorFinding{.verdict = DoorVerdict::open_token, .token = open_token};
    return DoorFinding{.verdict = DoorVerdict::unproven};
}

// The type of a place that is const or not, from its bare type.
[[nodiscard]] consteval std::meta::info place_type(std::meta::info bare, bool is_const) {
    return is_const ? std::meta::add_const(bare) : bare;
}

// True when is_hit(type) is true for an object that the class keeps and that no member names:
// each type argument that the class owns (rule 6), and the payload of a cell (the
// annotations).  The type has the const of its argument.  parts are the kept parts of the
// class.  A scalar argument is no part, so is_hit does not get it.  Complexity: linear in the
// type arguments.
template <class Test>
[[nodiscard]] consteval bool keeps_object(std::meta::info type, ::foundation::core::detail::TypeParts const& parts,
                                          Test const& is_hit) {
    using ::foundation::core::detail::PartFact;
    const ::foundation::core::detail::PartRun run = parts.run();
    for (std::size_t index = 0; index < parts.argument_count; ++index) {
        const ::foundation::core::detail::TypePart argument = run[index];
        if (argument.has(PartFact::is_owned) && is_hit(place_type(argument.type, argument.has(PartFact::was_const)))) {
            return true;
        }
    }
    // The kept fact of a payload cell holds only for a class of the base, and the mark of each
    // other class counts here too, because it only adds a reach.
    const bool is_cell = parts.is_payload_cell || (parts.states_cell && states(type, ^^payload_cell));
    return is_cell && parts.first_argument != std::meta::info{}
        && is_hit(place_type(parts.first_argument, parts.is_first_argument_const));
}

// True when a const object of the class gives only const access to what its own pointers name:
// an owner of the base that states by_arguments{}, such as a Box, and a borrow of the base that
// states refers_deep{}.  The statement tells what such a class names, and its pointer members
// have no const of their own, so the walk of a const object does not read them.
[[nodiscard]] consteval bool gives_const_objects(::foundation::core::detail::TypeParts const& parts) {
    return parts.states_by_arguments || parts.gives_const_access;
}

// True for a class whose object names no other object, so a walk of what it reaches ends there.
// Most members of a nested class are such values: an index, a hash, an array of padding bytes.
[[nodiscard]] consteval bool names_no_object(std::meta::info type);

// Reads the answer of names_no_object for one complete class.  A plain class holds no pointer and
// no borrow at any depth.  Outside the base, a plain class can still state that it keeps the
// object of a type argument, such as by a number, so the class and each class that it holds by
// value state no such object.  A class that states synchronized{} or payload_cell{} is never such
// a class, also inside of a holder.  A class with a mutable member is none either, because a write
// through a const object reaches that member.  Complexity: linear in the members of the class.
[[nodiscard]] consteval bool read_names_no_object(std::meta::info type) {
    namespace engine = ::foundation::core::detail;
    namespace refl = ::foundation::reflect;
    if (!engine::is_plain_class_(type)) return false;
    const engine::TypeParts& parts = std::meta::extract<engine::TypeParts const&>(engine::kept_parts_of(type));
    if (parts.states_cell) return false;
    for (const refl::TypeNode& part : refl::member_components_of(refl::TypeNode{type, true})) {
        if (part.is_mutable) return false;
    }
    const engine::PartRun run = parts.run();
    for (std::size_t index = 0; index < parts.size; ++index) {
        const engine::TypePart part = run[index];
        if (index < parts.member_start) {
            if (part.has(engine::PartFact::is_owned)) return false;
            continue;
        }
        const std::meta::info held = std::meta::dealias(std::meta::remove_all_extents(part.type));
        if (is_class_or_union(held) && !names_no_object(::foundation::reflect::bare_type(held))) return false;
    }
    return true;
}

// The kept answer of one class, and the class that a pointer to a class with a true answer
// converts to.  The conversion test reads the answer at a lower cost than a substitute, as
// is_plain_class_ of foundation/core/TypeParts.h does.
template <class Class>
inline constexpr bool names_no_object_v = read_names_no_object(^^Class);

struct NamesNoObjectTest final {
    template <class Class>
        requires(names_no_object_v<Class>)
    consteval NamesNoObjectTest(Class*) noexcept {}
};

consteval bool names_no_object(std::meta::info type) {
    return std::meta::is_complete_type(type)
        && std::meta::is_convertible_type(std::meta::add_pointer(type), ^^NamesNoObjectTest);
}

// The type of the target of a borrow, with its const.  A const object of a borrow with
// refers_deep{} gives only const access to its target.  parts are the kept parts of the borrow.
[[nodiscard]] consteval std::meta::info borrow_place(::foundation::core::detail::TypeParts const& parts,
                                                     bool is_const_object) {
    return place_type(parts.borrow_target,
                      parts.is_borrow_target_const || (is_const_object && parts.gives_const_access));
}

// The predicate "a place of the type can write the owner" on the walk engine of
// foundation/core/TypeWalk.h (the nested classes).  A hit is a place of the owner that is not
// const, and that the root holds or reaches: a base, a member, an element of an array, the
// target of a reference, of a pointer or of a borrow, and an object that a class keeps
// (keeps_object).  Each other type argument can be a tag or a brand, which names no
// object.  The walk follows the owned arguments of each class, also outside the base, because
// the mark only adds a reach.
//
// A borrow can name its target in its statement alone, as a class that holds a number does, so
// the walk reads the target that the kept parts give (TypeParts).  A class that is only
// declared shows no part, and reflection does not show the state of some other classes.  Each
// of them counts as a writer, so the check fails closed.
//
// The const of an object holds for its own bytes, and not for what its pointers name.  So the
// walk also reads a const object.
//
//   written    an object that is not const
//   constant   a const object, by value or behind a borrow.  Each object that it holds or owns
//              by value is const too, apart from a mutable member, which is written.  A pointer,
//              a reference and a borrow in it still name their target as the type of that target
//              tells
class OwnerWriter {
public:
    using Walk = ::foundation::core::detail::TypeWalk;
    using Node = ::foundation::core::detail::WalkNode;
    using Region = ::foundation::core::detail::WalkRegion;

    static constexpr Region written = Region::first;
    static constexpr Region constant = Region::second;

    consteval explicit OwnerWriter(std::meta::info owner) noexcept : owner_{owner} {}

    // True for a place of the owner that is not const.  A place of another class goes to the
    // list.  A pointer and an array stand for their target and their element, at each depth,
    // and a const pointer still names its target as its target type tells.
    [[nodiscard]] consteval bool lists_writer(Walk& walk, std::meta::info type) const {
        std::meta::info place = std::meta::dealias(type);
        if (std::meta::is_reference_type(place)) place = std::meta::dealias(std::meta::remove_reference(place));
        for (;;) {
            if (std::meta::is_pointer_type(place)) {
                place = std::meta::dealias(std::meta::remove_pointer(place));
            } else if (std::meta::is_array_type(place)) {
                place = std::meta::dealias(std::meta::remove_all_extents(place));
            } else {
                break;
            }
        }
        const bool is_const = std::meta::is_const_type(place);
        const std::meta::info bare = ::foundation::reflect::bare_type(place);
        if (bare == owner_) return !is_const;
        if (!is_class_or_union(bare) || names_no_object(bare)) return false;
        walk.push_reached(bare, is_const ? constant : written);
        return false;
    }

    [[nodiscard]] consteval bool visit(Walk& walk, Node const& node) const {
        namespace engine = ::foundation::core::detail;
        if (!node.may_read) return true;
        const bool is_const_object = node.region == constant;
        // A closure states nothing about its captures.
        const bool is_closure = engine::is_closure_class_(node.type);
        const engine::TypeParts parts = is_closure ? engine::TypeParts{} : walk.open(node);
        if (!is_const_object || !gives_const_objects(parts)) {
            const engine::HeldRun members = walk.held_parts(node);
            for (std::size_t index = 0; index < members.size(); ++index) {
                const engine::TypePart part = members[index];
                // The const of a reference is the one of its target, and a mutable member has none,
                // so the object does not add its own.
                const bool takes_const = is_const_object && !part.has(engine::PartFact::was_reference)
                                      && !part.has(engine::PartFact::is_mutable);
                const bool is_const = part.has(engine::PartFact::was_const) || takes_const;
                // A part with kept parts is a class that the node holds by value, so the walk
                // opens it with no second read of its name.
                if (part.kept != std::meta::info{} && part.type != owner_) {
                    walk.push_held(part, is_const ? constant : written);
                } else if (lists_writer(walk, place_type(part.type, is_const))) {
                    return true;
                }
            }
        }
        const auto is_hit = [this, &walk, is_const_object](std::meta::info type) consteval {
            return lists_writer(walk, place_type(type, is_const_object));
        };
        if (keeps_object(node.type, parts, is_hit)) return true;
        return parts.borrow_target != std::meta::info{} && lists_writer(walk, borrow_place(parts, is_const_object));
    }

    consteval void on_unreadable(Node const& /*node*/) const noexcept {}

private:
    std::meta::info owner_{};
};

// The predicate "a value of the type holds a borrow that is not const of a part that two
// threads cannot write" on the walk engine (the nested classes).  Such a borrow can name a
// plain private part of the owner, and no type tells which object it names.  A borrow of the
// owner itself is a reach of the owner, which OwnerWriter reads.
//
// The const of an object holds for its own bytes, and not for what its pointers name.  So each
// pointer, each reference and each borrow gives its target, also when it is const itself, and
// the const of the target decides.
//
//   held            a value of the nested class, at each depth, and each element of an array.
//                   Each reference, each pointer and each borrow in it gives its target to the
//                   region borrowed, or to the region borrowed_const when the target is const
//   handed          a value in a cell of the base that states handoff_cell{}, such as a cell of
//                   a ring, at each depth.  The cell owns the value from the moment one side puts
//                   it in until the other side takes it out.  In such a value, an owner of the
//                   base that states by_arguments{} gives the objects that it owns, and the walk
//                   reads no member of it, as rule 6 does.  The pointer of a BoxCell names the
//                   block that the cell owns, so it names no part of the owner.  Each other
//                   pointer and each borrow gives its target, as in held
//   borrowed        an object behind such a borrow.  Each part of it is borrowed too.  A scalar
//                   and a pointer are plain, so each one is a hit.  A class that states
//                   synchronized{} or payload_cell{} ends the way: the walk of the shared write
//                   checks that statement where it reads the class.  So this walk asks no
//                   property, and it does not come back to the check of the owner
//   borrowed_const  a const object behind a borrow.  No write reaches its own bytes, so a scalar
//                   in it is no hit, and each object that it holds or owns by value is const too.
//                   The const does not hold for a mutable member, so the member is borrowed.  An
//                   owner and a deep borrow of the base give only const access there
//                   (gives_const_objects).  Each other pointer and each other borrow in the
//                   object gives its target, as in held
//   held_const      a const object that a value of the nested class holds by value.  The walk
//                   reads it as borrowed_const, apart from a mutable member.  That member is the
//                   own state of the value, so it is held
//
// A class that is only declared shows no part, so it is a hit in each region: its definition can
// hold a pointer or a mutable member.  A pointer to const void can name an object of such a class,
// so it is a hit too.
class PlainBorrow {
public:
    using Walk = ::foundation::core::detail::TypeWalk;
    using Node = ::foundation::core::detail::WalkNode;
    using Region = ::foundation::core::detail::WalkRegion;

    static constexpr Region held = Region::first;
    static constexpr Region handed = Region::second;
    static constexpr Region borrowed = Region::third;
    static constexpr Region borrowed_const = Region::fourth;
    static constexpr Region held_const = Region::fifth;

    consteval explicit PlainBorrow(std::meta::info owner) noexcept : owner_{owner} {}

    // The region of a const object that an object of the region holds by value.
    [[nodiscard]] static consteval Region const_region_of(Region region) {
        return region == borrowed_const ? borrowed_const : held_const;
    }

    // Lists the class that a value of the type holds in the region, which is not borrowed, or the
    // target of the type when it is a reference, a pointer or an array of pointers.  True for a
    // plain target.
    [[nodiscard]] consteval bool lists_held(Walk& walk, std::meta::info type, Region region) const {
        std::meta::info place = std::meta::dealias(type);
        bool is_borrow = std::meta::is_reference_type(place);
        if (is_borrow) place = std::meta::dealias(std::meta::remove_reference(place));
        if (std::meta::is_array_type(place)) place = std::meta::dealias(std::meta::remove_all_extents(place));
        if (std::meta::is_pointer_type(place)) {
            place = std::meta::dealias(std::meta::remove_pointer(place));
            is_borrow = true;
        }
        if (is_borrow) return lists_borrowed(walk, place);
        const std::meta::info bare = ::foundation::reflect::bare_type(place);
        if (!is_class_or_union(bare) || names_no_object(bare)) return false;
        walk.push_reached(bare, std::meta::is_const_type(place) ? const_region_of(region) : region);
        return false;
    }

    // Lists the class of a borrowed object.  True for an object that two plain writes race on.
    // No write reaches a const pointer, so it stands for its target.
    [[nodiscard]] consteval bool lists_borrowed(Walk& walk, std::meta::info type) const {
        std::meta::info place = std::meta::dealias(type);
        if (std::meta::is_reference_type(place)) place = std::meta::dealias(std::meta::remove_reference(place));
        for (;;) {
            if (std::meta::is_array_type(place)) place = std::meta::dealias(std::meta::remove_all_extents(place));
            if (!std::meta::is_const_type(place) || !std::meta::is_pointer_type(place)) break;
            place = std::meta::dealias(std::meta::remove_pointer(place));
        }
        const bool is_const = std::meta::is_const_type(place);
        const std::meta::info bare = ::foundation::reflect::bare_type(place);
        if (bare == owner_ || std::meta::is_function_type(bare)) return false;
        if (!is_class_or_union(bare)) return !is_const || std::meta::is_void_type(bare);
        if (states(bare, ^^synchronized) || states(bare, ^^payload_cell)) return false;
        if (is_const && names_no_object(bare)) return false;
        walk.push_reached(bare, is_const ? borrowed_const : borrowed);
        return false;
    }

    [[nodiscard]] consteval bool visit(Walk& walk, Node const& node) const {
        namespace engine = ::foundation::core::detail;
        if (!node.may_read) return true;
        if (node.region == borrowed) {
            // The kept parts hold no scalar member, and each scalar is a hit here.
            for (const ::foundation::reflect::TypeNode& part : walk.direct_parts(node)) {
                if (lists_borrowed(walk, place_type(part.type, part.was_const))) return true;
            }
            return false;
        }
        // A closure states nothing about its captures.
        const bool is_closure = engine::is_closure_class_(node.type);
        const engine::TypeParts parts = is_closure ? engine::TypeParts{} : walk.open(node);
        const bool is_const_object = node.region == borrowed_const || node.region == held_const;
        const Region region = parts.is_handoff_cell && !is_const_object ? handed : node.region;
        // The steps of a cell make each write of its members safe, so the walk reads no mutable
        // member of it.
        const bool lends_mutable = region == borrowed_const && !parts.states_cell;
        if (lends_mutable) {
            // The kept parts hold no scalar member, and a mutable scalar is a hit here.
            for (const ::foundation::reflect::TypeNode& part : walk.direct_parts(node)) {
                if (part.is_mutable && lists_borrowed(walk, part.type)) return true;
            }
        }
        // The kept fact states_by_arguments holds only for a class of the base.
        const bool reads_members =
            is_const_object ? !gives_const_objects(parts) : region == held || !parts.states_by_arguments;
        if (reads_members) {
            const engine::HeldRun members = walk.held_parts(node);
            for (std::size_t index = 0; index < members.size(); ++index) {
                const engine::TypePart part = members[index];
                const bool is_mutable = part.has(engine::PartFact::is_mutable);
                if (is_mutable && lends_mutable) continue;
                const bool was_const = part.has(engine::PartFact::was_const);
                const std::meta::info place = place_type(part.type, was_const);
                const Region part_region = is_mutable && region == held_const ? held : region;
                if (part.kept != std::meta::info{}) {
                    walk.push_held(part, was_const ? const_region_of(part_region) : part_region);
                } else if (part.has(engine::PartFact::was_reference) ? lists_borrowed(walk, place)
                                                                     : lists_held(walk, place, part_region)) {
                    return true;
                }
            }
        }
        const auto is_hit = [this, &walk, region](std::meta::info type) consteval {
            return lists_held(walk, type, region);
        };
        if (keeps_object(node.type, parts, is_hit)) return true;
        return parts.borrow_target != std::meta::info{} && lists_borrowed(walk, borrow_place(parts, is_const_object));
    }

    // A class whose state reflection does not show counts as plain, so the check fails closed.
    consteval void on_unreadable(Node const& /*node*/) const noexcept {}

private:
    std::meta::info owner_{};
};

// True when a place of the type can write the owner (OwnerWriter).  Complexity: linear in the
// distinct classes that the type reaches, times the scan of the list.
[[nodiscard]] consteval bool can_write_owner(std::meta::info type, std::meta::info owner) {
    namespace engine = ::foundation::core::detail;
    const OwnerWriter predicate{owner};
    engine::TypeWalk walk{type, engine::unread_class_rule_v<OwnerWriter>};
    return predicate.lists_writer(walk, type) || engine::drain_walk_(walk, predicate);
}

// True when a value of the type holds a plain borrow (PlainBorrow).  Complexity: that of
// can_write_owner.
[[nodiscard]] consteval bool holds_plain_borrow(std::meta::info type, std::meta::info owner) {
    namespace engine = ::foundation::core::detail;
    const PlainBorrow predicate{owner};
    engine::TypeWalk walk{type, engine::unread_class_rule_v<PlainBorrow>};
    return predicate.lists_held(walk, type, PlainBorrow::held) || engine::drain_walk_(walk, predicate);
}

// True when the nested class is a proof holder of the owner (the nested
// classes): it is itself a proof of the owner, or it holds one by value as
// its own member.  A member counts exactly when a door parameter of the same
// type would count, and a reference member counts never.
[[nodiscard]] consteval bool is_proof_holder(std::meta::info nested, std::meta::info owner) {
    namespace refl = ::foundation::reflect;
    if (is_proof_type(nested, owner)) return true;
    for (const refl::TypeNode& part : refl::member_components_of(refl::TypeNode{nested, true})) {
        if (part.member == std::meta::info{} || part.was_reference || !part.is_held_by_value) continue;
        if (is_proof_parameter(part, owner)) return true;
    }
    return false;
}

// True when the member is a door of a nested class (the nested classes): a
// public or protected member function or member function template that is no
// destructor and not deleted.  A constructor is a door too, apart from a copy
// and a move constructor: it can take the owner.
[[nodiscard]] consteval bool is_nested_door(std::meta::info member) {
    const bool is_template = std::meta::is_function_template(member);
    if (!std::meta::is_function(member) && !is_template) return false;
    if (std::meta::is_private(member)) return false;
    if (is_template) return true;
    if (std::meta::is_destructor(member) || std::meta::is_deleted(member)) return false;
    return !std::meta::is_copy_constructor(member) && !std::meta::is_move_constructor(member);
}

// The verdict of a door of a nested class (the nested classes).  The door
// reaches the owner through this when the class reaches it, or through a
// parameter.  A const door has no exemption, because a pointer, a Ref or a
// binding of the class still writes the owner.  The class is no proof holder,
// so a door that reaches the owner holds the rule when it takes a proof of
// the owner, or when it gives the token of a claim door.
[[nodiscard]] consteval DoorFinding verdict_of_nested_door(std::meta::info door, std::meta::info owner,
                                                           bool does_class_reach) {
    namespace refl = ::foundation::reflect;
    std::meta::info function = door;
    if (std::meta::is_function_template(door)) {
        function = specialize_door(door, ^^door_probe_contexts);
        if (function == std::meta::info{}) return DoorFinding{.verdict = DoorVerdict::unreadable};
        if (!std::meta::is_function(function) || std::meta::is_destructor(function)
            || std::meta::is_deleted(function)) {
            return DoorFinding{};
        }
    }
    // A constructor has no type of its own in the reflection of GCC 16, so
    // the walk reads its parameters one by one.
    const bool is_constructor = std::meta::is_constructor(function);
    bool does_reach_owner = does_class_reach && !is_constructor && !std::meta::is_static_member(function);
    bool has_proof = false;
    bool gives_proof = false;
    std::meta::info open_token{};
    if (!is_constructor) {
        const std::meta::info result = refl::bare_type(std::meta::return_type_of(function));
        gives_proof = is_claim_result(result, owner);
        open_token = open_token_in_result(result, owner);
    }
    static_cast<void>(
        refl::find_parameter(function, [owner, &does_reach_owner, &has_proof, &open_token](std::meta::info parameter) {
            const refl::TypeNode part = refl::node_reached_indirectly(std::meta::type_of(parameter));
            if (can_write_owner(std::meta::type_of(parameter), owner)) does_reach_owner = true;
            if (is_proof_parameter(part, owner)) has_proof = true;
            if (open_token == std::meta::info{} && is_open_token_of(part.type, owner)) open_token = part.type;
            return false;
        }));
    if (!does_reach_owner || has_proof || gives_proof) return DoorFinding{};
    if (open_token != std::meta::info{}) return DoorFinding{.verdict = DoorVerdict::open_token, .token = open_token};
    return DoorFinding{.verdict = DoorVerdict::unproven};
}

// Where a refused door is: a member function of the class, or of a nested
// class of it.
enum class DoorPlace : unsigned char {
    member = 0,
    nested = 1,
};

// Gives the refusal of a door of the finding, which stops the build.
consteval void refuse_door(std::meta::info type, std::meta::info door, DoorFinding finding, std::meta::info plain,
                           DoorPlace place) {
    if (finding.verdict == DoorVerdict::unreadable) {
        const std::meta::info arguments[] = {std::meta::reflect_constant(type), std::meta::reflect_constant(door)};
        static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^unreadable_door_refusal, arguments)));
        return;
    }
    if (finding.verdict == DoorVerdict::open_token) {
        const std::meta::info arguments[] = {std::meta::reflect_constant(type), std::meta::reflect_constant(door),
                                             std::meta::reflect_constant(finding.token)};
        static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^open_token_refusal, arguments)));
        return;
    }
    const std::meta::info arguments[] = {std::meta::reflect_constant(type), std::meta::reflect_constant(door),
                                         std::meta::reflect_constant(plain)};
    if (place == DoorPlace::nested) {
        static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^unproven_nested_door_refusal, arguments)));
        return;
    }
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^unproven_door_refusal, arguments)));
}

// The instance of a nested class template that the walk reads (the nested
// classes): the specialization for the probe brand, or else for the probe
// body, or else for the first probe context that substitutes, or a null
// reflection.  A handle template of a scope takes the probe brand, and a
// template of a body or of a context takes the probes of a door.
[[nodiscard]] consteval std::meta::info specialize_nested_template(std::meta::info nested, std::meta::info probes) {
    const std::meta::info brand[] = {^^door_probe_brand};
    if (std::meta::can_substitute(nested, brand)) return std::meta::substitute(nested, brand);
    return specialize_door(nested, probes);
}

// Stops the build at the first door of a nested class of the owner, at each
// depth, that does not hold the rule (the nested classes).  A nested class
// template counts through its instance for a probe (specialize_nested_template),
// and a template with no such instance stops the build, so the check fails
// closed.  The walk is unchecked, as the walk of the doors of the owner is.
// Complexity: linear in the members of each nested class, times the
// parameters of each door.
consteval void check_nested_doors(std::meta::info scope, std::meta::info owner, std::meta::info plain, int depth) {
    namespace refl = ::foundation::reflect;
    if (depth <= 0) return;
    static_cast<void>(refl::find_member(
        scope, std::meta::access_context::unchecked(), [scope, owner, plain, depth](std::meta::info member) {
            // An alias names a class of another scope, so only a class or a
            // class template that the scope defines is a nested class.
            const bool is_template = std::meta::is_class_template(member);
            if ((!std::meta::is_type(member) && !is_template) || std::meta::is_type_alias(member)
                || std::meta::parent_of(member) != scope) {
                return false;
            }
            std::meta::info nested = member;
            if (is_template) {
                nested = specialize_nested_template(member, ^^door_probe_contexts);
                if (nested == std::meta::info{}) {
                    const std::meta::info arguments[] = {std::meta::reflect_constant(owner),
                                                         std::meta::reflect_constant(member)};
                    static_cast<void>(std::meta::extract<bool>(
                        std::meta::substitute(^^unreadable_nested_template_refusal, arguments)));
                    return false;
                }
            }
            if (nested == owner || !is_class_or_union(nested) || !std::meta::is_complete_type(nested)) {
                return false;
            }
            // Each door of a proof holder holds the rule, so the walk reads
            // no door of it, also no template door that a probe body cannot
            // fill.
            if (!is_proof_holder(nested, owner)) {
                const bool does_class_reach = can_write_owner(nested, owner) || holds_plain_borrow(nested, owner);
                DoorFinding finding{};
                const std::meta::info door =
                    refl::find_member(nested, std::meta::access_context::unchecked(),
                                      [owner, does_class_reach, &finding](std::meta::info candidate) {
                                          if (!is_nested_door(candidate)) return false;
                                          finding = verdict_of_nested_door(candidate, owner, does_class_reach);
                                          return finding.verdict != DoorVerdict::proven;
                                      });
                if (door != std::meta::info{}) refuse_door(owner, door, finding, plain, DoorPlace::nested);
            }
            check_nested_doors(nested, owner, plain, depth - 1);
            return false;
        }));
}

// Stops the build at the first door of the class that does not hold the rule
// (the doors of a synchronized class), and then at the first door of a nested
// class (the nested classes).  plain names the first plain private part.  The
// walk is unchecked, because a derived class can call a protected door, and
// is_door then drops each private member.  Complexity: linear in the members
// of the class, times the parameters of each door.
consteval void check_synchronized_doors(std::meta::info type, std::meta::info plain) {
    namespace refl = ::foundation::reflect;
    DoorFinding finding{};
    const std::meta::info door =
        refl::find_member(type, std::meta::access_context::unchecked(), [type, &finding](std::meta::info member) {
            if (!is_door(member)) return false;
            finding = verdict_of_door(member, type);
            return finding.verdict != DoorVerdict::proven;
        });
    if (door != std::meta::info{}) {
        refuse_door(type, door, finding, plain, DoorPlace::member);
        return;
    }
    check_nested_doors(type, type, plain, closed_walk_depth);
}

// The plain state of a synchronized class
//   A const door counts as proven, because it writes only the mutable members
//   of its class, and the check requires that two threads can write each of
//   them.  A plain private part can hold a mutable member deeper down, such as
//   the lend count of an owning sum of foundation/core/Choice.h, or a cache.  A
//   const door writes that member too, with no proof, so two threads that call
//   the door race on it.  The check walks each plain private part by value:
//   its bases, its members and the type arguments that it owns (by_arguments).
//   It refuses a mutable member that two threads cannot write.  The walk stops
//   at a reference, at a pointer, at a type that two threads can write and at
//   a class that states synchronized{}, which has this check of its own.  A
//   cell that states handoff_cell{} holds a value that its protocol hands from
//   one thread to another, so the walk stops there too and refuses the cell
//   when its value is not Sendable.
//   A cell of one proven value (is_proof_cell) can hold such state, because
//   each door of it takes the one proof of its owner thread.

// The depth of the walk of a plain private part.  A walk deeper than it finds
// the part itself, so the check fails closed.
inline constexpr int plain_state_walk_depth = 24;

// The first class that holds a mutable member that two threads cannot write,
// and that a write through an object of the type reaches by value, or a null
// reflection.  A cell of handoff_cell{} whose value is not Sendable answers
// for itself, and so does a class that the walk cannot read or that lies
// deeper than depth levels.  The walk enters each class one time, so a class
// that two paths reach costs one walk.  It asks the shared write only of the
// type of a mutable member.  Complexity: linear in the distinct parts of the
// type, to depth levels.
[[nodiscard]] consteval std::meta::info plain_state_in(std::meta::info type, int depth, GoalList& entered) {
    namespace refl = ::foundation::reflect;
    if (std::meta::is_reference_type(type) || std::meta::is_pointer_type(type)) return std::meta::info{};
    const std::meta::info bare = refl::bare_type(std::meta::remove_all_extents(type));
    if (!is_class_or_union(bare)) return std::meta::info{};
    const Goal goal{bare, Property::Share};
    if (entered.holds(goal)) return std::meta::info{};
    entered.push(goal);
    // A class that states synchronized{} answers for its own state through its
    // own check, which can reach this class again through a type argument that
    // it owns, as the owner of a thread does.  A cell of the Atomic family
    // states payload_cell{}, and its steps are atomic.  So the walk stops at
    // each of them.
    const StatedMarks marks{bare};
    if (marks.has(^^synchronized) || marks.has(^^payload_cell)) return std::meta::info{};
    // A cell that hands its value across holds a value of one thread at a
    // time, so the value must be Sendable, not Shareable (handoff_cell).
    if (marks.has(^^handoff_cell)) {
        const std::meta::info payload = payload_of_cell(bare);
        if (payload == std::meta::info{} || !::foundation::transfer::holds(payload, Property::Send)) return bare;
        return std::meta::info{};
    }
    if (depth <= 0 || !std::meta::is_complete_type(bare)) return bare;
    for (const refl::TypeNode& part : refl::member_components_of(refl::TypeNode{bare, true})) {
        if (part.member != std::meta::info{} && !part.is_held_by_value) continue;
        if (part.is_mutable && !is_shared_writable(part.type)) return bare;
        const std::meta::info found = plain_state_in(part.type, depth - 1, entered);
        if (found != std::meta::info{}) return found;
    }
    if (std::meta::has_template_arguments(bare)) {
        for (const refl::TypeNode& owned : owned_argument_nodes(bare, marks.owned())) {
            const std::meta::info found = plain_state_in(owned.type, depth - 1, entered);
            if (found != std::meta::info{}) return found;
        }
    }
    return std::meta::info{};
}

// True when the door takes the proof as a parameter.  A template door reads
// as its probe specialization, and a door that the probe cannot fill takes no
// proof, so the test fails closed.
[[nodiscard]] consteval bool door_takes_proof(std::meta::info door, std::meta::info proof) {
    namespace refl = ::foundation::reflect;
    std::meta::info function = door;
    if (std::meta::is_function_template(door)) {
        function = specialize_door(door, ^^door_probe_contexts);
        if (function == std::meta::info{} || !std::meta::is_function(function)) return false;
        if (std::meta::is_constructor(function) || std::meta::is_destructor(function)
            || std::meta::is_deleted(function)) {
            return true;
        }
    }
    bool is_result = true;
    for (const refl::TypeNode& part :
         refl::argument_components_of(refl::TypeNode{std::meta::type_of(function), true})) {
        if (is_result) {
            is_result = false;
            continue;
        }
        if (part.type == proof) return true;
    }
    return false;
}

// True when the class is a cell of one proven value (the plain state of a
// synchronized class): each base is an empty class, it holds one data member,
// which is no reference, its public alias proof_type names a token of one
// thread that states thread_bound{}, and each door takes that token.  Such a
// cell is ProofCell of fixy/handle/ProofCell.h.  Complexity: linear in the
// members of the class, times the parameters of each door.
[[nodiscard]] consteval bool is_proof_cell(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    std::size_t values = 0;
    for (const refl::TypeNode& part : refl::member_components_of(refl::TypeNode{type, true})) {
        if (part.member == std::meta::info{}) {
            if (!std::meta::is_empty_type(part.type)) return false;
            continue;
        }
        if (!part.is_held_by_value) return false;
        ++values;
    }
    if (values != 1) return false;
    const std::meta::info alias =
        refl::find_member(type, std::meta::access_context::unprivileged(), [](std::meta::info member) {
            return std::meta::is_type_alias(member) && refl::has_identifier_named(member, "proof_type");
        });
    if (alias == std::meta::info{}) return false;
    const std::meta::info proof = refl::bare_type(std::meta::dealias(alias));
    if (!is_class_or_union(proof) || !states(proof, ^^thread_bound) || !is_door_token(proof)) return false;
    // The walk is unchecked, as the check of the doors is, because a derived
    // class can call a protected door, and is_door drops each private member.
    const std::meta::info stray =
        refl::find_member(type, std::meta::access_context::unchecked(), [proof](std::meta::info member) {
            return is_door(member) && !door_takes_proof(member, proof);
        });
    return stray == std::meta::info{};
}

// The refusal of a plain private part that holds plain state (the plain state
// of a synchronized class).
template <std::meta::info Class, std::meta::info Part, std::meta::info State>
consteval bool refuse_plain_state_part() {
    static_assert(Class == std::meta::info{},
                  "transfer: a class states synchronized{}, and a plain private part of it holds a mutable member "
                  "that two threads cannot write, such as the lend count of an owning sum, or a cell that states "
                  "handoff_cell{} with a value that is not Sendable.  A const door of the class writes such a member "
                  "with no proof, and a cell hands its value to a second thread, so two threads race on it.  Hold "
                  "the part in a ProofCell of fixy/handle/ProofCell.h, whose doors take the proof of one thread, "
                  "give the member a type that two threads can write, or hand only Sendable values (the plain state "
                  "of a synchronized class of foundation/Transfer.h).  The next three messages name the class, the "
                  "part, and the class that holds the member or the cell");
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Class));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Part));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(State));
    return false;
}

template <std::meta::info Class, std::meta::info Part, std::meta::info State>
inline constexpr bool plain_state_part_refusal = refuse_plain_state_part<Class, Part, State>();

// Stops the build at the first plain private part of the class that holds
// plain state, unless the class is a cell of one proven value.  The parts of
// one class share the list of the classes that the walk entered: a class that
// an earlier part reached holds no plain state, or the build has stopped.
consteval void check_plain_state(std::meta::info type, std::meta::info part, std::meta::info part_type,
                                 GoalList& entered) {
    const std::meta::info state = plain_state_in(part_type, plain_state_walk_depth, entered);
    if (state == std::meta::info{} || is_proof_cell(type)) return;
    const std::meta::info arguments[] = {std::meta::reflect_constant(type), std::meta::reflect_constant(part),
                                         std::meta::reflect_constant(state)};
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^plain_state_part_refusal, arguments)));
}

// The check of the plain state of each private part that the class holds by
// value and that is not mutable.  A part that two threads can write holds no
// plain mutable state, so the walk asks no shared write of the part.
consteval bool check_plain_state_of(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    GoalList entered;
    for (const refl::TypeNode& part : refl::member_components_of(refl::TypeNode{type, true})) {
        if (part.member == std::meta::info{} || !std::meta::is_private(part.member) || part.is_mutable
            || !part.is_held_by_value) {
            continue;
        }
        check_plain_state(type, part.member, part.type, entered);
    }
    return true;
}

// The check of the plain state of one class, one time in a translation unit.
// The check of the statement runs at each read of the shared write of the
// class, and the variable keeps the walk to one run.
template <std::meta::info Class>
inline constexpr bool plain_state_checked = check_plain_state_of(Class);

consteval void check_synchronized_statement(std::meta::info type, GoalList& open) {
    namespace refl = ::foundation::reflect;
    std::meta::info plain{};
    const std::meta::info checked[] = {std::meta::reflect_constant(type)};
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^plain_state_checked, checked)));
    for (const refl::TypeNode& part : refl::member_components_of(refl::TypeNode{type, true})) {
        // A node of a base names no member.  Each base, private or not, is
        // Synchronized, so a base that two threads cannot write refuses.
        if (part.member == std::meta::info{}) {
            if (!is_shared_writable(part.type, Property::Send, open, Reach::BaseSubobject)) {
                refuse_synchronized_part(type, part.type);
            }
            continue;
        }
        // A member that is a reference is not held by value.  No write
        // reaches a const member, so a read is all it must allow.
        if (std::meta::is_private(part.member)) {
            // A const door writes a mutable member (the doors of a
            // synchronized class).  The first plain member is enough for the
            // check of the doors.  Each plain member that the class holds by
            // value has the check of its plain state.
            if (part.is_mutable) {
                if (!part.is_held_by_value || !is_shared_writable(part.type, Property::Send, open)) {
                    const std::meta::info arguments[] = {std::meta::reflect_constant(type),
                                                         std::meta::reflect_constant(part.member)};
                    static_cast<void>(
                        std::meta::extract<bool>(std::meta::substitute(^^mutable_part_refusal, arguments)));
                }
                continue;
            }
            if (plain != std::meta::info{}) continue;
            const bool holds_write =
                part.is_held_by_value
                && (part.was_const ? first_refusal_in(part.type, Property::Share, open) == std::meta::info{}
                                   : is_shared_writable(part.type, Property::Send, open));
            if (!holds_write) plain = part.member;
            continue;
        }
        const bool holds_write =
            part.is_held_by_value
            && (part.was_const ? first_refusal_in(part.type, Property::Share, open) == std::meta::info{}
                               : is_shared_writable(part.type, Property::Send, open));
        if (!holds_write) refuse_synchronized_part(type, part.member);
    }
    if (plain != std::meta::info{}) check_synchronized_doors(type, plain);
}

// The goal that rule 1 asks of a reference to the type of the node, for the
// property.  A reference to const asks Shareable of the target.  A reference
// to a target that is not const holds when two threads can write the target,
// and refuses otherwise.  For SendableBeside, each reference holds only when
// two threads can write the target (the value beside its sender).  For
// SendableOwned, each reference refuses (the value that outlives its sender).
// open is the list of first_refusal_in.
struct ReferenceAnswer {
    bool is_refused = false;
    Goal next{};
    bool has_next = false;
};

[[nodiscard]] consteval ReferenceAnswer answer_reference(::foundation::reflect::TypeNode target, Property property,
                                                         GoalList& open) {
    if (property == Property::SendOwned) return ReferenceAnswer{.is_refused = true};
    if (property == Property::SendBeside) {
        return ReferenceAnswer{.is_refused = !is_shared_writable(target.type, Property::SendBeside, open)};
    }
    if (target.was_const) {
        return ReferenceAnswer{.is_refused = false, .next = Goal{target.type, Property::Share}, .has_next = true};
    }
    return ReferenceAnswer{.is_refused = !is_shared_writable(target.type, Property::Send, open)};
}

// True for a borrow of one object with the brand of static storage, such as the Ref
// that ref_of_static of foundation/core/Ref.h gives (the object of the process).  The
// brand is the second type argument of the class, and the walk trusts it only on a
// class of the base.
[[nodiscard]] consteval bool lends_from_process(std::meta::info borrow) {
    namespace refl = ::foundation::reflect;
    if (!std::meta::has_template_arguments(borrow) || !refl::is_class_of_the_base_(borrow)) return false;
    const refl::TypeNodeList arguments = refl::argument_components_of(refl::TypeNode{borrow, true});
    if (arguments.size() < 2) return false;
    const refl::TypeNode& brand = *(arguments.begin() + 1);
    return !brand.is_value_argument
        && std::meta::dealias(std::meta::remove_cv(brand.type)) == ^^::foundation::core::StaticStorageBrand;
}

// What a walk of first_reached_class keeps of the const on the way to a class.
enum class ConstPaths : unsigned char {
    // Nothing: each goal has the property Send.
    Dropped = 0,
    // A goal has the property Share when the root gives only const access to it, and else
    // Send.
    Kept = 1,
};

// The property of a node that a goal of the property holder leads to (ConstPaths::Kept).
// A reference gives the access of its target.  A member that is mutable is not const in
// a const object.  A member that is const is const in each object.
[[nodiscard]] consteval Property access_of(::foundation::reflect::TypeNode const& node, Property holder) {
    if (node.is_mutable) return Property::Send;
    if (node.was_const) return Property::Share;
    return node.was_reference ? Property::Send : holder;
}

// Puts each type argument that a mark names as an object of the class on the list: an
// owned position of by_arguments, and the payload of a cell.  With ConstPaths::Kept, only
// an argument that is const itself has the property Share.  The owner can keep its object
// behind a pointer, and a read of a cell gives a copy of the payload, which is not const.
consteval void push_owned_objects(std::meta::info type, GoalList& pending, ConstPaths paths = ConstPaths::Dropped) {
    if (!std::meta::has_template_arguments(type)) return;
    const StatedMarks marks{type};
    for (const ::foundation::reflect::TypeNode& argument : owned_argument_nodes(type, marks.owned())) {
        const bool is_kept_const = paths == ConstPaths::Kept && argument.was_const;
        pending.push(Goal{argument.type, is_kept_const ? Property::Share : Property::Send});
    }
    if (marks.has(^^payload_cell) && payload_of_cell(type) != std::meta::info{}) {
        pending.push(Goal{payload_of_cell(type)});
    }
}

// True for a class of the base whose const object gives only const access to the target of
// the borrow (rule 1): it states refers_deep{}, and its target is const or no copy comes
// from a const object.
[[nodiscard]] consteval bool keeps_const_of_target(std::meta::info type) {
    if (!states(type, ^^refers_deep) || !::foundation::reflect::is_class_of_the_base_(type)) return false;
    const BorrowTarget target = borrow_target_of(type);
    if (!target.is_found) return false;
    return target.node.was_const
        || (!std::meta::is_copy_constructible_type(type) && !std::meta::is_copy_assignable_type(type));
}

// Puts the parts of the class of the goal on the list: each base and each member, each
// type argument that is an object of the class (push_owned_objects), and the target of a
// borrow.  Each other type argument can name no object, as the proof type of the doors
// of a transaction log does.  A const borrow of keeps_const_of_target gives its target
// alone, because its pointer names the same object.
consteval void push_held_parts(Goal holder, GoalList& pending, ConstPaths paths = ConstPaths::Dropped) {
    namespace refl = ::foundation::reflect;
    const bool keeps_const = paths == ConstPaths::Kept;
    if (holder.property == Property::Share && keeps_const && keeps_const_of_target(holder.type)) {
        pending.push(Goal{borrow_target_of(holder.type).node.type, Property::Share});
        return;
    }
    for (const refl::TypeNode& part : refl::member_components_of(refl::TypeNode{holder.type, true})) {
        pending.push(Goal{part.type, keeps_const ? access_of(part, holder.property) : Property::Send, reach_of(part)});
    }
    // A class with no annotation owns no argument and is no borrow.
    if (!::foundation::reflect::has_annotations(holder.type)) return;
    push_owned_objects(holder.type, pending, paths);
    const BorrowTarget target = borrow_target_of(holder.type);
    if (!target.is_found) return;
    pending.push(Goal{target.node.type, keeps_const ? access_of(target.node, Property::Send) : Property::Send});
}

// The answer of a walk that reads each class.
[[nodiscard]] consteval bool passes_none(std::meta::info /*type*/) { return false; }

// The first class that is_sought admits and that a goal of the list reaches, or a
// null reflection.  The walk honors no statement: it reads each base, each member,
// the target of a reference and of a pointer, the element of an array and each type
// argument that a mark names as an object (push_held_parts), at each depth, so a
// part of another class that states sendable{} counts too.  A class that is only
// declared shows no part, and is_sought gets it too.  Limit: a class that keeps a
// value of its type argument in raw bytes and states no mark of an owner hides that
// argument from the walk.  The fail-closed test of such storage (holds_raw_words_ of
// foundation/core/TypeParts.h) is in a higher layer, which this header cannot
// include.  The walk also follows one pointer of each goal, so what a pointer to a
// pointer or an array of pointers names stays hidden.
// Outside the base such storage and such pointers are findings of the rule quarantine.
// The walk reads no class that is_passed admits, and no part of it.  paths tells
// whether each goal keeps the const of its way (ConstPaths).  Then a class can have two
// goals, and a goal of the property Send answers the one of Share too.
// Complexity: linear in the distinct types that the walk reaches, times the
// scan of the visited list.
[[nodiscard]] consteval std::meta::info first_reached_class(GoalList& pending, bool (*is_sought)(Goal goal),
                                                            bool (*is_passed)(std::meta::info type) = &passes_none,
                                                            ConstPaths paths = ConstPaths::Dropped) {
    namespace refl = ::foundation::reflect;
    GoalList visited;
    while (!pending.is_empty()) {
        Goal goal = pending.pop();
        std::meta::info type = refl::bare_type(goal.type);
        if (std::meta::is_pointer_type(type)) {
            const std::meta::info pointee = std::meta::remove_pointer(type);
            if (paths == ConstPaths::Kept) {
                goal.property = std::meta::is_const_type(pointee) ? Property::Share : Property::Send;
            }
            type = refl::bare_type(pointee);
        }
        if (std::meta::is_array_type(type)) type = refl::bare_type(std::meta::remove_all_extents(type));
        goal.type = type;
        if (!is_class_or_union(type)) continue;
        if (goal.property == Property::Share && visited.holds(Goal{type, Property::Send, goal.reach})) continue;
        const GoalList::Left left = visited.enter(goal);
        if (left == GoalList::Left::Nothing) continue;
        // Rule 9, before each answer for the class itself.
        if (std::meta::is_complete_type(type)) push_family_members(goal, pending);
        if (left == GoalList::Left::Family || is_passed(type)) continue;
        if (is_sought(goal)) return type;
        if (std::meta::is_complete_type(type)) push_held_parts(goal, pending, paths);
    }
    return std::meta::info{};
}

// The first class that states thread_bound{} and that a part of the root
// reaches, or a null reflection (the check of a statement of sendable{}).
// Complexity: the walk of first_reached_class.
[[nodiscard]] consteval std::meta::info first_bound_part(std::meta::info root) {
    GoalList pending;
    push_held_parts(Goal{root}, pending);
    return first_reached_class(pending, [](Goal goal) consteval {
        return std::meta::is_complete_type(goal.type) && states(goal.type, ^^thread_bound);
    });
}

// True for a class that a thread can wait on, because a second thread can write
// it: a cell of a payload, such as an Atomic, and a class that states
// synchronized{}, such as a channel.  A class that hides what it reaches counts
// too: a class that is only declared, and a borrow that names no target, such as
// the erased address of a CallRef.
[[nodiscard]] consteval bool is_shared_cell(std::meta::info type) {
    if (!std::meta::is_complete_type(type)) return true;
    if (states(type, ^^synchronized) || states(type, ^^payload_cell)) return true;
    const bool is_borrow = states(type, ^^refers) || states(type, ^^refers_unique) || states(type, ^^refers_deep);
    return is_borrow && !borrow_target_of(type).is_found;
}

// True when a const object of the complete class gives access that is not const to an
// object behind it: a part that the class holds by value is a reference, a pointer or a
// borrow of a target that is not const, or a borrow that names no target.  A borrow of
// keeps_const_of_target leads nowhere, and a pointer to a function names code.
// Complexity: linear in the distinct types of the parts that the class holds by value,
// times the scan of the visited list.
[[nodiscard]] consteval bool leads_out_of_const(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    GoalList pending;
    GoalList visited;
    pending.push(Goal{type});
    while (!pending.is_empty()) {
        const Goal holder = pending.pop();
        if (visited.enter(holder) == GoalList::Left::Nothing) continue;
        for (const refl::TypeNode& part : refl::member_components_of(refl::TypeNode{holder.type, true})) {
            const std::meta::info element = refl::bare_type(std::meta::remove_all_extents(part.type));
            const bool is_pointer = std::meta::is_pointer_type(element);
            if (part.was_reference || is_pointer) {
                const std::meta::info target = is_pointer ? std::meta::remove_pointer(element) : element;
                const bool is_const = is_pointer ? std::meta::is_const_type(target) : part.was_const;
                if (!is_const && !std::meta::is_function_type(target)) return true;
                continue;
            }
            if (!is_class_or_union(element) || keeps_const_of_target(element)) continue;
            const bool is_borrow =
                states(element, ^^refers) || states(element, ^^refers_unique) || states(element, ^^refers_deep);
            if (is_borrow && !borrow_target_of(element).node.was_const) return true;
            pending.push(Goal{element});
        }
    }
    return false;
}

// True when a part of the complete class reaches a shared cell (is_shared_cell).
// Complexity: the walk of first_reached_class.
[[nodiscard]] consteval bool shows_shared_cell(std::meta::info type) {
    GoalList pending;
    push_held_parts(Goal{type}, pending);
    const std::meta::info cell =
        first_reached_class(pending, [](Goal goal) consteval { return is_shared_cell(goal.type); });
    return cell != std::meta::info{};
}

// True for a shared cell that a body can write through the access of the goal
// (first_writable_cell).  An access that is not const writes each shared cell.  A const
// function writes a mutable member, which the walk reaches with the property Send, or an
// object to which its own object leads (leads_out_of_const).  The bytes of a payload cell
// lie in the cell itself, so const protects them.  A class that states synchronized{} and
// shows no cell hides the place that two threads write, as a number that names it does.
// Such a class, a class that is only declared and a borrow that names no target count as
// cells that a body can write.  So does a class that states lends_no_wait{}, because a body
// writes it through const: it adds its progress, or it runs a loop.
[[nodiscard]] consteval bool is_writable_cell(Goal goal) {
    if (!is_shared_cell(goal.type)) return false;
    if (goal.property != Property::Share || !std::meta::is_complete_type(goal.type)) return true;
    if (states(goal.type, ^^payload_cell)) return false;
    if (!states(goal.type, ^^synchronized) || states(goal.type, ^^lends_no_wait)) return true;
    return leads_out_of_const(goal.type) || !shows_shared_cell(goal.type);
}

// This function has no constant definition, so a call to it stops the constant
// evaluation, and the diagnostic names the fault.
void a_class_outside_the_base_states_lends_no_wait() noexcept;

// True for a class of the base that states lends_no_wait{}.
[[nodiscard]] consteval bool is_no_wait_class(std::meta::info type) {
    if (!std::meta::is_complete_type(type) || !states(type, ^^lends_no_wait)) return false;
    if (!::foundation::reflect::is_class_of_the_base_(type)) a_class_outside_the_base_states_lends_no_wait();
    return true;
}

// The refusal of a statement of sendable{} over a part that reaches a class
// that states thread_bound{} (check_sendable_statement).  Its three messages
// give the rule, the class and the bound class.
template <std::meta::info Class, std::meta::info Part>
consteval bool refuse_sendable_statement() {
    static_assert(Class == std::meta::info{},
                  "transfer: a class states sendable{}, but a part of it reaches a class that states "
                  "thread_bound{}, which belongs to one owner thread.  The statement would move that object to "
                  "another thread with no door.  Remove the statement, or keep the bound object out of the class "
                  "(the annotations of foundation/Transfer.h).  The next two messages name the class and the bound "
                  "class");
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Class));
    static_assert(Class == std::meta::info{}, std::meta::display_string_of(Part));
    return false;
}

template <std::meta::info Class, std::meta::info Part>
inline constexpr bool sendable_statement_refusal = refuse_sendable_statement<Class, Part>();

// Stops the build when a class that states sendable{} has a part that reaches
// a class that states thread_bound{} (rule 5).  The diagnostic names the class
// and the bound class.  Complexity: the walk of first_bound_part.
consteval void check_sendable_statement(std::meta::info type) {
    const std::meta::info bound = first_bound_part(type);
    if (bound == std::meta::info{}) return;
    const std::meta::info arguments[] = {std::meta::reflect_constant(type), std::meta::reflect_constant(bound)};
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^sendable_statement_refusal, arguments)));
}

// The predicate of the four properties on the walk engine of foundation/core/TypeWalk.h (the
// rules).  A hit is the first type that refuses, in the order of the engine, and refused
// names it.
//
// A node is a goal.  Its region is the property, and each property has a region.  may_read is
// true for a goal of a part, and false for a goal of a tag or of a base subobject (Reach).
// The engine then reads a class again when a part comes after a tag, because only a part asks
// for the member classes of a family (rule 9), and only a part that is declared and not
// defined asks for a statement.  So the rule itself asks whether the class is complete.
//
// The list of the engine takes no scalar and no vector type, so lists_refused judges each
// type that is no class before the list (rules 2, 3 and 4).
class TransferRefusal {
public:
    using Walk = ::foundation::core::detail::TypeWalk;
    using Node = ::foundation::core::detail::WalkNode;
    using Region = ::foundation::core::detail::WalkRegion;

    // open is the list of first_refusal_in.
    consteval explicit TransferRefusal(GoalList& open) noexcept : open_{&open} {}

    [[nodiscard]] consteval std::meta::info refused() const noexcept { return refused_; }

    // Judges the type of the goal when it is no class, and lists it when it is one.  True when
    // the type refuses.
    [[nodiscard]] consteval bool lists_refused(Walk& walk, Goal goal) {
        std::meta::info bare = ::foundation::reflect::bare_type(goal.type);
        // Rule 4.
        if (std::meta::is_array_type(bare)) {
            bare = ::foundation::reflect::bare_type(std::meta::remove_all_extents(bare));
            goal.reach = Reach::Part;
        }
        if (is_class_or_union(bare)) {
            walk.push(Node{bare, std::meta::info{}, region_of_(goal.property), goal.reach == Reach::Part});
            return false;
        }
        // Rule 2.
        if (std::meta::is_arithmetic_type(bare) || std::meta::is_enum_type(bare)
            || std::meta::is_null_pointer_type(bare) || std::meta::is_member_pointer_type(bare)
            || std::meta::is_function_type(bare) || std::meta::is_void_type(bare)) {
            return false;
        }
        if (std::meta::is_pointer_type(bare) && std::meta::is_function_type(std::meta::remove_pointer(bare))) {
            return false;
        }
        // Rule 3, and each type that no rule names, such as a vector type.
        return refuse_(bare);
    }

    // Lists the goal that rule 1 asks of a reference to the node.  True when the reference
    // refuses, and then holder answers for it.
    [[nodiscard]] consteval bool refuses_reference(Walk& walk, ::foundation::reflect::TypeNode const& target,
                                                   Property property, std::meta::info holder) {
        const ReferenceAnswer answer = answer_reference(target, property, *open_);
        if (answer.is_refused) return refuse_(holder);
        return answer.has_next && lists_refused(walk, answer.next);
    }

    [[nodiscard]] consteval bool visit(Walk& walk, Node const& node) { return (*this)(walk, node); }

    // The rule of one class.  It is an operator for the analysis of the walk units, as the one
    // of SharedWriteRefusal is.
    [[nodiscard]] consteval bool operator()(Walk& walk, Node const& node) {
        const std::meta::info type = node.type;
        const Property property = property_of_(node.region);
        if (!std::meta::is_complete_type(type)) return node.may_read && !is_stated(type, property) && refuse_(type);
        // Rule 9, before each statement of the class, because no statement of a base tells of
        // its member classes.
        if (node.may_read && states_a_family(type)) {
            for (const ::foundation::reflect::TypeNode& member : ::foundation::core::detail::family_members_of_(type)) {
                if (lists_refused(walk, Goal{member.type, property})) return true;
            }
        }
        // Rule 5.  A class of one owner thread moves to no other thread.
        const StatedMarks marks{type};
        if (marks.has(refusing_annotation(property))) return refuse_(type);
        if (property != Property::Share && marks.has(^^thread_bound)) return refuse_(type);
        // A cell of a payload holds each property when its payload moves.
        if (marks.has(^^payload_cell)) {
            const std::meta::info payload = payload_of_cell(type);
            if (payload == std::meta::info{}) return refuse_(type);
            return lists_refused(walk, Goal{payload, property == Property::Share ? Property::Send : property});
        }
        // A statement of the shared write states the read of two threads too, and the check
        // reads it (the annotations).
        if (property == Property::Share && marks.has(^^synchronized)) {
            check_synchronized_statement(type, *open_);
            return false;
        }
        if (marks.has(stating_annotation(property))) {
            // A statement of sendable{} moves no part that belongs to one owner thread, and the
            // check of the statement reads each part.
            if (property != Property::Share) check_sendable_statement(type);
            return false;
        }
        if (marks.has(^^refers)) return refuses_borrow_(walk, type, property, marks);
        if (marks.has(^^refers_unique)) return refuses_one_writer_(walk, type, property);
        if (marks.has(^^refers_deep)) return refuses_deep_borrow_(walk, type, property);
        // Rule 6.  A class of the base holds an object of each argument that it owns, and no
        // value of its other arguments.  Outside the base the mark gives nothing, and rule 8
        // reads the members.
        const OwnedArguments owned = marks.owned();
        if (owned.is_stated() && ::foundation::reflect::is_class_of_the_base_(type)) {
            return refuses_owned_(walk, type, property, owned);
        }
        return refuses_parts_(walk, type, property);
    }

    // Rule 7.  A class whose state reflection does not show holds state that the walk cannot
    // read.
    consteval void on_unreadable(Node const& node) { refused_ = node.type; }

private:
    [[nodiscard]] consteval bool refuse_(std::meta::info type) {
        refused_ = type;
        return true;
    }

    // The region of a property has its number.  The check file pins the two enumerations.
    [[nodiscard]] static consteval Region region_of_(Property property) {
        return Region{static_cast<unsigned char>(property)};
    }
    [[nodiscard]] static consteval Property property_of_(Region region) {
        return Property{static_cast<unsigned char>(region)};
    }

    // Rule 1, a class that refers to the object of its target, the type that its statement
    // names or else its first type argument (borrow_target_of).
    [[nodiscard]] consteval bool refuses_borrow_(Walk& walk, std::meta::info type, Property property,
                                                 StatedMarks const& marks) {
        const BorrowTarget target = borrow_target_of(type);
        if (!target.is_found) return refuse_(type);
        const bool asks_its_life = property == Property::SendBeside || property == Property::SendOwned;
        if (!asks_its_life || !marks.has(^^names_one_object) || !lends_from_process(type)) {
            return refuses_reference(walk, target.node, property, type);
        }
        // The object of the process.  A target that is not const is one that two threads can
        // write, and each value in a cell of it holds the property.  A const target is an object
        // that no thread writes, so two threads can read it, and each part of it holds the
        // property too.
        if (!target.node.was_const) return !is_shared_writable(target.node.type, property, *open_) && refuse_(type);
        return lists_refused(walk, Goal{target.node.type, Property::Share})
            || lists_refused(walk, Goal{target.node.type, property});
    }

    // Rule 1, a class that is the one writer of the object of its target.  A value moves with its
    // target, and a read through a reference to const of it can still write the target.
    [[nodiscard]] consteval bool refuses_one_writer_(Walk& walk, std::meta::info type, Property property) {
        const BorrowTarget borrowed = borrow_target_of(type);
        // The target can end before the value (the value that outlives its sender).
        if (!borrowed.is_found || property == Property::SendOwned) return refuse_(type);
        if (property == Property::Send) return lists_refused(walk, Goal{borrowed.node.type, Property::Send});
        // Beside its sender, the target is also the sender's (the value beside its sender).
        const Property moved = property == Property::SendBeside ? Property::SendBeside : Property::Send;
        return !is_shared_writable(borrowed.node.type, moved, *open_) && refuse_(type);
    }

    // Rule 1, a class that refers to the object of its target, and that gives only const access
    // to it through a const object.  A copy of a const object would give a writer, so such a class
    // refuses, unless its statement names a const target.
    [[nodiscard]] consteval bool refuses_deep_borrow_(Walk& walk, std::meta::info type, Property property) {
        const BorrowTarget borrowed = borrow_target_of(type);
        if (!borrowed.is_found) return refuse_(type);
        const bool copies_from_const =
            std::meta::is_copy_constructible_type(type) || std::meta::is_copy_assignable_type(type);
        if (copies_from_const && !(borrowed.is_stated && borrowed.node.was_const)) return refuse_(type);
        if (property == Property::Share) return lists_refused(walk, Goal{borrowed.node.type, Property::Share});
        return refuses_reference(walk, borrowed.node, property, type);
    }

    // Rule 6.
    [[nodiscard]] consteval bool refuses_owned_(Walk& walk, std::meta::info type, Property property,
                                                OwnedArguments owned) {
        if (!std::meta::has_template_arguments(type)) return refuse_(type);
        for (const ::foundation::reflect::TypeNode& argument : owned_argument_nodes(type, owned)) {
            const bool is_refused = argument.was_reference ? refuses_reference(walk, argument, property, type)
                                                           : lists_refused(walk, Goal{argument.type, property});
            if (is_refused) return true;
        }
        return false;
    }

    // Rules 7 and 8.  A member that is a reference is not held by value, and its node is its
    // target.  The type of a value argument names no state of an object, so it asks nothing.
    [[nodiscard]] consteval bool refuses_parts_(Walk& walk, std::meta::info type, Property property) {
        namespace refl = ::foundation::reflect;
        const refl::TypeNodeList parts = walk.direct_parts(Node{type, std::meta::info{}, region_of_(property), true});
        for (const refl::TypeNode& part : parts) {
            if (!part.is_held_by_value) {
                if (refuses_reference(walk, part, property, type)) return true;
                continue;
            }
            if (property == Property::Share && part.is_mutable
                && !is_shared_writable(part.type, Property::Send, *open_)) {
                return refuse_(type);
            }
            if (lists_refused(walk, Goal{part.type, property, reach_of(part)})) return true;
        }
        if (!std::meta::has_template_arguments(type)) return false;
        for (const refl::TypeNode& argument : refl::argument_components_of(refl::TypeNode{type, true})) {
            if (argument.is_value_argument) continue;
            const bool is_refused = argument.was_reference
                                      ? refuses_reference(walk, argument, property, type)
                                      : lists_refused(walk, Goal{argument.type, property, Reach::Tag});
            if (is_refused) return true;
        }
        return false;
    }

    GoalList* open_ = nullptr;
    std::meta::info refused_{};
};

// One walk of TransferRefusal from the root.  Each part below the root is bare, and its node
// tells whether it was a reference, so only the root can be one here (rule 1).  Complexity:
// linear in the number of distinct goals, times the scan of the list.
[[nodiscard]] consteval std::meta::info first_refusal_in(std::meta::info root, Property property, GoalList& open) {
    namespace engine = ::foundation::core::detail;
    const std::meta::info declared_root = std::meta::dealias(root);
    TransferRefusal predicate{open};
    engine::TypeWalk walk{declared_root, engine::unread_class_rule_v<TransferRefusal>};
    const bool is_refused =
        std::meta::is_reference_type(declared_root)
            ? predicate.refuses_reference(walk, ::foundation::reflect::node_reached_indirectly(declared_root), property,
                                          declared_root)
            : predicate.lists_refused(walk, Goal{declared_root, property});
    if (!is_refused && !engine::drain_walk_(walk, predicate)) return std::meta::info{};
    // A walk that stopped at the bound of the engine names no part, and it gives no property.
    return predicate.refused() == std::meta::info{} ? declared_root : predicate.refused();
}

}  // namespace detail

// The first type that refuses the property, or a null reflection when the
// root holds it (the rules).  The root must be complete.  Complexity: linear
// in the number of distinct goals, times the scan of the visited list.
[[nodiscard]] consteval std::meta::info first_refusal(std::meta::info root, Property property) {
    detail::GoalList open;
    return detail::first_refusal_in(root, property, open);
}

[[nodiscard]] consteval bool holds(std::meta::info type, Property property) {
    return first_refusal(type, property) == std::meta::info{};
}

// True when two threads can write one object of the type through a reference
// that is not const at the same time (the shared write).
[[nodiscard]] consteval bool is_synchronized(std::meta::info type) { return detail::is_shared_writable(type); }

// True when the class has a statement of its facts and its definition holds
// each property that the statement gives (the opaque types).  The file that
// defines a class with a statement asserts it beside the definition.  A
// property that the statement does not give asks nothing, so a statement can
// give less than the definition holds.  The walk answers SendableBeside and
// SendableOwned of a declared class with is_sendable, so a statement of
// is_sendable asks the three of the definition.  The class must be complete.
[[nodiscard]] consteval bool holds_its_statement(std::meta::info type) {
    const opaque_facts statement = detail::statement_of(type);
    if (statement.type == std::meta::info{} || !std::meta::is_complete_type(std::meta::dealias(type))) return false;
    if (statement.is_sendable && !holds(type, Property::Send)) return false;
    if (statement.is_sendable && !holds(type, Property::SendBeside)) return false;
    if (statement.is_sendable && !holds(type, Property::SendOwned)) return false;
    if (statement.is_shareable && !holds(type, Property::Share)) return false;
    if (statement.is_synchronized && !is_synchronized(type)) return false;
    return true;
}

// The first type that two threads cannot write at the same time, or a null
// reflection when the type is Synchronized (the shared write).  A message
// names the part that refuses with it.
[[nodiscard]] consteval std::meta::info first_synchronized_refusal(std::meta::info type) {
    detail::GoalList open;
    return detail::first_shared_write_refusal(type, Property::Send, open);
}

// The first type that is not SynchronizedBeside, or a null reflection when the
// type is (the value beside its sender).
[[nodiscard]] consteval std::meta::info first_synchronized_beside_refusal(std::meta::info type) {
    detail::GoalList open;
    return detail::first_shared_write_refusal(type, Property::SendBeside, open);
}

// Whether a body holds the tag of Nondet, which the doors of a class with the mark
// lends_no_wait{} ask before they show what another thread did.
enum class NondetTag : unsigned char {
    Absent = 0,
    Held = 1,
};

// The first class that two threads can write at the same time and that a value of the
// type reaches, or a null reflection (is_shared_cell).  The value reaches the objects
// that it owns, the targets of its borrows and the type itself, at each depth.  With no
// tag of Nondet, the walk passes a class that states lends_no_wait{}.  An
// object of static storage, a file, a socket and other state of the kernel are no part
// of a type, so the walk does not see them.  Complexity: the walk of
// first_reached_class.
[[nodiscard]] consteval std::meta::info first_shared_cell(std::meta::info type, NondetTag tag) {
    detail::GoalList pending;
    pending.push(detail::Goal{type});
    return detail::first_reached_class(
        pending, [](detail::Goal goal) consteval { return detail::is_shared_cell(goal.type); },
        tag == NondetTag::Absent ? &detail::is_no_wait_class : &detail::passes_none);
}

// The first class of first_shared_cell that the holder of a value of the type can write,
// or a null reflection (is_writable_cell).  The type can be a reference, a pointer or a
// const type, which give the access to their object.  A cell that the value reaches only
// through const takes no write from its holder, because each door of the base that
// writes a cell needs an object that is not const, and no code of the tree casts const
// away.
//
// Limit, beside those of first_shared_cell: a number that names an object outside of its
// class, as an index of a static table does, hides that object.  So a class of the base
// that names a shared cell by a number states synchronized{} (SlotOffset of
// foundation/SlotCell.h).  Complexity: the walk of first_reached_class, one time more for
// each class that states synchronized{} and that the value reaches through const.
[[nodiscard]] consteval std::meta::info first_writable_cell(std::meta::info type, NondetTag tag) {
    const ::foundation::reflect::TypeNode root = ::foundation::reflect::node_reached_indirectly(type);
    detail::GoalList pending;
    pending.push(detail::Goal{root.type, detail::access_of(root, Property::Send)});
    return detail::first_reached_class(pending, &detail::is_writable_cell,
                                       tag == NondetTag::Absent ? &detail::is_no_wait_class : &detail::passes_none,
                                       detail::ConstPaths::Kept);
}

// True when a value of the type reaches a class that states parks_its_caller{}, by value
// or by a borrow and at each depth.  Complexity: the walk of first_reached_class.
[[nodiscard]] consteval bool reaches_parking_door(std::meta::info type) {
    detail::GoalList pending;
    pending.push(detail::Goal{type});
    return detail::first_reached_class(pending,
                                       [](detail::Goal goal) consteval {
                                           return std::meta::is_complete_type(goal.type)
                                               && detail::states(goal.type, ^^parks_its_caller);
                                       })
        != std::meta::info{};
}

// No value of the types reaches a door that parks its caller (parks_its_caller).
template <class... Reached>
concept ReachesNoParkingDoor = (!reaches_parking_door(^^Reached) && ...);

// A value of T can move to another thread.
template <class T>
concept Sendable = holds(^^T, Property::Send);

// Two threads can read one object of T through a reference to const at the
// same time.
template <class T>
concept Shareable = holds(^^T, Property::Share);

// A value of T can move to a thread that runs while its sender runs on (the
// value beside its sender).
template <class T>
concept SendableBeside = holds(^^T, Property::SendBeside);

// A value of T holds no borrow of an object that ends, so it can move to a thread
// that uses it after its sender ends (the value that outlives its sender).
template <class T>
concept SendableOwned = holds(^^T, Property::SendOwned);

// Two threads can write one object of T through a reference that is not const
// at the same time.
template <class T>
concept Synchronized = is_synchronized(^^T);

// T is Synchronized, and each value that a cell or a const member of T gives is
// SendableBeside (the value beside its sender).
template <class T>
concept SynchronizedBeside = first_synchronized_beside_refusal(^^T) == std::meta::info{};

}  // namespace foundation::transfer

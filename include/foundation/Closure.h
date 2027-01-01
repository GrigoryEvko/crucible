#pragma once

// The facts of a callable class, and the check of a door against them.
//
// A door that takes a body, such as a fork, a spawn or a frame door, states
// a policy: where the body runs, how many times the door calls it, and if it
// calls one object from many threads.  check_closure compares the facts of
// the body with the policy of the door.  A refusal names the field, its type,
// the first part that refuses and the fix.  A door runs the check in a
// static_assert of its body, and the verdict is the message.
//
// Facts
//     closure_facts reads each data member of the class of the body, through
//     member_components_of of foundation/reflect/TypeComponents.h, the one
//     read of the members of a class.  The members of a lambda are its
//     capture fields, on a compiler that shows them (the sixth patch of GCC).
//     The kind of a field comes from its type:
//       OwnValue     T: the body owns a T, as [x], [y = e] and [*this] give
//       BorrowConst  T const& or T const*: the body reads a T of its caller
//       BorrowMut    T& or T*: the body can write a T of its caller
//     A pointer to a function is OwnValue.  The field of [this] is a pointer,
//     so [this] is a borrow, and the field of [*this] is the class.  A class
//     with state that the walk cannot read, such as a lambda with captures on
//     a compiler that shows no capture field, is unreadable.  A class with
//     more than max_capture_facts fields is unreadable too.
//
// Policy of a door (DoorPolicy)
//     crossing     SameThread: the body runs on the calling thread.
//                  SoleThread: one body runs on one other thread while the
//                  caller waits for it.
//                  ConcurrentThreads: sibling bodies or copies of one body run
//                  at the same time on other threads.
//                  Escapes: the body runs past the end of the frame of the
//                  call.
//                  BesideCaller: one body runs on another thread while the
//                  caller runs on at the same time, and the door joins it
//                  before it returns.
//                  JoinedHalves: the two halves of a join run at the same
//                  time, one on the caller and one on another thread, and
//                  the door checks each half alone.
//     calls        the QTT grade of the calls of one body object:
//                  One (exactly one call), AtMostOne (one call or none),
//                  Omega (many calls) or Zero (no call).
//     calls_one_object_concurrently
//                  the door calls one body object from many threads at the
//                  same time.
//     lends_runs   Exclusive for a door that lends each body a run that only
//                  this body writes, such as a parallel loop over the shards
//                  of a region.  Such a door takes the runs that its bodies
//                  read as inputs of its own, in reads().
//     read_runs    where such a door takes the runs that its bodies read:
//                  InReads for reads() of the door, InRunArgument for the run
//                  argument of a grain loop, which the range of each body
//                  holds, and InWindows for windows() of a loop of cuts.
//                  The text of a refusal names the place
//     stores       what the door does about a body that can store a borrow of
//                  its own frame in an object of its caller.  Refused:
//                  check_closure refuses the body (rule 11).  AskedByTheDoor:
//                  the door asks StoresNoBorrowOutside of
//                  foundation/core/CaptureStore.h itself, in a constraint or in
//                  an assertion, and that refusal gives the reason.
//                  ReachesNoCaller: no field names an object of the caller, as
//                  at a door that escapes (rule 4).  OpenToAProbe: the door of a
//                  probe of raw behavior refuses nothing, because a probe can
//                  store a borrow of an object of its caller on purpose.  Such a
//                  door takes the reason in words and a context that owns Test.
//                  The field has no preset answer: its initializer refuses, so a
//                  policy that does not state its answer does not compile
//     waits        what the door does about a body that can wait for a sibling
//                  body.  Open: the door gives each body a thread of its own, or
//                  it takes one body.  Refused: the door can run its bodies one
//                  after another on one thread, where such a wait never ends
//                  (rule 13)
//
// Rules (check_closure)
//     1. A body that owns a linear value (is_linear_type of
//        foundation/Linear.h) has the grade One, and each other body has the
//        grade Omega.  The door admits the body when the grade of the door is
//        below or equal to the grade of the body (QttSemiring::leq).  So a
//        linear body goes only to a door that calls it exactly one time.
//     2. A door on the calling thread asks nothing more, unless it calls one
//        object from many threads: then each field is Shareable.
//     3. A door on another thread refuses a body that it cannot read, and a
//        field that holds an execution context.  The door gives each body the
//        context of its own thread.
//     4. A door that escapes refuses each borrow of an object that ends: a borrow
//        field, and an owned value that holds a borrow (holds_borrow_ of
//        foundation/core/Choice.h) and is not SendableOwned.  So a body can hold
//        the Ref that ref_of_static gives for a const object of the process, or
//        for one that two threads can write, such as an Atomic.  A long life does
//        not prove that no thread writes, so the Ref of a plain object that code
//        can write is refused.  A cell that can hold a borrow of an object that
//        ends is refused too, so the body leaves no borrow of its own frame in the
//        process through such a Ref.  A reference field names no life, so it is
//        refused for an object of the process too.
//        The door also refuses an owned value that holds a scope brand, such as a
//        BrandedIndex (holds_scope_brand_ of foundation/core/ScopeMint.h).  The
//        brand tells a fact of one call, and the body runs after that call.
//     5. An OwnValue field is Sendable.  It is Shareable too when the door
//        calls one object from many threads.
//     6. A BorrowConst field is Shareable.
//     7. A BorrowMut field is Sendable at a SoleThread door, because no other
//        thread uses the object while the caller waits.  At each other door
//        it is Synchronized, because a second body can write the same object.
//     8. At a BesideCaller door, each borrow field is Synchronized, also a
//        BorrowConst field.  The caller runs at the same time as the body,
//        and it can write each object of its frame, also an object that the
//        body reads through a reference to const.  The check cannot see that
//        alias, so a read alone is not enough.  For the same reason, an
//        OwnValue field is SendableBeside there, not only Sendable: a value
//        that refers to an object of the frame, such as a View, refers only
//        to a Synchronized object.  A Synchronized object can hold a borrow of a
//        plain object, such as an Atomic of an Option of a Ref.  The body can
//        load that borrow and read the plain object while the caller writes it.
//        So the object of each borrow is SynchronizedBeside.
//     9. A door that lends exclusive runs (RunLoan::Exclusive) asks the facts
//        of rule 8 of each field.  A borrow of a plain object in the body can
//        name an element of a run that a second body writes while this body
//        reads it.  A run has no name in the type of a View, of a Ref or of a
//        reference, so the check cannot see that the two runs are apart.  The
//        door reads the runs of its inputs itself, and it knows each run that
//        it lends, so a body takes such a run from reads() of the door.
//    10. At a JoinedHalves door, an OwnValue field is SendableBeside, a
//        BorrowConst field is Shareable, and a BorrowMut field is
//        Synchronized.  The door checks each half alone, so two halves that
//        own two values that refer to one object, such as a ViewMut in one
//        half and a View in the other, each pass the rules of a body among
//        others.  SendableBeside refuses such a value, because the other half
//        can write the object that it refers to while this half reads it.
//    11. At a door whose policy says Refused, no field can keep a borrow of the
//        frame of the body, because that frame ends before the caller reads the
//        objects of the body again.  The answer is the walk of
//        foundation/core/CaptureStore.h for each field.  A body that the door
//        takes by a reference stays an object of the caller, which reads its
//        members and can call it again.  So the own members of it count too,
//        also the captures of a lambda, and only the mutable ones when the
//        reference is const.  The rule comes after the others, so a body that
//        another rule refuses keeps that reason.
//    12. At such a door, the body is no CallRef, and no field of it is one.  A
//        CallRef erases the type of its callable, so no check reads which
//        borrows that callable keeps.  The rule reads the body and its own
//        fields, and not the parts of a field.
//    13. At a door whose policy refuses a wait, no body can write an object that
//        two threads can write, by value or by a borrow and at each depth
//        (first_writable_cell of foundation/Transfer.h).  Such an object is an
//        Atomic, a channel or an end of one.  Each body of the door takes the rule,
//        so no body writes an object on which a sibling can wait.  So a body can
//        read such an object through const, as a stop flag that it takes as
//        std::as_const(flag).  Only a thread outside of the call can end a wait
//        there.  It is no wait of two siblings, and the order of the bodies does not
//        change it.  The rule reads types, so it also refuses a body that only adds
//        to an Atomic and never waits.  An owner on the heap names its elements by a
//        pointer that is not const, so a body takes the View of const of a HeapArray
//        of such objects, and not a reference to the array.
//        A class of the base that states lends_no_wait{} passes: a PoolHost, on
//        which a body runs a loop of its own, and a cell of foundation/Sharded.h, to
//        which a body adds its progress.  Their doors show what another thread did
//        only for the tag of Nondet.  So a body that has this tag gets no such pass.
//        One tag counts for the whole call: from a capture, from a context that the
//        door gives, or from an element that the door lends
//        (SiblingWaits::RefusedWithNondet).
//    14. At such a door, no element that the door lends gives a body such an object
//        to write that a second body reaches too (check_lent_element).  Each body
//        reads each element of an input and of the run of some segments, as const, so
//        only a cell that a const element still lets a body write counts there.
//        An element that one body writes is its own, with the cells inside it, so
//        only a cell behind a borrow counts.  No type tells that a const object is
//        no alias of such an element.  So when the written elements of a call hold a
//        cell, no capture, no element that each body reads and no borrow in a written
//        element leads to a cell, also not as const (check_written_element).
//     Limits of the rules 13 and 14: they do not see an object of static storage, a
//     file, a socket and other state of the kernel.  A body can wait on each of them.
//     A number that names an object of static storage, such as an index of a static
//     table, shows nothing of it.  The numbers of the slot blocks do: a SlotOffset and a
//     StaticSlotCell of foundation/SlotCell.h, the only ways to a cell there, state
//     synchronized{}.
//     The work that a body gives to a PoolHost takes rule 13 at its own doors
//     (join_half_policy and pool_grain_policy of fixy/concurrent/ErasedJob.h).
//     The properties are those of foundation/Transfer.h.
//
// Cost
//     The facts read the members of the class one time.  The check asks each
//     field only the one property that its kind and the crossing need, and it
//     reads the linearity of the body only for a door that does not call it
//     exactly one time.  A refusal builds its message one time, in the
//     verdict, and the static_assert of the door reads the verdict.  A pass
//     builds no message.

#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/lattices/QttSemiring.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/reflect/RefusalParts.h>
#include <foundation/reflect/StableIdentity.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>

namespace foundation::closure {

using ::foundation::algebra::lattices::QttGrade;

// The kind of a capture field (the facts).
enum class CaptureKind : unsigned char {
    OwnValue = 0,
    BorrowConst = 1,
    BorrowMut = 2,
};

// Where a door runs its body (the policy of a door).
enum class Crossing : unsigned char {
    SameThread = 0,
    SoleThread = 1,
    ConcurrentThreads = 2,
    Escapes = 3,
    BesideCaller = 4,
    JoinedHalves = 5,
};

// Which runs a door lends to its bodies (the policy of a door).
enum class RunLoan : unsigned char {
    // The door lends no run.
    None = 0,
    // The door lends each body a run that only this body writes.
    Exclusive = 1,
    // The door lends each body a run that no body writes.
    ReadOnly = 2,
};

// The place where a door that lends exclusive runs takes the runs that its
// bodies read, which the text of a refusal names.
enum class ReadRuns : unsigned char {
    // reads() of the door, such as mint_parallel_for.
    InReads = 0,
    // The run argument of the door, which the range of each body holds, such
    // as for_each_grain_range.
    InRunArgument = 1,
    // windows() of the door, which lends each body its part of each input,
    // such as for_each_cut.
    InWindows = 2,
};

// What a door does about a body that can store a borrow of its own frame in an
// object of its caller (the policy of a door).
enum class BodyStores : unsigned char {
    Refused = 0,
    AskedByTheDoor = 1,
    ReachesNoCaller = 2,
    OpenToAProbe = 3,
};

// What a door does about a body that can wait for a sibling body (the policy of a
// door).
enum class SiblingWaits : unsigned char {
    // Each body has a thread of its own, or the door takes one body.
    Open = 0,
    // The door can run its bodies one after another on one thread.
    Refused = 1,
    // The same, and the door gives its bodies the tag of Nondet, as a context does.
    RefusedWithNondet = 2,
};

// Which bodies of a door reach an element that the door lends (rule 14).
enum class LentTo : unsigned char {
    // Each body reads the element, such as an element of an input of a loop.
    EachBody = 0,
    // One body writes the element, such as an element of a shard.
    OneBody = 1,
};

// The initializer of the field stores of a policy that does not state its
// answer.  It ends the constant evaluation with its reason, and the compiler
// evaluates it only for such a policy.
[[noreturn]] consteval BodyStores refuse_unstated_stores(std::meta::info answers) {
    ::foundation::reflect::refuse_with_parts(
        {"DoorPolicy: a policy states in its field stores what the door does about a body that can store a borrow of "
         "its own frame in an object of its caller"},
        answers);
}

// The policy of a door (the policy of a door).
struct DoorPolicy {
    Crossing crossing = Crossing::SameThread;
    QttGrade calls = QttGrade::One;
    BodyStores stores = refuse_unstated_stores(^^BodyStores);
    bool calls_one_object_concurrently = false;
    // False for a door that does not ask the transfer facts of a field, as
    // the raw probe of fixy/os/ThreadTasks.h does.  Rules 1, 3 and 4 still
    // hold at such a door.
    bool asks_transfer_facts = true;
    RunLoan lends_runs = RunLoan::None;
    ReadRuns read_runs = ReadRuns::InReads;
    SiblingWaits waits = SiblingWaits::Open;
};

// The reason of a refusal (the rules).
enum class Refusal : unsigned char {
    None = 0,
    Unreadable = 1,
    LinearGrade = 2,
    CapturedContext = 3,
    Borrow = 4,
    NotSendable = 5,
    NotShareable = 6,
    NotSynchronized = 7,
    NotSendableBeside = 8,
    ScopeBrand = 9,
    KeepsBorrow = 10,
    NotSynchronizedBeside = 11,
    ErasedCall = 12,
    SharedCell = 13,
};

// The most fields that closure_facts reads.  A class with more is unreadable.
inline constexpr std::size_t max_capture_facts = 32;

// The facts of one field.  The target is the type of the field with the
// reference or the pointer removed, with no cv qualifier.
struct CaptureFact {
    std::meta::info field{};
    std::meta::info target{};
    CaptureKind kind = CaptureKind::OwnValue;
    bool is_context = false;
};

// The facts of one callable class (the facts).
class ClosureFacts {
public:
    [[nodiscard]] consteval std::meta::info type() const noexcept { return type_; }
    [[nodiscard]] consteval bool is_readable() const noexcept { return is_readable_; }
    [[nodiscard]] consteval std::size_t size() const noexcept { return size_; }
    [[nodiscard]] consteval const CaptureFact* begin() const noexcept { return fields_; }
    [[nodiscard]] consteval const CaptureFact* end() const noexcept { return fields_ + size_; }

private:
    friend consteval auto closure_facts(std::meta::info callable) -> ClosureFacts;

    std::meta::info type_{};
    bool is_readable_ = false;
    CaptureFact fields_[max_capture_facts]{};
    std::size_t size_ = 0;
};

namespace detail {

// The fact of one member node of the class.  A member that is a reference
// gives its referent, and a member that is a pointer to an object gives its
// pointee.
[[nodiscard]] consteval CaptureFact fact_of_member(::foundation::reflect::TypeNode node) {
    namespace refl = ::foundation::reflect;
    CaptureFact fact{};
    fact.field = node.member;
    fact.target = node.type;
    if (node.was_reference) {
        fact.kind = node.was_const ? CaptureKind::BorrowConst : CaptureKind::BorrowMut;
    } else if (std::meta::is_pointer_type(node.type)
               && !std::meta::is_function_type(std::meta::remove_pointer(node.type))) {
        const std::meta::info pointee = std::meta::remove_pointer(node.type);
        fact.target = refl::bare_type(pointee);
        fact.kind = std::meta::is_const_type(pointee) ? CaptureKind::BorrowConst : CaptureKind::BorrowMut;
    }
    fact.is_context = ::foundation::effects::is_ctx(fact.target);
    return fact;
}

}  // namespace detail

// The facts of a callable class (the facts).  It is not a template, so no
// unit can specialize an answer.  Complexity: linear in the members.
[[nodiscard]] consteval auto closure_facts(std::meta::info callable) -> ClosureFacts {
    namespace refl = ::foundation::reflect;
    ClosureFacts facts;
    const std::meta::info type = refl::bare_type(callable);
    facts.type_ = type;
    if (!std::meta::is_class_type(type)) {
        facts.is_readable_ =
            std::meta::is_function_type(type)
            || (std::meta::is_pointer_type(type) && std::meta::is_function_type(std::meta::remove_pointer(type)));
        return facts;
    }
    if (!std::meta::is_complete_type(type)) return facts;
    const refl::TypeNode root{type, true};
    if (refl::holds_unreadable_state(root)) return facts;
    for (const refl::TypeNode& node : refl::member_components_of(root)) {
        // A base of a callable class holds state of its own, and a lambda has
        // no base, so a class with a base is read through its members only
        // when the base is empty.
        if (node.member == std::meta::info{}) {
            if (!std::meta::is_empty_type(node.type)) return facts;
            continue;
        }
        if (facts.size_ == max_capture_facts) return facts;
        facts.fields_[facts.size_] = detail::fact_of_member(node);
        ++facts.size_;
    }
    facts.is_readable_ = true;
    return facts;
}

class ClosureVerdict;

[[nodiscard]] consteval auto check_closure(std::meta::info callable, DoorPolicy policy,
                                           ::foundation::core::TextView door) -> ClosureVerdict;

[[nodiscard]] consteval auto check_lent_element(std::meta::info element, LentTo bodies, std::meta::info callable,
                                                SiblingWaits waits, ::foundation::core::TextView door)
    -> ClosureVerdict;

[[nodiscard]] consteval auto check_written_element(std::meta::info written, std::meta::info reader, LentTo bodies,
                                                   std::meta::info callable, SiblingWaits waits,
                                                   ::foundation::core::TextView door) -> ClosureVerdict;

// The verdict of a door on a body: the reason of a refusal, the index of the
// field, and the message of the refusal.  data() and size() give the text,
// which static_assert prints as its message.  An admitted body has an empty
// text.
class ClosureVerdict {
public:
    [[nodiscard]] constexpr bool is_admitted() const noexcept { return reason_ == Refusal::None; }
    [[nodiscard]] constexpr Refusal reason() const noexcept { return reason_; }
    [[nodiscard]] constexpr std::size_t field_index() const noexcept { return field_; }
    [[nodiscard]] constexpr char const* data() const noexcept { return text_; }
    [[nodiscard]] constexpr std::size_t size() const noexcept { return size_; }

private:
    friend consteval auto check_closure(std::meta::info callable, DoorPolicy policy, ::foundation::core::TextView door)
        -> ClosureVerdict;
    friend consteval auto check_lent_element(std::meta::info element, LentTo bodies, std::meta::info callable,
                                             SiblingWaits waits, ::foundation::core::TextView door) -> ClosureVerdict;
    friend consteval auto check_written_element(std::meta::info written, std::meta::info reader, LentTo bodies,
                                                std::meta::info callable, SiblingWaits waits,
                                                ::foundation::core::TextView door) -> ClosureVerdict;

    // The last byte of the buffer stays zero, so a zero follows the text.
    static constexpr std::size_t capacity_ = 1280;
    // The letters of one type in the text.  The type of the field, the longest cause
    // and the type of the part that refuses fit the buffer together.
    static constexpr std::size_t type_capacity_ = 256;

    consteval void append_(::foundation::core::TextView text) noexcept {
        for (char const letter : text)
            append_letter_(letter);
    }

    consteval void append_letter_(char letter) noexcept {
        if (size_ + 1 < capacity_) {
            text_[size_] = letter;
            ++size_;
        }
    }

    consteval void append_chars_(::foundation::reflect::detail::NameChars chars) noexcept {
        for (std::size_t index = 0; index < chars.size; ++index)
            append_letter_(chars.first[index]);
    }

    // The identifier of the field, or <unnamed>.
    consteval void append_identifier_(std::meta::info field) noexcept {
        if (!std::meta::has_identifier(field)) {
            append_("<unnamed>");
            return;
        }
        append_chars_(
            ::foundation::reflect::detail::static_name_chars_<^^ClosureVerdict>(std::meta::identifier_of(field)));
    }

    // The name of a field as the source spells it.  GCC names the field of
    // a capture "__" and the name of the entity: "__count" is `count`.
    // "__this" is `this` for a pointer and `*this` for the class.  A capture
    // with no name of its own, [_ = e], gives "___", and an element of a pack
    // capture gives "__cells#0", the element 0 of the pack `cells`.
    consteval void append_field_name_(CaptureFact const& fact) noexcept {
        if (!std::meta::has_identifier(fact.field)) {
            append_("<unnamed>");
            return;
        }
        const ::foundation::reflect::detail::NameChars name =
            ::foundation::reflect::detail::static_name_chars_<^^ClosureVerdict>(std::meta::identifier_of(fact.field));
        const bool is_capture = name.size > 2 && name.first[0] == '_' && name.first[1] == '_';
        const std::size_t start = is_capture ? 2 : 0;
        const bool is_this = is_capture && name.size == 6 && name.first[2] == 't' && name.first[3] == 'h'
                          && name.first[4] == 'i' && name.first[5] == 's';
        if (is_this) {
            if (std::meta::is_pointer_type(std::meta::type_of(fact.field))) {
                append_("this");
            } else {
                append_("*this");
            }
            return;
        }
        if (is_capture && name.first[2] == '_') {
            append_("_");
            return;
        }
        std::size_t mark = start;
        while (mark < name.size && name.first[mark] != '#')
            ++mark;
        for (std::size_t index = start; index < mark; ++index)
            append_letter_(name.first[index]);
        if (mark == name.size) return;
        append_(" (element ");
        for (std::size_t index = mark + 1; index < name.size; ++index)
            append_letter_(name.first[index]);
        append_(" of the pack)");
    }

    // The text of a type.  A text that is longer than its limit gives its first
    // letters and three dots, so the cause that follows it stays in the message.
    consteval void append_type_(std::meta::info type) noexcept {
        const ::foundation::reflect::detail::NameChars name =
            ::foundation::reflect::detail::static_name_chars_<^^ClosureVerdict>(std::meta::display_string_of(type));
        const bool is_cut = name.size > type_capacity_;
        const std::size_t shown = is_cut ? type_capacity_ : name.size;
        for (std::size_t index = 0; index < shown; ++index)
            append_letter_(name.first[index]);
        if (is_cut) append_("...");
    }

    // The head of the refusal of one field: the door, the field and its type.
    consteval void refuse_field_(Refusal reason, std::size_t index, ::foundation::core::TextView door,
                                 CaptureFact const& fact) noexcept {
        reason_ = reason;
        field_ = index;
        append_(door);
        append_(": the body captures `");
        append_field_name_(fact);
        append_("` (field ");
        append_identifier_(fact.field);
        append_(", type ");
        append_type_(std::meta::type_of(fact.field));
        append_(").  ");
    }

    // True for an owner whose first type argument states synchronized{}, such as a Box of
    // a PoolHost.
    [[nodiscard]] static consteval bool owns_a_synchronized_object_(std::meta::info type) {
        if (!std::meta::is_class_type(type) || !::foundation::transfer::detail::states_by_arguments(type)) return false;
        const std::meta::info held = ::foundation::core::detail::template_argument_at(type, 0);
        return std::meta::is_type(held) && std::meta::is_class_type(held) && std::meta::is_complete_type(held)
            && ::foundation::transfer::detail::states(held, ^^::foundation::transfer::synchronized);
    }

    // The cause and the fix of the refusal of one field (the rules).  part is
    // the first part of the target that refuses, or a null reflection.
    consteval void explain_(CaptureFact const& fact, std::meta::info part, DoorPolicy policy) noexcept {
        const bool lends_exclusive_runs = policy.lends_runs == RunLoan::Exclusive;
        switch (reason_) {
            case Refusal::CapturedContext:
                append_("A context names the thread of its owner.  Take the context that the door gives to the body "
                        "as its parameter, and capture no context.  A parallel loop gives its body none, so a body "
                        "that opens a loop of its own names a context of namespace scope");
                return;
            case Refusal::Borrow:
                append_("The door runs the body past the end of the frame of the call, so a borrow dangles.  Move "
                        "the value into the body, or use a door that joins in the frame.  For an object of the "
                        "process, capture the Ref of ref_of_static by value.  It passes when the object is const, "
                        "or when two threads can write it (SendableOwned of foundation/Transfer.h)");
                return;
            case Refusal::ScopeBrand:
                append_("The type names the brand of a call, and the door runs the body past the end of that call.  "
                        "Capture a value that names no call, such as the raw number of an index, or use a door that "
                        "joins in the frame");
                return;
            case Refusal::KeepsBorrow:
                append_("The body can store a borrow of its own frame in this object, and that frame ends before the "
                        "caller reads the object again.  Capture the object by a const reference, or capture only "
                        "the part that the body writes.  For a class with private members, call it through a class "
                        "that states synchronized_by_proof{} (foundation/core/TypeParts.h)");
                return;
            case Refusal::ErasedCall:
                append_("A CallRef hides the captures of its callable, so the check cannot read which borrows it "
                        "keeps.  Capture the callable itself");
                return;
            case Refusal::NotSendable:
                if (fact.kind == CaptureKind::OwnValue) {
                    append_("The value moves to another thread, and its type is not Sendable.  Capture a value that "
                            "holds no part of one thread");
                } else {
                    append_("The body uses it on another thread through a borrow that is not const, and its type is "
                            "not Sendable.  Capture the parts that the body uses, not the whole object");
                }
                break;
            case Refusal::NotShareable:
                append_("Two threads read it at the same time, and its type is not Shareable.  Capture a copy, or a "
                        "type with no unsynchronized part");
                break;
            case Refusal::NotSendableBeside:
                if (lends_exclusive_runs && policy.read_runs == ReadRuns::InRunArgument) {
                    append_("The value can refer to a run that a second body of this door writes while this body "
                            "reads it, and its type is not SendableBeside.  Read the run of the door through the "
                            "range of the body, or capture a value that refers only to an Atomic or a channel");
                } else if (lends_exclusive_runs && policy.read_runs == ReadRuns::InWindows) {
                    append_("The value can refer to a run that a second body of this door writes while this body "
                            "reads it, and its type is not SendableBeside.  Give the run to the door in windows(), "
                            "which lends the body its part of it, or capture a value that refers only to an Atomic "
                            "or a channel");
                } else if (lends_exclusive_runs) {
                    append_("The value can refer to a run that a second body of this door writes while this body "
                            "reads it, and its type is not SendableBeside.  Give the run to the door in reads(), "
                            "which lends the body a View of it, or capture a value that refers only to an Atomic "
                            "or a channel");
                } else if (policy.crossing == Crossing::JoinedHalves) {
                    append_("The other half of the join runs at the same time, and it can write each object that "
                            "the value refers to while this half reads it, and the type of the value is not "
                            "SendableBeside.  Capture a value that owns its parts, or one that refers only to an "
                            "Atomic or a channel");
                } else {
                    append_("The value moves to a thread that runs beside the caller, and its type is not "
                            "SendableBeside.  The caller can write each object that the value refers to while the "
                            "body reads it.  Capture a value that owns its parts, or one that refers only to an "
                            "Atomic or a channel");
                }
                break;
            case Refusal::NotSynchronized:
                if (owns_a_synchronized_object_(fact.target)) {
                    append_("The class owns an object that two threads can use, and the class itself is not one.  "
                            "Capture a reference to the object, as in [&seats = *host] for a Box of a PoolHost");
                } else if (lends_exclusive_runs && policy.read_runs == ReadRuns::InRunArgument) {
                    append_("The object of this borrow can lie in a run that a second body of this door writes "
                            "while this body reads it, also through a borrow to const.  Read the run of the door "
                            "through the range of the body, capture a plain value by value, or use an Atomic or a "
                            "channel");
                } else if (lends_exclusive_runs && policy.read_runs == ReadRuns::InWindows) {
                    append_("The object of this borrow can lie in a run that a second body of this door writes "
                            "while this body reads it, also through a borrow to const.  Give the run to the door in "
                            "windows(), which lends the body its part of it, capture a plain value by value, or use "
                            "an Atomic or a channel");
                } else if (lends_exclusive_runs) {
                    append_("The object of this borrow can lie in a run that a second body of this door writes "
                            "while this body reads it, also through a borrow to const.  Give the run to the door in "
                            "reads(), which lends the body a View of it, capture a plain value by value, or use an "
                            "Atomic or a channel");
                } else if (policy.crossing == Crossing::BesideCaller) {
                    append_("The caller runs at the same time as the body, and it can write the object that the "
                            "body uses through this borrow, also a borrow to const.  Capture it by value, or use an "
                            "Atomic or a channel");
                } else if (std::meta::is_pointer_type(std::meta::remove_cvref(std::meta::type_of(fact.field)))) {
                    append_("The bodies or copies of this door run at the same time on other threads, so a write "
                            "through this pointer to an object that is not const races.  Capture a pointer to const "
                            "if the body only reads through it or uses it as an address");
                } else {
                    append_("The bodies or copies of this door run at the same time on other threads, so a write "
                            "through this reference that is not const races.  Capture it by value, capture a const "
                            "reference if the body only reads it, or use an Atomic or a channel");
                }
                break;
            case Refusal::NotSynchronizedBeside:
                append_("Two threads can write this object, but it holds a borrow of an object that they cannot.  "
                        "The body can take that borrow and read its object while the caller or a second body writes "
                        "it.  Keep a value there that owns its parts, or a borrow of an Atomic or a channel");
                break;
            case Refusal::SharedCell:
                if (::foundation::transfer::detail::is_no_wait_class(part)) {
                    append_("The body has the tag of Nondet, for which the doors of this class show what another "
                            "thread did, so the body could wait for a sibling there.  The tag comes from a capture, "
                            "from the context of the body or from an element of the loop.  The door can run its "
                            "bodies one after another on one thread, and such a wait never ends.  Read these doors "
                            "after the bodies ended, and give the body no tag of Nondet");
                    break;
                }
                append_("The door can run its bodies one after another on one thread, and a body that waits there for "
                        "a sibling never ends.  The body can write this object, and so can a sibling, so one can "
                        "wait for the other.  A body that only reads it takes it as const, such as a stop flag as "
                        "std::as_const(flag).  ");
                if (policy.crossing == Crossing::JoinedHalves) {
                    append_("Give the result back as the value of the half, because the join gives back the values of "
                            "both halves.  Two bodies that must wait for each other take a thread each, such as the "
                            "bodies of run_joined of fixy/os/ThreadTasks.h");
                    break;
                }
                if (policy.lends_runs == RunLoan::ReadOnly) {
                    append_("This loop lends the body only elements to read.  For one result of each shard, open the "
                            "loop over a region of the results and give the run to it in reads().  For one result of "
                            "all, take a reduce of fixy/concurrent/ParallelTree.h.  ");
                } else if (lends_exclusive_runs) {
                    append_("Give a count or a sum back as the value of the body, or write it into the part that the "
                            "loop lends the body.  ");
                } else {
                    append_("Give a count or a sum back as the value of the body.  ");
                }
                append_("Count progress in a ShardedTally of foundation/Sharded.h.  ");
                append_waiting_cure_();
                break;
            // A field with no refusal, a field that the walk cannot read, and
            // a linear field take no explanation of a transfer.
            case Refusal::None:
            case Refusal::Unreadable:
            case Refusal::LinearGrade:
            default:
                return;
        }
        // The texts of a race name an Atomic and a channel as a cure, and such a door
        // refuses both (rule 13).
        if (policy.waits != SiblingWaits::Open && reason_ != Refusal::SharedCell) {
            append_(".  This door runs independent bodies, so it takes no Atomic and no channel that a body can write");
        }
        if (part != std::meta::info{}) {
            append_(".  The first part that refuses it: ");
            append_type_(part);
        }
    }

    // The cure of a body that must wait for a sibling.
    consteval void append_waiting_cure_() noexcept {
        append_("A body that must wait takes a thread of its own: state WaitOnEachOther at a spawn, or give a loop "
                "waiting_parts");
    }

    // The refusal of an element that the door lends (rule 14).
    consteval void refuse_element_(std::meta::info element, LentTo bodies, std::meta::info cell,
                                   ::foundation::core::TextView door) noexcept {
        reason_ = Refusal::SharedCell;
        append_(door);
        if (bodies == LentTo::EachBody) {
            append_(": each body reads the elements ");
            append_type_(std::meta::dealias(element));
            append_(", which hold an object that a body can write also in a const element");
        } else {
            append_(": the elements ");
            append_type_(std::meta::dealias(element));
            append_(" hold a borrow that leads to an object that two threads can write");
        }
        append_(".  The door can run its bodies one after another on one thread, and a body that waits on such an "
                "object for a sibling never ends.  Give the door elements that nobody writes, such as a run of the "
                "values of the cells that the caller read before.  ");
        append_waiting_cure_();
        append_(".  The first class that two threads can write: ");
        append_type_(cell);
    }

    // The refusal of an element that one body writes, beside a reader of the same call
    // that leads to a cell (rule 14).
    consteval void refuse_written_cell_(std::meta::info written, std::meta::info cell,
                                        ::foundation::core::TextView door) noexcept {
        reason_ = Refusal::SharedCell;
        append_(door);
        append_(": each body writes its own elements ");
        append_type_(std::meta::dealias(written));
        append_(", which hold an object that two threads can write, and a capture or an element also leads to such an "
                "object as const.  It can be the object of a sibling.  The door can run its bodies one after another "
                "on one thread, and a body that waits there for a sibling never ends.  Give the door elements that "
                "hold no such object, or keep each other one out of the loop.  ");
        append_waiting_cure_();
        append_(".  The first class that two threads can write: ");
        append_type_(cell);
    }

    char text_[capacity_]{};
    std::size_t size_ = 0;
    Refusal reason_ = Refusal::None;
    std::size_t field_ = 0;
};

namespace detail {

// The first part of the target that refuses the property of a refusal of a
// transfer property, or a null reflection when the target holds it.
[[nodiscard]] consteval std::meta::info refusing_part(std::meta::info target, Refusal refusal) {
    namespace transfer = ::foundation::transfer;
    switch (refusal) {
        case Refusal::NotSendable:
            return transfer::first_refusal(target, transfer::Property::Send);
        case Refusal::NotShareable:
            return transfer::first_refusal(target, transfer::Property::Share);
        case Refusal::NotSynchronized:
            return transfer::first_synchronized_refusal(target);
        case Refusal::NotSendableBeside:
            return transfer::first_refusal(target, transfer::Property::SendBeside);
        case Refusal::NotSynchronizedBeside:
            return transfer::first_synchronized_beside_refusal(target);
        // Each other refusal is no refusal of a transfer property.
        case Refusal::None:
        case Refusal::Unreadable:
        case Refusal::LinearGrade:
        case Refusal::CapturedContext:
        case Refusal::Borrow:
        case Refusal::ScopeBrand:
        case Refusal::KeepsBorrow:
        case Refusal::ErasedCall:
        case Refusal::SharedCell:
        default:
            return std::meta::info{};
    }
}

// The property that the rules ask of one field at a door on another thread,
// as the refusal that it gives (rules 5 to 10).
[[nodiscard]] consteval Refusal asked_property(CaptureFact const& fact, DoorPolicy policy) {
    const bool is_beside = policy.crossing == Crossing::BesideCaller || policy.lends_runs == RunLoan::Exclusive;
    // Rule 10: the owned value of a half of a join is SendableBeside, and its
    // borrows take the rules of a body among others.
    const bool is_owned_beside = is_beside || policy.crossing == Crossing::JoinedHalves;
    if (fact.kind == CaptureKind::OwnValue) return is_owned_beside ? Refusal::NotSendableBeside : Refusal::NotSendable;
    // Rules 8 and 9.  An object that is not Synchronized has the refusal of that
    // property, and each other one is asked for the borrows that it holds.
    if (is_beside) {
        return ::foundation::transfer::is_synchronized(fact.target) ? Refusal::NotSynchronizedBeside
                                                                    : Refusal::NotSynchronized;
    }
    if (fact.kind == CaptureKind::BorrowConst) return Refusal::NotShareable;
    const bool is_unique_borrow = policy.crossing == Crossing::SoleThread && !policy.calls_one_object_concurrently;
    return is_unique_borrow ? Refusal::NotSendable : Refusal::NotSynchronized;
}

// True when the field holds no borrow of an object that ends (rule 4).  A loan of the
// process is no such borrow, and SendableOwned also asks that no thread writes its object
// while the body reads it.  Most bodies hold no borrow, and then the property is not asked.
[[nodiscard]] consteval bool outlives_each_frame(CaptureFact const& fact) {
    namespace transfer = ::foundation::transfer;
    if (fact.kind != CaptureKind::OwnValue) return false;
    return !::foundation::core::detail::holds_borrow_(fact.target)
        || transfer::holds(fact.target, transfer::Property::SendOwned);
}

// The refusal of one field and the part that refuses (the rules).
struct FieldRefusal {
    Refusal reason = Refusal::None;
    std::meta::info part{};
};

// The refusal of one field by the rules 2 to 10.
[[nodiscard]] consteval FieldRefusal transfer_refusal_of_field(CaptureFact const& fact, DoorPolicy policy) {
    // Rule 2.
    if (policy.crossing == Crossing::SameThread) {
        if (!policy.calls_one_object_concurrently) return FieldRefusal{};
        const std::meta::info part = refusing_part(fact.target, Refusal::NotShareable);
        return part == std::meta::info{} ? FieldRefusal{} : FieldRefusal{Refusal::NotShareable, part};
    }
    // Rules 3 and 4.
    if (fact.is_context) return FieldRefusal{Refusal::CapturedContext};
    if (policy.crossing == Crossing::Escapes && !outlives_each_frame(fact)) return FieldRefusal{Refusal::Borrow};
    if (policy.crossing == Crossing::Escapes && ::foundation::core::detail::holds_scope_brand_(fact.target)) {
        return FieldRefusal{Refusal::ScopeBrand};
    }
    if (!policy.asks_transfer_facts) return FieldRefusal{};
    // Rules 5 to 9.
    const Refusal asked = asked_property(fact, policy);
    const std::meta::info part = refusing_part(fact.target, asked);
    if (part != std::meta::info{}) return FieldRefusal{asked, part};
    if (fact.kind == CaptureKind::OwnValue && policy.calls_one_object_concurrently) {
        const std::meta::info shared = refusing_part(fact.target, Refusal::NotShareable);
        if (shared != std::meta::info{}) return FieldRefusal{Refusal::NotShareable, shared};
    }
    return FieldRefusal{};
}

// The region of the members of a body in the walk of
// foundation/core/CaptureStore.h (rule 11).  callable is the type of the body as
// the door takes it.  A body that the door takes by a reference outlives the
// call: the caller reads a member of it, and the next call of it reads what this
// call left there, also in a capture of a lambda.  A door that calls such a body
// as a const object gives the type with const.
[[nodiscard]] consteval ::foundation::core::detail::StoreRegion region_of_body(std::meta::info callable) {
    using ::foundation::core::detail::StoreRegion;
    const std::meta::info declared = std::meta::dealias(callable);
    if (!std::meta::is_lvalue_reference_type(declared)
        || !std::meta::is_class_type(::foundation::reflect::bare_type(declared))) {
        return StoreRegion::owned;
    }
    return std::meta::is_const_type(std::meta::remove_reference(declared)) ? StoreRegion::read_only
                                                                           : StoreRegion::writable;
}

// True when the field of a body can keep a borrow of the frame of the body
// (rule 11).  region is the region of the members of the body.
[[nodiscard]] consteval bool keeps_borrow_of_frame(std::meta::info field,
                                                   ::foundation::core::detail::StoreRegion region) {
    namespace store = ::foundation::core::detail;
    const std::meta::info declared = std::meta::type_of(field);
    if (region == store::StoreRegion::owned || std::meta::is_reference_type(declared)) {
        return store::stores_borrow_in_(declared);
    }
    const std::meta::info type = ::foundation::reflect::bare_type(declared);
    if (store::is_leaf_(type)) return false;
    if (std::meta::is_mutable_member(field)) region = store::StoreRegion::writable;
    if (std::meta::is_const_type(declared)) region = store::StoreRegion::read_only;
    return store::reaches_slot_(type, region, store::StoreFacts::each_borrow);
}

// True for a CallRef of foundation/core/CallRef.h (rule 12).
[[nodiscard]] consteval bool is_erased_call(std::meta::info type) {
    const std::meta::info bare = ::foundation::reflect::bare_type(type);
    return std::meta::has_template_arguments(bare) && std::meta::template_of(bare) == ^^::foundation::core::CallRef;
}

// True when a value of the type reaches the tag of Nondet, which a class with the mark
// lends_no_wait{} asks (rule 13).  Such a class can keep a tag of its own, as the pool of a
// PoolHost does, and the walk passes it.  The pass is safe while the tag stays private: no
// door of such a class gives its tag to a caller, and the pool uses it only in its own
// calls.  A new door that gives the tag out takes the mark away from its class.
// Complexity: the walk of first_reached_class of foundation/Transfer.h.
[[nodiscard]] consteval bool reaches_nondet(std::meta::info type) {
    namespace walk = ::foundation::transfer::detail;
    walk::GoalList pending;
    pending.push(walk::Goal{type});
    const std::meta::info tag = walk::first_reached_class(
        pending, [](walk::Goal reached) consteval { return reached.type == ^^::foundation::core::Nondet; },
        &walk::is_no_wait_class);
    return tag != std::meta::info{};
}

// The tag of Nondet that a body has: from a capture, or from the door.
[[nodiscard]] consteval ::foundation::transfer::NondetTag nondet_tag_of(std::meta::info callable, SiblingWaits waits) {
    return waits == SiblingWaits::RefusedWithNondet || reaches_nondet(callable)
             ? ::foundation::transfer::NondetTag::Held
             : ::foundation::transfer::NondetTag::Absent;
}

// How a walk finds a cell from a type: first_writable_cell or first_shared_cell of
// foundation/Transfer.h.
using CellSearch = std::meta::info (*)(std::meta::info type, ::foundation::transfer::NondetTag tag);

// The first class that two threads can write and to which a borrow in a value of the type
// leads, or a null reflection (rule 14).  The walk goes through the objects that the value
// holds and owns, and it asks find for the target of each reference, each pointer and each
// borrow class, with the const of that target.  A part that holds no
// borrow leads nowhere.  An owner of the base leads where the type arguments that it owns
// lead, because its own pointer names its own storage (is_storage_owner of
// foundation/core/TypeParts.h, as holds_borrow_ reads an owner).  A class that is only
// declared, and a borrow that names no target, such as an ErasedCall, are the answer
// themselves.  Complexity: linear in the parts, times the walk of each target.
[[nodiscard]] consteval std::meta::info
first_cell_behind_borrow(std::meta::info root, ::foundation::transfer::NondetTag tag, CellSearch find) {
    namespace refl = ::foundation::reflect;
    namespace transfer = ::foundation::transfer;
    transfer::detail::GoalList pending;
    transfer::detail::GoalList visited;
    pending.push(transfer::detail::Goal{root});
    while (!pending.is_empty()) {
        const std::meta::info listed = std::meta::remove_all_extents(pending.pop().type);
        if (std::meta::is_reference_type(listed) || std::meta::is_pointer_type(listed)) {
            const std::meta::info cell = find(listed, tag);
            if (cell != std::meta::info{}) return cell;
            continue;
        }
        const std::meta::info type = refl::bare_type(listed);
        if ((!std::meta::is_class_type(type) && !std::meta::is_union_type(type))
            || visited.holds(transfer::detail::Goal{type})) {
            continue;
        }
        visited.push(transfer::detail::Goal{type});
        if (!std::meta::is_complete_type(type)) return type;
        if (!::foundation::core::detail::holds_borrow_(type)) continue;
        const ::foundation::core::detail::TypeParts& parts =
            std::meta::extract<const ::foundation::core::detail::TypeParts&>(
                ::foundation::core::detail::kept_parts_of(type));
        if (parts.is_borrow) {
            if (parts.borrow_target == std::meta::info{}) return type;
            const std::meta::info target =
                parts.is_borrow_target_const ? std::meta::add_const(parts.borrow_target) : parts.borrow_target;
            const std::meta::info cell = find(target, tag);
            if (cell != std::meta::info{}) return cell;
        }
        if (parts.is_storage_owner && transfer::detail::states_by_arguments(type)) {
            transfer::detail::push_owned_objects(type, pending);
            continue;
        }
        for (refl::TypeNode const& part : refl::member_components_of(refl::TypeNode{type, true})) {
            // The type of a node is bare, so a reference member gets its const back.
            const std::meta::info target = part.was_const ? std::meta::add_const(part.type) : part.type;
            pending.push(
                transfer::detail::Goal{part.was_reference ? std::meta::add_lvalue_reference(target) : part.type});
        }
        transfer::detail::push_owned_objects(type, pending);
    }
    return std::meta::info{};
}

// The first cell that two bodies can write through an element that the door lends, or a
// null reflection (rule 14).  Each body reads an element of EachBody as const.  One body
// writes an element of OneBody, so only its borrows count.
[[nodiscard]] consteval std::meta::info first_cell_to_write(std::meta::info element, LentTo bodies,
                                                            ::foundation::transfer::NondetTag tag) {
    namespace transfer = ::foundation::transfer;
    return bodies == LentTo::EachBody ? transfer::first_writable_cell(std::meta::add_const(element), tag)
                                      : first_cell_behind_borrow(element, tag, &transfer::first_writable_cell);
}

// The refusal of one field: the rules 2 to 10, and then the rules 13, 12 and 11.
[[nodiscard]] consteval FieldRefusal refusal_of_field(CaptureFact const& fact, DoorPolicy policy,
                                                      ::foundation::core::detail::StoreRegion region,
                                                      ::foundation::transfer::NondetTag tag) {
    const FieldRefusal refusal = transfer_refusal_of_field(fact, policy);
    if (refusal.reason != Refusal::None) return refusal;
    if (policy.waits != SiblingWaits::Open) {
        const std::meta::info cell = ::foundation::transfer::first_writable_cell(std::meta::type_of(fact.field), tag);
        if (cell != std::meta::info{}) return FieldRefusal{Refusal::SharedCell, cell};
    }
    if (policy.stores != BodyStores::Refused) return FieldRefusal{};
    if (is_erased_call(fact.target)) return FieldRefusal{Refusal::ErasedCall};
    return keeps_borrow_of_frame(fact.field, region) ? FieldRefusal{Refusal::KeepsBorrow} : FieldRefusal{};
}

// Stops the build when the field stores of a policy holds no answer, or an answer
// that the policy itself shows as false: a door that does not escape reaches the
// objects of its caller.  No check tells that a door with AskedByTheDoor asks.
// answers is the enumeration BodyStores, which the error names.
consteval void check_stated_stores(DoorPolicy policy, std::meta::info answers) {
    if (policy.stores > BodyStores::OpenToAProbe) {
        ::foundation::reflect::refuse_with_parts({"DoorPolicy: the value of the field stores is no answer"}, answers);
    }
    if (policy.stores == BodyStores::ReachesNoCaller && policy.crossing != Crossing::Escapes) {
        ::foundation::reflect::refuse_with_parts(
            {"DoorPolicy: the field stores says ReachesNoCaller, but the door does not escape, so a body of it can "
             "capture an object of its caller"},
            answers);
    }
}

}  // namespace detail

// True when the body is a CallRef or has one as a field (rule 12): the question of
// a door that runs its body on the calling thread and has no policy.  Complexity:
// linear in the fields.
[[nodiscard]] consteval bool holds_erased_call(std::meta::info callable) {
    if (detail::is_erased_call(callable)) return true;
    const ClosureFacts facts = closure_facts(callable);
    for (const CaptureFact& fact : facts) {
        if (detail::is_erased_call(fact.target)) return true;
    }
    return false;
}

// The verdict of a door with a policy on a body (the rules).  door is the name
// of the door, at the start of the message.  It is not a template, so no unit
// can specialize an answer.  Complexity: linear in the fields, times the walk
// of one property of each target.
[[nodiscard]] consteval auto check_closure(std::meta::info callable, DoorPolicy policy,
                                           ::foundation::core::TextView door) -> ClosureVerdict {
    namespace lattices = ::foundation::algebra::lattices;
    detail::check_stated_stores(policy, ^^BodyStores);
    ClosureVerdict verdict;
    const ClosureFacts facts = closure_facts(callable);
    // Rules 3, 11 and 13, a body that the door cannot read.
    if (!facts.is_readable()
        && (policy.crossing != Crossing::SameThread || policy.stores == BodyStores::Refused
            || policy.waits != SiblingWaits::Open)) {
        verdict.reason_ = Refusal::Unreadable;
        verdict.append_(door);
        verdict.append_(": the body has state that reflection does not show.  A lambda with captures needs the sixth "
                        "patch of GCC, which shows each capture as a field.  Until then, the door refuses it");
        return verdict;
    }
    // Rule 12, a body that is itself a CallRef.
    if (policy.stores == BodyStores::Refused && detail::is_erased_call(callable)) {
        verdict.reason_ = Refusal::ErasedCall;
        verdict.append_(door);
        verdict.append_(": the body is a CallRef, which hides the captures of its callable, so the check cannot read "
                        "which borrows it keeps.  Give the door the callable itself");
        return verdict;
    }
    // Rule 1.  A linear body has the grade One, and only the grade One of a
    // door is below or equal to it.
    if (!lattices::QttSemiring::leq(policy.calls, QttGrade::One)
        && ::foundation::linear::is_linear_type(facts.type())) {
        verdict.reason_ = Refusal::LinearGrade;
        verdict.append_(door);
        verdict.append_(
            ": the body owns a linear value, so a door calls it exactly one time and the call consumes it.  ");
        if (policy.calls == QttGrade::AtMostOne) {
            verdict.append_("This door can skip the call, and the linear value then ends with no consume.  ");
        } else {
            verdict.append_("This door does not call the body exactly one time.  ");
        }
        verdict.append_("Give the linear value to a door that calls its body exactly one time, or capture a borrow of "
                        "it");
        return verdict;
    }
    const ::foundation::core::detail::StoreRegion region = detail::region_of_body(callable);
    const ::foundation::transfer::NondetTag tag = policy.waits == SiblingWaits::Open
                                                    ? ::foundation::transfer::NondetTag::Absent
                                                    : detail::nondet_tag_of(callable, policy.waits);
    std::size_t index = 0;
    for (const CaptureFact& fact : facts) {
        const detail::FieldRefusal refusal = detail::refusal_of_field(fact, policy, region, tag);
        if (refusal.reason != Refusal::None) {
            verdict.refuse_field_(refusal.reason, index, door, fact);
            verdict.explain_(fact, refusal.part, policy);
            return verdict;
        }
        ++index;
    }
    return verdict;
}

// The verdict of a door on an element that it lends to its bodies (rule 14).  callable
// is the body, whose tag of Nondet counts.  door is the name of the door, at the start
// of the message.  Complexity: the walk of first_writable_cell of foundation/Transfer.h.
[[nodiscard]] consteval auto check_lent_element(std::meta::info element, LentTo bodies, std::meta::info callable,
                                                SiblingWaits waits, ::foundation::core::TextView door)
    -> ClosureVerdict {
    ClosureVerdict verdict;
    if (waits == SiblingWaits::Open) return verdict;
    const ::foundation::transfer::NondetTag tag = detail::reaches_nondet(element)
                                                    ? ::foundation::transfer::NondetTag::Held
                                                    : detail::nondet_tag_of(callable, waits);
    const std::meta::info cell = detail::first_cell_to_write(element, bodies, tag);
    if (cell != std::meta::info{}) verdict.refuse_element_(element, bodies, cell, door);
    return verdict;
}

// The verdict of a door on an element that one body writes, beside a reader of the same
// call (rule 14): the callable itself, an element that each body reads, or an element that
// one body writes, of which only the borrows count.  bodies tells which of them the reader
// is, and a callable counts as EachBody.  A written element or a reader that the door
// refuses alone gets no second refusal here.  Complexity: the walk of first_shared_cell of
// foundation/Transfer.h, and only the one of the written element when it holds no cell.
[[nodiscard]] consteval auto check_written_element(std::meta::info written, std::meta::info reader, LentTo bodies,
                                                   std::meta::info callable, SiblingWaits waits,
                                                   ::foundation::core::TextView door) -> ClosureVerdict {
    namespace transfer = ::foundation::transfer;
    ClosureVerdict verdict;
    if (waits == SiblingWaits::Open) return verdict;
    const transfer::NondetTag tag = detail::nondet_tag_of(callable, waits);
    if (transfer::first_writable_cell(written, tag) == std::meta::info{}) return verdict;
    const std::meta::info of_reader = reader == callable ? transfer::first_writable_cell(callable, tag)
                                                         : detail::first_cell_to_write(reader, bodies, tag);
    if (of_reader != std::meta::info{}
        || detail::first_cell_to_write(written, LentTo::OneBody, tag) != std::meta::info{}) {
        return verdict;
    }
    const std::meta::info cell = bodies == LentTo::EachBody
                                   ? transfer::first_shared_cell(reader, tag)
                                   : detail::first_cell_behind_borrow(reader, tag, &transfer::first_shared_cell);
    if (cell != std::meta::info{}) verdict.refuse_written_cell_(written, cell, door);
    return verdict;
}

}  // namespace foundation::closure

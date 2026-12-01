#pragma once

// The words of the lend table of the base: what an owner gives to the scope
// of its caller, and which step keeps the owner unchanged while a borrow of
// it lives.
//
// Lend rule
//   An owner gives a View, a Ref, a cursor or a reference out of a call only
//   when no named door of it, other than its end, a move, an assignment and
//   a door that takes the owner as an rvalue, frees its storage, gives it
//   away or ends an element.  A door that takes an rvalue, such as consume of
//   a Box, is a move for the flow kinds, so a borrow of the lvalue before it
//   is a borrow of a moved owner.  Each other owner lends in the call of a
//   body door.
//
// Ladder
//   "No change of the owner while a borrow lives" has one of the steps of
//   LendStep in each owner.  The first steps are facts of a type.  The plugin
//   holds the flow kinds, and the last step is a check at run time.
//
// This header holds the words, the read of a mark and the check of a row.
// Only check files include it.  It includes foundation/core/Owner.h for the
// storage marks, and no header of an owner, and no header of the base includes
// it.  The table is in the check file of this header,
// test/layer/checks/foundation/core/LendTable.cpp: one row for each owner
// kind of the layer foundation, with one instance of the owner that the checks
// read.  The row of an owner of the layer fixy is a pin in the check file of
// the header of that owner.

#include <foundation/core/Owner.h>
#include <foundation/reflect/Annotation.h>

#include <cstddef>
#include <cstdint>
#include <meta>

namespace foundation::core {

// True when the class of Owner states the mark, such as a storage mark of
// foundation/core/Owner.h or the mark of a keyed owner.  The read goes
// through each alias of the class.
template <class Owner, std::meta::info Mark>
inline constexpr bool states_mark = ::foundation::reflect::carries_annotation(std::meta::dealias(^^Owner), Mark);

// What an owner gives to the scope of its caller.
enum class LendClass : std::uint8_t {
    // A member gives a View, a Ref, a cursor or a reference out of a call.
    gives_out,
    // Each borrow of the storage stays in the call of a body door.
    lends_in_body,
    // No door gives a borrow of the storage.
    gives_nothing,
};

// The step of the ladder that keeps an owner unchanged while a borrow of it
// lives, from the step that needs no check to the check at run time.
enum class LendStep : std::uint8_t {
    // No named door moves, frees or ends an element before the end of the
    // owner, and the class states it with a storage mark of
    // foundation/core/Owner.h.
    storage_stays,
    // Each door that changes the owner takes its key, or the owner is in the
    // frame (foundation/core/Frame.h).
    key_or_frame,
    // A gate refuses a body whose captures reach the owner, and a plugin kind
    // holds the static route.
    capture_gate,
    // A scope brand keeps each borrow in one call.
    scope_brand,
    // The plugin flow kinds stale-borrow and borrow-match read each function.
    flow_kind,
    // A count or a flag at run time refuses a change while a lend lives.
    run_time_guard,
    // The owner gives no borrow, so no step applies.
    no_borrow,
};

// How a row stands against the lend rule.
enum class LendRule : std::uint8_t {
    // The owner obeys the rule.
    agrees,
    // The owner gives a borrow out beside a named door that frees its
    // storage or ends an element, and only a plugin kind holds the route.
    open,
};

// The owner gives a View of its elements out of a call.
template <class Owner>
concept GivesView = requires(Owner const& owner) { owner.view(); };

// The owner gives the two cursors of a range loop out of a call.
template <class Owner>
concept GivesCursor = requires(Owner const& owner) {
    owner.begin();
    owner.end();
};

// The owner gives the element at a position out of a call.
template <class Owner>
concept GivesElement = requires(Owner const& owner, std::size_t position) { owner.get(position); };

// The owner gives the element at a masked key out of a call.
template <class Owner>
concept GivesMaskedElement = requires(Owner const& owner, std::uint64_t key) { owner.at_masked(key); };

// The owner gives a borrow out of a call through one of the four read verbs
// that have one spelling in each owner.  An owner with a read verb of its
// own, such as prefix() of a LiveList, states that verb in its row.
template <class Owner>
concept GivesBorrowOut = GivesView<Owner> || GivesCursor<Owner> || GivesElement<Owner> || GivesMaskedElement<Owner>;

// The storage marks that a class states (foundation/core/Owner.h).
enum class StorageMark : std::uint8_t {
    // The class states no storage mark.
    bare,
    owns_its_storage,
    keeps_its_blocks,
    keeps_and_owns,
};

// The storage mark of a class, from its annotations.  The reflection is of
// the class and of no alias of it.
[[nodiscard]] consteval StorageMark storage_mark_of(std::meta::info owner) {
    bool const does_own = ::foundation::reflect::carries_annotation(owner, ^^owns_its_storage);
    bool const does_keep = ::foundation::reflect::carries_annotation(owner, ^^keeps_its_blocks);
    if (does_own && does_keep) return StorageMark::keeps_and_owns;
    if (does_own) return StorageMark::owns_its_storage;
    return does_keep ? StorageMark::keeps_its_blocks : StorageMark::bare;
}

// True when the stated row of an owner agrees with the facts that a type
// gives, and with the rules of the table:
//   1. The stated mark is the mark that the class states.
//   2. An owner with one of the four common read verbs gives a borrow out.
//   3. Storage that stays is a stated fact: the row has a storage mark.
//   4. An owner that gives a borrow out with no storage mark has the flow
//      kinds as its step.
//   5. An open row gives a borrow out, states no storage mark, and has the
//      flow kinds as its step.
//   6. A row has the step no_borrow when the owner gives nothing, and only
//      then.
// The step and the rule of a row come from a read of the header of the owner,
// and no type gives them.
template <class Owner>
[[nodiscard]] consteval bool holds_row(LendClass lend, StorageMark mark, LendStep step, LendRule rule) {
    if (storage_mark_of(std::meta::dealias(^^Owner)) != mark) return false;
    if (GivesBorrowOut<Owner> && lend != LendClass::gives_out) return false;
    if ((step == LendStep::no_borrow) != (lend == LendClass::gives_nothing)) return false;
    if (step == LendStep::storage_stays && mark == StorageMark::bare) return false;
    bool const is_bare_lender = lend == LendClass::gives_out && mark == StorageMark::bare;
    if (is_bare_lender && step != LendStep::flow_kind) return false;
    return rule != LendRule::open || is_bare_lender;
}

}  // namespace foundation::core

// The compile-time checks of foundation/core/Immortal.h.

#include <foundation/core/Immortal.h>

#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace immortal_check {

// A payload with a destructor that is not trivial, as the window of the root
// of the allocator has.
struct Ending final {
    std::uint64_t word = 0;
    ~Ending() { word = 1; }
};

// An empty holder is a constant initializer, also for a payload with a
// destructor.  The holder is const, so no code fills it.
constinit inline Immortal<Ending> const held{};

// A proof class of a holder.
struct ReadProof final {};

// True when a holder reads with a proof of the class.
template <class Holder, class Proof>
concept HasProofRead = requires(Holder& holder, Proof const& proof) { holder.get(proof); };

}  // namespace immortal_check

// A holder with a proof class has the proof read, and a holder with none has
// no such read (the proof read).
static_assert(
    immortal_check::HasProofRead<Immortal<std::uint64_t, immortal_check::ReadProof>, immortal_check::ReadProof>);
static_assert(!immortal_check::HasProofRead<Immortal<std::uint64_t>, immortal_check::ReadProof>);
static_assert(std::is_same_v<immortal_proof_t<void>, detail::NoImmortalProof>);

// The destructor of a holder is trivial for a payload with a destructor, so
// the destructor of the payload never runs (the storage).
static_assert(!std::is_trivially_destructible_v<immortal_check::Ending>);
static_assert(std::is_trivially_destructible_v<Immortal<immortal_check::Ending>>);

// The holder does not copy or move (the rules).
static_assert(!std::is_copy_constructible_v<Immortal<immortal_check::Ending>>);
static_assert(!std::is_move_constructible_v<Immortal<immortal_check::Ending>>);
static_assert(!std::is_copy_assignable_v<Immortal<immortal_check::Ending>>);

// A new holder is empty.
static_assert(!Immortal<std::uint64_t>{}.is_filled());

// The holder is the storage of its payload and one address.
static_assert(sizeof(Immortal<std::uint64_t>) == 2 * sizeof(std::uint64_t));
static_assert(alignof(Immortal<immortal_check::Ending>) == alignof(immortal_check::Ending));

// A payload is an object type that is not an array, not const and not
// volatile.
static_assert(ImmortalPayload<immortal_check::Ending>);
static_assert(!ImmortalPayload<std::uint64_t const>);
static_assert(!ImmortalPayload<std::uint64_t[2]>);
static_assert(!ImmortalPayload<std::uint64_t&>);

// A holder keeps its payload in raw words and states no ownership.  Its member
// object_ names the payload through a pointer, so the class passes the
// refusal of raw words (refuse_unstated_raw_words_ of
// foundation/core/TypeParts.h).  Each gate reads that pointer as a borrow and
// as an address, for each payload, so no gate passes a holder.
static_assert(detail::type_parts_v<Immortal<TextView>>.holds_raw_words
              && !detail::type_parts_v<Immortal<TextView>>.is_storage_owner);
static_assert(!HoldsNoBorrow<Immortal<std::uint64_t>> && !HoldsNoBorrow<Immortal<TextView>>);
static_assert(detail::holds_address_(^^Immortal<std::uint64_t>));

}  // namespace foundation::core

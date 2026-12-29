// The compile-time checks of fixy/concurrent/AtomicSnapshot.h.

#include <fixy/concurrent/AtomicSnapshot.h>

#include <foundation/Brand.h>
#include <foundation/Transfer.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Link.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/StaticText.h>
#include <foundation/core/Text.h>
#include <foundation/core/TypeParts.h>

#include <atomic>
#include <cstdint>

namespace fixy::concurrent {

namespace {

namespace core = ::foundation::core;
namespace transfer = ::foundation::transfer;

struct SnapshotCheckOwner final {};
struct SnapshotCheckRole final {};
struct SnapshotCheckBrand final {};
struct[[= ::foundation::brand::arena_family_brand{}]] SnapshotCheckFamily final {};
using CheckWriter = ::foundation::SoleWriterProof<SnapshotCheckOwner, SnapshotCheckRole>;
template <class Payload>
using SnapshotOf = AtomicSnapshot<Payload, CheckWriter>;
using CheckedSnapshot = SnapshotOf<std::uint64_t>;

// A payload that no thread sends to another one.
struct[[= transfer::not_sendable{}]] StaysOnItsThread {
    long word = 0;
};
// A class that holds a pointer to code.
template <class Held>
struct Wraps {
    Held held{};
};
using HoldsCall = Wraps<void (*)() noexcept>;
// A class that holds a pointer to an object.
using HoldsPointer = Wraps<int const*>;
struct HoldsView {
    core::View<int const> view{};
};
struct HoldsRef {
    core::Ref<int const, SnapshotCheckBrand> ref;
};
// A payload whose first value is not zero bytes.
struct StartsAtThree {
    std::uint64_t count = 3;
};
// Two closed enumerations, one with no enumerator of the value zero, and a class with a
// member of that one that no code gives a value.
enum class NamesNoZero : std::uint32_t {
    slow = 1,
    fast = 2
};
enum class NamesZero : std::uint32_t {
    idle,
    busy
};
struct HoldsAnUnnamedZero {
    NamesNoZero speed{};
    std::uint32_t count = 0;
};

}  // namespace

// A snapshot is a cell of its payload (payload_cell of foundation/Transfer.h).
// It holds each property exactly when its payload is Sendable.  The writer and
// the readers use one snapshot of such a payload at the same time, and an
// array of snapshots lends one with no key.
static_assert(transfer::Synchronized<CheckedSnapshot> && transfer::Sendable<CheckedSnapshot>
              && transfer::SendableBeside<CheckedSnapshot> && transfer::SendableOwned<CheckedSnapshot>);
// Two threads read one snapshot through a reference to const: each const door
// reads atomic words alone.  The type of the proof of the writer, which is not
// Shareable, is no value that the snapshot holds.
static_assert(transfer::Shareable<CheckedSnapshot> && !transfer::Shareable<CheckWriter>);
// A snapshot hands its payload from the thread of the writer to the thread of
// a reader.  So a snapshot of a payload that is not Sendable holds no
// property, and two threads do not use it at the same time.
static_assert(!transfer::Synchronized<SnapshotOf<StaysOnItsThread>> && !transfer::Sendable<SnapshotOf<StaysOnItsThread>>
              && !transfer::Shareable<SnapshotOf<StaysOnItsThread>>);

// The walks by type read the payload type: a snapshot is an owner of storage.
// Its words are no array of bytes.
static_assert(core::detail::type_parts_v<CheckedSnapshot>.is_storage_owner
              && core::detail::type_parts_v<CheckedSnapshot>.states_cell
              && !core::detail::type_parts_v<CheckedSnapshot>.holds_bytes);
static_assert(core::HoldsNoBorrow<CheckedSnapshot> && core::ArenaKeeps<CheckedSnapshot, SnapshotCheckFamily>);
// A reader takes a copy of the payload that no tie binds to the object of an
// address.  So no payload holds an address: a pointer to an object, a pointer
// to code, and the owner word of a Box.
static_assert(!SnapshotValue<HoldsPointer> && !SnapshotValue<HoldsCall>
              && !SnapshotValue<core::BoxCell<int, SnapshotCheckOwner>>);

// The payload of a snapshot is a CopyElement, and no borrow class of the base
// is one: each one has a copy that the class provides, and holds an address.
static_assert(SnapshotValue<std::uint64_t>);
static_assert(!SnapshotValue<core::View<int const>> && !SnapshotValue<core::View<int const, 4>>
              && !SnapshotValue<core::Ref<int const, SnapshotCheckBrand>>
              && !SnapshotValue<core::RefMut<int, SnapshotCheckBrand>>);
static_assert(!SnapshotValue<core::ViewMut<int, SnapshotCheckBrand>>
              && !SnapshotValue<core::Link<int, SnapshotCheckBrand>> && !SnapshotValue<core::TextView>
              && !SnapshotValue<core::StaticText>);
static_assert(!SnapshotValue<HoldsView> && !SnapshotValue<HoldsRef>
              && !SnapshotValue<core::Option<core::Ref<int const, SnapshotCheckBrand>>>);

// An empty snapshot gives zero bytes, so only a payload whose T{} is zero bytes has one.
// Each payload can start with a value.
static_assert(std::is_default_constructible_v<CheckedSnapshot>
              && !std::is_default_constructible_v<SnapshotOf<StartsAtThree>>
              && std::is_constructible_v<SnapshotOf<StartsAtThree>, StartsAtThree const&>);
static_assert(EmptySnapshotValue<NamesZero> && !EmptySnapshotValue<NamesNoZero>
              && !EmptySnapshotValue<HoldsAnUnnamedZero> && EmptySnapshotValue<bool> && EmptySnapshotValue<double>);

static_assert(std::atomic<std::uint64_t>::is_always_lock_free,
              "AtomicSnapshot's seq counter requires lock-free uint64_t atomic");

}  // namespace fixy::concurrent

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
// A payload that copies by bytes and holds a pointer to code.
template <class Held>
struct Wraps {
    Held held;
};
using HoldsCall = Wraps<void (*)() noexcept>;
// A payload that copies by bytes and holds a pointer to an object.
using HoldsPointer = Wraps<int const*>;
struct HoldsView {
    core::View<int const> view{};
};
struct HoldsRef {
    core::Ref<int const, SnapshotCheckBrand> ref;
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
// A pointer in the payload is a borrow for the result of a door.  A pointer to
// code is no borrow that an arena refuses.
static_assert(!core::HoldsNoBorrow<SnapshotOf<HoldsCall>> && !core::HoldsNoBorrow<HoldsCall>
              && core::ArenaKeeps<SnapshotOf<HoldsCall>, SnapshotCheckFamily>);
// A pointer to an object in the payload: the snapshot holds a borrow, an arena
// keeps no such snapshot, and two threads do not use it at the same time,
// because it hands the pointer from one thread to another.
static_assert(SnapshotValue<HoldsPointer> && !core::HoldsNoBorrow<SnapshotOf<HoldsPointer>>
              && !core::ArenaKeeps<SnapshotOf<HoldsPointer>, SnapshotCheckFamily>);
static_assert(!transfer::Synchronized<SnapshotOf<HoldsPointer>> && !transfer::Sendable<SnapshotOf<HoldsPointer>>
              && !transfer::Shareable<SnapshotOf<HoldsPointer>>);

// The payload of a snapshot copies by bytes, and no borrow class of the base
// does: each one has a copy that the class provides.  So no snapshot holds a
// borrow of the base.  A change of a borrow class that makes it a payload
// shows here.
static_assert(SnapshotValue<std::uint64_t> && SnapshotValue<HoldsCall>);
static_assert(!SnapshotValue<core::View<int const>> && !SnapshotValue<core::View<int const, 4>>
              && !SnapshotValue<core::Ref<int const, SnapshotCheckBrand>>
              && !SnapshotValue<core::RefMut<int, SnapshotCheckBrand>>);
static_assert(!SnapshotValue<core::ViewMut<int, SnapshotCheckBrand>>
              && !SnapshotValue<core::Link<int, SnapshotCheckBrand>> && !SnapshotValue<core::TextView>
              && !SnapshotValue<core::StaticText>);
static_assert(!SnapshotValue<HoldsView> && !SnapshotValue<HoldsRef>
              && !SnapshotValue<core::Option<core::Ref<int const, SnapshotCheckBrand>>>);

static_assert(std::atomic<std::uint64_t>::is_always_lock_free,
              "AtomicSnapshot's seq counter requires lock-free uint64_t atomic");

}  // namespace fixy::concurrent

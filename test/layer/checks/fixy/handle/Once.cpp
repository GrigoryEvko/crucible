// The compile-time checks of fixy/handle/Once.h.

#include <fixy/handle/Once.h>

#include <foundation/Brand.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/LendTable.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Region.h>
#include <foundation/core/TypeParts.h>

#include <cstdint>
#include <type_traits>

namespace fixy::handle {

namespace {

namespace core = ::foundation::core;
namespace transfer = ::foundation::transfer;

struct[[= ::foundation::brand::arena_family_brand{}]] LazyCheckFamily final {};
struct[[= transfer::not_sendable{}]] StaysOnItsThread {
    long word = 0;
};
using Words = core::View<std::uint64_t const>;

// A Lazy holds its value in its own bytes, with no member of the type of the
// value.  It states that it owns an object of its type argument, so it is an
// owner of storage for each walk by type.  No member of it is an array of bytes
// of its own: the bytes stand in a std::array, which is a class.
static_assert(core::detail::type_parts_v<Lazy<int>>.is_storage_owner
              && core::detail::type_parts_v<Lazy<int>>.states_by_arguments
              && !core::detail::type_parts_v<Lazy<int>>.holds_bytes);

// The gates by type read the type argument.  A Lazy of a View holds a borrow,
// and an arena keeps no Lazy of a View of a different owner.
static_assert(core::HoldsNoBorrow<Lazy<int>> && core::HoldsNoBorrow<Lazy<core::Atomic<std::uint64_t>>>);
static_assert(!core::HoldsNoBorrow<Lazy<Words>> && !core::HoldsNoBorrow<Lazy<core::Option<Words>>>);
static_assert(core::ArenaKeeps<Lazy<int>, LazyCheckFamily> && !core::ArenaKeeps<Lazy<Words>, LazyCheckFamily>);

// The std::array of its bytes is raw words of the members of a Lazy, so the
// read of an address (holds_address_ of foundation/core/Choice.h) reads its
// type argument too: a Lazy of a View names an object outside its bytes.
static_assert(core::detail::held_parts_v<Lazy<int>>.holds_raw_words);
static_assert(core::detail::holds_address_(^^Lazy<Words>) && !core::detail::holds_address_(^^Lazy<int>));

// The store gate of a frame body reads the type argument too: a body that
// captures a Lazy of a View by a reference that is not const could keep a View
// of the frame in it.  A Lazy of a plain value, a const reference and a copy of
// nothing pass.
template <class Captured>
struct BodyWith {
    Captured captured;
    void operator()() const noexcept {}
};
static_assert(!core::StoresNoBorrowOutside<BodyWith<Lazy<Words>&>>);
static_assert(core::StoresNoBorrowOutside<BodyWith<Lazy<int>&>>
              && core::StoresNoBorrowOutside<BodyWith<Lazy<Words> const&>>);

// The properties of foundation/Transfer.h are those of the type argument.  A
// Lazy is no value that two threads write at one time.
static_assert(transfer::Sendable<Lazy<std::uint64_t>> && transfer::Shareable<Lazy<std::uint64_t>>
              && transfer::SendableBeside<Lazy<std::uint64_t>> && transfer::SendableOwned<Lazy<std::uint64_t>>);
static_assert(transfer::Sendable<Lazy<Words>> && transfer::Shareable<Lazy<Words>>
              && !transfer::SendableBeside<Lazy<Words>> && !transfer::SendableOwned<Lazy<Words>>);
static_assert(!transfer::Sendable<Lazy<StaysOnItsThread>> && transfer::Shareable<Lazy<StaysOnItsThread>>);
static_assert(!transfer::Synchronized<Lazy<std::uint64_t>>
              && !transfer::Synchronized<Lazy<core::Atomic<std::uint64_t>>>);

// A ProcessLazy never ends its value, so its destructor is trivial also for a
// value whose end runs code, where the destructor of a Lazy is not.  A
// constinit variable of it runs no code at the start of the process.  The
// variable is const, because a static outside the base reaches no owner of
// the base through a path that is not const.  It keeps the gates by type of
// a Lazy.
struct EndsWithCode {
    int word = 0;
    ~EndsWithCode() { word = 0; }
};
static_assert(std::is_trivially_destructible_v<ProcessLazy<EndsWithCode>>
              && !std::is_trivially_destructible_v<Lazy<EndsWithCode>>);
static_assert(std::is_trivially_destructible_v<ProcessLazy<Words>>);
[[maybe_unused]] constinit ProcessLazy<EndsWithCode> const process_cell{};
static_assert(core::detail::type_parts_v<ProcessLazy<int>>.is_storage_owner
              && core::detail::type_parts_v<ProcessLazy<int>>.states_by_arguments);
static_assert(core::HoldsNoBorrow<ProcessLazy<int>> && !core::HoldsNoBorrow<ProcessLazy<Words>>);
static_assert(!std::is_move_constructible_v<ProcessLazy<int>> && !std::is_copy_constructible_v<ProcessLazy<int>>);

// The row of Once in the lend table of the base (the words of
// foundation/core/LendTable.h, and the table in its check file).  A Once holds
// one state byte and no storage that a caller can name.
//   gives out                      nothing
//   doors that end, move or free   none
//   mark                           none
//   step                           no_borrow
//   rule                           agrees
static_assert(!core::GivesBorrowOut<Once>);
static_assert(core::holds_row<Once>(core::LendClass::gives_nothing, core::StorageMark::bare, core::LendStep::no_borrow,
                                    core::LendRule::agrees));
static_assert(!std::is_move_constructible_v<Once> && !std::is_copy_constructible_v<Once>);

}  // namespace

}  // namespace fixy::handle

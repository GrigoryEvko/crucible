// The compile-time checks of foundation/core/Paired.h.

#include <foundation/core/Paired.h>

#include <foundation/AlignedBytes.h>
#include <foundation/core/Array.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace detail::paired_checks {

using Rows = HeapArray<int>;
using Window = View<int const>;
using RowsPair = Paired<Rows, Window>;

// The pair holds its two parts and no other byte, and it stays at one address.
static_assert(sizeof(RowsPair) == sizeof(Rows) + sizeof(Window));
static_assert(!std::is_copy_constructible_v<RowsPair> && !std::is_copy_assignable_v<RowsPair>);
static_assert(!std::is_move_constructible_v<RowsPair> && !std::is_move_assignable_v<RowsPair>);
static_assert(std::is_nothrow_default_constructible_v<RowsPair>);

// An owner keeps its storage in a move, and states it.  A FixedArray holds its
// elements in itself.  An AlignedBytes has no default value, so it is only a
// part of an owner.
struct SaysNothing {
    Rows rows{};
    [[nodiscard]] Window view() const& noexcept { return rows.view(); }
};
class[[= keeps_storage_in_move{}]] FromBlock final {
public:
    FromBlock() noexcept = default;
    explicit FromBlock(::foundation::AlignedBytes<64>&& /*bytes*/) noexcept {}
    [[nodiscard]] static View<std::uint8_t const> view() noexcept { return View<std::uint8_t const>{}; }
};
static_assert(KeepsStorageInMove<Rows> && KeepsStorageInMove<::foundation::AlignedBytes<64>>);
static_assert(!KeepsStorageInMove<FixedArray<int, 4>> && !KeepsStorageInMove<SaysNothing> && !KeepsStorageInMove<int*>);
static_assert(PairOwner<Rows> && PairOwner<FromBlock> && !PairOwner<::foundation::AlignedBytes<64>>);
static_assert(PairOwnerPart<Rows, Rows> && PairOwnerPart<::foundation::AlignedBytes<64>, FromBlock>);
static_assert(!PairOwnerPart<Rows&, Rows> && !PairOwnerPart<Rows, FromBlock>);

// The dependent moves and has a default value.
static_assert(PairDependent<Window> && PairDependent<HeapArray<Window>>);
static_assert(!PairDependent<Window&> && !PairDependent<RowsPair>);

// The projection of a source gives a value for an element, and no borrow.
struct Slot {
    int start = 0;
};
using GivesNumber = decltype([](Slot const& slot) noexcept -> int { return slot.start; });
using GivesWindow = decltype([](Slot const&) noexcept -> Window { return Window{}; });
using GivesElement = decltype([](Slot const& slot) noexcept -> Slot const& { return slot; });
using GivesNothing = decltype([](Slot const&) noexcept {});
using CanThrow = decltype([](Slot const&) -> int { return 0; });
static_assert(GivesPlainValue<GivesNumber, Slot>);
static_assert(!GivesPlainValue<GivesWindow, Slot> && !GivesPlainValue<GivesElement, Slot>);
static_assert(!GivesPlainValue<GivesNothing, Slot> && !GivesPlainValue<CanThrow, Slot>);

// The source of a build has no copy and no move.
using Source = ValueSource<Slot, GivesNumber>;
static_assert(!std::is_copy_constructible_v<Source> && !std::is_move_constructible_v<Source>);
static_assert(!std::is_constructible_v<Source, View<Slot const>, GivesNumber const&>, "only a pair makes a source");

// A build takes the storage and the source by value, does not throw, holds no
// borrow, and gives the dependent or a Result of it.
enum class Refusal : std::uint8_t {
    no_room,
};
using GoodBuild = decltype([](Window rows, auto) noexcept -> Window { return rows; });
using RefusingBuild = decltype([](Window rows, auto) noexcept -> Result<Window, Refusal> { return rows; });
using ByReference = decltype([](Window rows, auto const&) noexcept -> Window { return rows; });
using ByForwarding = decltype([](Window rows, auto&&) noexcept -> Window { return rows; });
using ThrowingBuild = decltype([](Window rows, auto) -> Window { return rows; });
using OtherResult = decltype([](Window, auto) noexcept -> int { return 0; });
struct KeepsWindow {
    Window kept{};
    Window operator()(Window rows, Source) const noexcept { return kept.size() == 0 ? rows : kept; }
};
static_assert(PairBuild<GoodBuild, Rows, Window, Source> && PairBuild<RefusingBuild, Rows, Window, Source>);
static_assert(!PairBuild<ByReference, Rows, Window, Source>);
static_assert(!PairBuild<ByForwarding, Rows, Window, Source>);
static_assert(!PairBuild<ThrowingBuild, Rows, Window, Source>);
static_assert(!PairBuild<OtherResult, Rows, Window, Source>);
static_assert(!PairBuild<KeepsWindow, Rows, Window, Source>);

// A fill takes the storage and the source by value and the dependent by a reference,
// does not throw, holds no borrow, and gives nothing.
using GoodFill = decltype([](Window rows, Window& window, auto) noexcept { window = rows; });
using FillByReference = decltype([](Window rows, Window& window, auto const&) noexcept { window = rows; });
using ThrowingFill = decltype([](Window rows, Window& window, auto) { window = rows; });
using FillWithAnswer = decltype([](Window rows, Window& window, auto) noexcept -> bool {
    window = rows;
    return true;
});
struct FillKeepsWindow {
    Window kept{};
    void operator()(Window, Window& window, Source) const noexcept { window = kept; }
};
static_assert(PairFill<GoodFill, Rows, Window, Source>);
static_assert(!PairFill<FillByReference, Rows, Window, Source> && !PairFill<ThrowingFill, Rows, Window, Source>);
static_assert(!PairFill<FillWithAnswer, Rows, Window, Source> && !PairFill<FillKeepsWindow, Rows, Window, Source>);

// No door of a pair gives a writer of the owner, and a temporary pair lends
// nothing.
template <class Pair>
concept LendsDependent = requires(Pair&& pair) { static_cast<Pair&&>(pair).peek(); };
template <class Pair>
concept LendsStorage = requires(Pair&& pair) { static_cast<Pair&&>(pair).storage(); };
static_assert(LendsDependent<RowsPair&> && LendsDependent<RowsPair const&> && !LendsDependent<RowsPair>);
static_assert(LendsStorage<RowsPair&> && LendsStorage<RowsPair const&> && !LendsStorage<RowsPair>);
static_assert(std::is_same_v<decltype(std::declval<RowsPair&>().storage()), Window>);
static_assert(std::is_same_v<decltype(std::declval<RowsPair&>().peek()), Window const&>);

}  // namespace detail::paired_checks

}  // namespace foundation::core

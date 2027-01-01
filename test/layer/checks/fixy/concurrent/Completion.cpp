// The compile-time checks of fixy/concurrent/Completion.h.

#include <fixy/concurrent/Completion.h>

#include <fixy/Ctx.h>
#include <fixy/HeapScope.h>
#include <fixy/OwnedRegion.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/algebra/Graded.h>
#include <foundation/core/Array.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/List.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>
#include <foundation/core/SmallList.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::concurrent::detail::completion_checks {

// A context that each wait of a completion admits, and a policy of its waits.
using CheckCtx = ::fixy::BgLoadCtx;
using Policy = SpinFor<10_us>;
struct CheckBrand final {};
struct BufferTag final {
    using permission_row = ::foundation::effects::Row<>;
};
using Token = ::foundation::permissions::Permission<BufferTag, CheckBrand>;
using Cell = CompletionCell<Policy, std::uint32_t, CheckBrand>;
using Source = Cell::Source;
using Filler = Cell::Filler;
using Completion = Cell::Completion<Token>;

// Each right ends only at its own consumer: it is linear, it owes a consume, and the drop door
// does not end it (the rights of a request).
template <class Right>
inline constexpr bool ends_at_its_consumer =
    ::foundation::linear::is_linear_v<Right> && ::foundation::linear::owes_consume_at_end(^^Right)
    && !::foundation::linear::DroppableLinear<Right>;
static_assert(ends_at_its_consumer<Source> && ends_at_its_consumer<Filler> && ends_at_its_consumer<Completion>);

// A token takes no byte in the completion.
static_assert(sizeof(Source) == sizeof(void*) && sizeof(Filler) == sizeof(void*)
              && sizeof(Completion) == sizeof(void*));

// run_beside_rights takes a filler as the right of a thread.
static_assert(::fixy::thread::ThreadRight<Filler>);

// Only a right that the caller gives up ends, and the filler gives the proof of its end.
template <class Right>
concept Fills = requires(Right right, CheckCtx const& ctx) {
    { static_cast<Right>(right).fill(ctx, 1U) } -> std::same_as<::foundation::EndProof<Filler>>;
};
static_assert(Fills<Filler&&> && !Fills<Filler&>);
template <class Right>
concept Waits = requires(Right right, CheckCtx const& ctx) {
    { static_cast<Right>(right).wait(ctx) } -> std::same_as<::foundation::core::Record<std::uint32_t, Token>>;
};
static_assert(Waits<Completion&&> && !Waits<Completion&>);

// A request holds an owner that does not copy, or a Unit (the held object).
template <class Held>
concept Holds = requires(Source source, Held held) { std::move(source).hold(std::move(held)); };
using Words = ::foundation::core::HeapArray<std::uint32_t>;
static_assert(Holds<Words> && Holds<::foundation::core::Box<std::uint32_t>> && Holds<Token>
              && Holds<::foundation::core::Record<Words, Token>> && Holds<::foundation::core::Option<Words>>
              && Holds<::foundation::core::Unit>);
static_assert(!Holds<std::uint32_t> && !Holds<::foundation::core::View<std::uint32_t>>);

// It holds no borrow, also in a part.  A region, a unique View and the box of a heap scope borrow
// their storage.
static_assert(!Holds<::foundation::core::Record<::foundation::core::View<std::uint32_t const>, Token>>
              && !Holds<::foundation::core::HeapArray<::foundation::core::View<std::uint32_t const>>>
              && !Holds<::fixy::OwnedRegion<std::uint32_t, BufferTag, CheckBrand>>
              && !Holds<::foundation::core::ViewMut<std::uint32_t, CheckBrand>>
              && !Holds<::fixy::LocalBox<std::uint32_t, CheckBrand>>);

// It keeps no element in its own bytes.  An array of tokens has no byte.
static_assert(!Holds<::foundation::core::SmallList<std::uint32_t, 4>> && !Holds<::foundation::core::FixedList<Words, 2>>
              && !Holds<::foundation::core::FixedArray<Words, 2>> && Holds<::foundation::core::FixedArray<Token, 2>>);

// A start that the outside can refuse takes the same held objects.  It gives the completion, or the
// source and the held object, and no filler (the request that does not start).
using Answer = StartAnswer<Cell>;
struct SubmitsWords final {
    Answer operator()(Words& /*held*/, Filler filler) const noexcept {
        return ::foundation::core::err(std::move(filler));
    }
};
template <class Held, class Submit>
concept TryStarts = requires(Source source, Held held, Submit&& submit) {
    {
        std::move(source).try_start(std::move(held), static_cast<Submit&&>(submit))
    } -> std::same_as<::foundation::core::Result<Cell::Completion<Held>, ::foundation::core::Record<Source, Held>>>;
};
static_assert(std::same_as<Answer, ::foundation::core::Result<::foundation::core::Unit, Filler>>);
static_assert(TryStarts<Words, SubmitsWords> && TryStarts<Words, SubmitsWords&> && !TryStarts<Token, SubmitsWords>);

// The body takes the filler by value, throws nothing, answers with a StartAnswer, and keeps no borrow
// of the held object in an object of its caller.
struct SubmitsAndCanThrow final {
    Answer operator()(Words& /*held*/, Filler filler) const { return ::foundation::core::err(std::move(filler)); }
};
struct SubmitsWithABool final {
    bool operator()(Words& /*held*/, Filler filler) const noexcept;
};
struct SubmitsAndKeeps final {
    ::foundation::core::View<std::uint32_t const>& kept;
    Answer operator()(Words& held, Filler filler) const noexcept {
        kept = held.view();
        return ::foundation::core::err(std::move(filler));
    }
};
static_assert(!TryStarts<Words, SubmitsAndCanThrow> && !TryStarts<Words, SubmitsWithABool>
              && !TryStarts<Words, SubmitsAndKeeps>);

// A completion and a filler together give no held object: only the end of the request does.
template <class Right>
concept GivesHeldObjectEarly = requires(Right right, Filler filler) { std::move(right).take_back(std::move(filler)); }
                            || requires(Right right, Filler filler) { std::move(right).forget(std::move(filler)); }
                            || requires(Right right) { std::move(right).take(); };
static_assert(!GivesHeldObjectEarly<Completion>);

// The body, which holds the cell and the rights, calls no door that writes the cell.
template <class Right>
concept OpensTheCell = requires(Cell& cell, Right const& right) { cell.open_request(right); };
template <class Right>
concept FillsTheCell = requires(Cell& cell, Right const& right, CheckCtx const& ctx) { cell.fill(right, ctx, 1U); };
template <class Right>
concept EmptiesTheCell = requires(Cell& cell, Right const& right) { cell.take_value(right); }
                      || requires(Cell& cell, Right const& right) { cell.forget_request(right); };
static_assert(!OpensTheCell<Source> && !FillsTheCell<Filler> && !EmptiesTheCell<Cell::End>);

// A place takes a filler that its caller gives up, of a cell with the value of the place, and it gives no
// borrow back.  So a body can capture it (keeps_own_borrows of FillerPlace).  It stays where it is.
using Place = FillerPlace<std::uint32_t>;
template <class Given>
concept TakesFiller = requires(Place& place, Given given) { place.put(static_cast<Given>(given)); };
using OtherCell = CompletionCell<SpinFor<0_us>, std::uint32_t, CheckBrand>;
using WideCell = CompletionCell<Policy, std::uint64_t, CheckBrand>;
static_assert(TakesFiller<Filler&&> && TakesFiller<OtherCell::Filler&&> && !TakesFiller<Filler&>
              && !TakesFiller<WideCell::Filler&&>);
struct CapturesAPlace final {
    Place& place;
    void operator()() const noexcept {}
};
static_assert(::foundation::core::StoresNoBorrowOutside<CapturesAPlace>);
static_assert(!std::is_copy_constructible_v<Place> && !std::is_move_constructible_v<Place>);
static_assert(sizeof(Place) == 2 * sizeof(void*));

// Only a place makes the key that gives a cell its filler back.
template <class Key>
concept GivesBindingKey = requires(Key const& key) { Cell::binding_key(key); };
static_assert(!GivesBindingKey<::foundation::core::Unit>
              && !std::is_constructible_v<::foundation::algebra::grade_key<Place>>);

// The value of the end crosses to the waiter, so it holds no linear value and no borrow.
static_assert(CompletionValue<std::uint32_t> && !CompletionValue<Token>
              && !CompletionValue<::foundation::core::View<std::uint32_t const>>);

// Only the scope mint builds a cell, and a cell stays in place.
static_assert(!std::is_default_constructible_v<Cell> && !std::is_constructible_v<Cell, ::foundation::core::Unit>
              && !std::is_move_constructible_v<Cell>);

// The word and a small value share one line.
static_assert(sizeof(Cell) == 64 && alignof(Cell) == 64);

}  // namespace fixy::concurrent::detail::completion_checks

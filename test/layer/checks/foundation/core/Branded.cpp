// The compile-time checks of foundation/core/Branded.h.

#include <foundation/core/Branded.h>

#include <foundation/core/Keyed.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::branded_checks {

// A brand that the checks name.  A program gets each brand from the mint.
struct CheckBrand final {};
struct OtherBrand final {};

// An index has one word, so it holds each count of a View, and its Option
// has one word too, because the largest std::size_t is no index.
static_assert(sizeof(BrandedIndex<CheckBrand>) == sizeof(std::size_t));
static_assert(sizeof(Option<BrandedIndex<CheckBrand>>) == sizeof(std::size_t));
static_assert(std::is_trivially_destructible_v<BrandedIndex<CheckBrand>>);

// An index of one brand is no index of a different brand, and no number
// becomes an index.
static_assert(!std::is_convertible_v<BrandedIndex<CheckBrand>, BrandedIndex<OtherBrand>>);
static_assert(!std::is_constructible_v<BrandedIndex<CheckBrand>, std::uint32_t>);
static_assert(!std::is_constructible_v<BrandedView<int, CheckBrand>, View<int>>);

// A branded view holds the View that its mint took, and no other byte.
static_assert(sizeof(BrandedView<int, CheckBrand>) == sizeof(View<int>));
static_assert(alignof(BrandedView<int, CheckBrand>) == alignof(View<int>));

// A branded view states that it is a borrow of its elements, with their const, as a View does.
static_assert(type_parts_v<BrandedView<int, CheckBrand>>.is_borrow);
static_assert(type_parts_v<BrandedView<int, CheckBrand>>.borrow_target == ^^int);
static_assert(!type_parts_v<BrandedView<int, CheckBrand>>.is_borrow_target_const);
static_assert(type_parts_v<BrandedView<int const, CheckBrand>>.is_borrow_target_const);

// The body of a scope gives a value that does not hold the brand.
struct GivesCount final {
    template <class Brand>
    constexpr std::size_t operator()(BrandedView<int, Brand> view) const noexcept {
        return view.size();
    }
};
struct GivesIndex final {
    template <class Brand>
    constexpr Option<BrandedIndex<Brand>> operator()(BrandedView<int, Brand> view) const noexcept {
        return view.index(0);
    }
};
struct GivesNothing final {
    template <class Brand>
    constexpr void operator()(BrandedView<int, Brand>) const noexcept {}
};
static_assert(CanMintBrandedScope<int, GivesCount, CheckBrand>);
static_assert(!CanMintBrandedScope<int, GivesIndex, CheckBrand>);
static_assert(!CanMintBrandedScope<int, GivesNothing, CheckBrand>);

// The view of a scope gives a writable reference to an element that is not const,
// so the mint takes no such element that can keep a borrow of a local of the body
// (LentElement of foundation/core/CaptureStore.h).
struct KeepsNote final {
    View<int const> note{};
};
struct CountsEach final {
    constexpr std::size_t operator()(auto view) const noexcept { return view.size(); }
};
static_assert(CanMintBrandedScope<int, CountsEach, CheckBrand>);
static_assert(!CanMintBrandedScope<KeepsNote, CountsEach, CheckBrand>);
static_assert(CanMintBrandedScope<KeepsNote const, CountsEach, CheckBrand>);
static_assert(names_brand(^^Record<int, Option<BrandedIndex<CheckBrand>>>, ^^CheckBrand));
static_assert(!names_brand(^^Record<int, Option<BrandedIndex<CheckBrand>>>, ^^OtherBrand));
static_assert(names_brand(^^CheckBrand const&, ^^CheckBrand));

// A scope in a constant evaluation: index, at, indices and enumerate.
[[nodiscard]] consteval int scope_reads() noexcept {
    auto values = mint_keyed(fixed_array_owner<int, 5>, FixedArray<int, 5>{10, 20, 30, 40, 50});
    return values.with_mut([](auto run) noexcept {
        View<int const> const elements = run.view().window(1, 3).expect("three elements fit");
        return mint_branded_scope(elements, [&run](auto view) noexcept {
            int total = 0;
            for (auto const index : view.indices()) {
                total += view.at(index);
            }
            for (auto const [index, element] : view.enumerate()) {
                auto writer = run.get_mut(1 + index.raw()).expect("the window is inside the run");
                *writer = *element + static_cast<int>(index.raw());
            }
            int const first = view.at(view.index(0).expect("0 is below the count"));
            bool const is_refused = view.index(3).is_none();
            return is_refused ? total + first : -1;
        });
    });
}
static_assert(scope_reads() == 20 + 30 + 40 + 20);

// take_next of the two cursors of a scope: an index, and a pair whose Ref reads
// a const element with the brand of the elements of the view.  The fixtures
// neg_core_branded_take_next_const_cursor and
// neg_core_branded_enumerate_take_next_const_cursor show the refusal of a
// const cursor.
using IndexCursorOfCheck = decltype(std::declval<BrandedIndexRange<CheckBrand> const&>().begin());
using PairCursorOfCheck = decltype(std::declval<BrandedEnumerateRange<int, CheckBrand> const&>().begin());
static_assert(
    std::is_same_v<decltype(take_next(std::declval<IndexCursorOfCheck&>())), Option<BrandedIndex<CheckBrand>>>);
static_assert(std::is_same_v<decltype(take_next(std::declval<PairCursorOfCheck&>())),
                             Option<Record<BrandedIndex<CheckBrand>, Ref<int const, BrandedElement<CheckBrand>>>>>);

// A Ref of an element is no loan of the scope: an owner of the brand of the scope
// does not keep it.  Its brand names the scope, so it leaves no scope and has no
// erasure.
static_assert(std::is_same_v<decltype(*std::declval<PairCursorOfCheck const&>()),
                             Record<BrandedIndex<CheckBrand>, Ref<int, BrandedElement<CheckBrand>>>>);
static_assert(!std::is_convertible_v<Ref<int, BrandedElement<CheckBrand>>, Ref<int, CheckBrand>>);
static_assert(!LeavesScope<Ref<int, BrandedElement<CheckBrand>>, CheckBrand>);
consteval bool gives_an_element_no_erasure() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    return !ErasableBrand<BrandedElement<Scope>> && !LeavesScope<Ref<int, BrandedElement<Scope>>, Scope>;
}
static_assert(gives_an_element_no_erasure());

// take_next in a constant evaluation: each index and each pair of a scope in
// order, and no value at the end.
[[nodiscard]] consteval bool scope_takes_each() noexcept {
    FixedArray<int, 3> const values{4, 5, 6};
    return mint_branded_scope(values.view(), [](auto view) noexcept {
        auto indexes = view.indices().begin();
        auto pairs = view.enumerate().begin();
        int total = 0;
        for (int turn = 0; turn < 3; ++turn) {
            std::size_t const position = take_next(indexes).expect("the scope holds three indexes").raw();
            total += take_next(pairs).match(
                [position](auto pair) noexcept {
                    auto const [index, element] = pair;
                    return index.raw() == position ? *element : -100;
                },
                [] noexcept { return -100; });
        }
        return total == 15 && take_next(indexes).is_none() && take_next(pairs).is_none();
    });
}
static_assert(scope_takes_each());

// The mint refuses a body that can store a borrow outside the scope, such as a
// body with a reference to an Option of a View, and admits the same body with a
// reference to a count (StoresNoBorrowOutside of foundation/core/CaptureStore.h).
template <class Kept>
struct KeepsByReference final {
    Kept& kept;
    template <class Brand>
    constexpr std::size_t operator()(BrandedView<int, Brand> view) const noexcept {
        return view.size();
    }
};
static_assert(!CanMintBrandedScope<int, KeepsByReference<Option<View<int const>>>, CheckBrand>);
static_assert(CanMintBrandedScope<int, KeepsByReference<std::size_t>, CheckBrand>);

// The writer of a scope is the one writer of its run: it does not copy and does
// not move, and no code outside the mint builds one.  A const writer writes
// nothing, and the view of a writer gives const elements.
using Writer = BrandedViewMut<int, CheckBrand>;
static_assert(!std::is_copy_constructible_v<Writer> && !std::is_move_constructible_v<Writer>);
static_assert(!std::is_copy_assignable_v<Writer> && !std::is_move_assignable_v<Writer>);
static_assert(!std::is_constructible_v<Writer, View<int>>);
static_assert(sizeof(Writer) == sizeof(View<int>));
template <class Held, class Index>
concept SetsAt = requires(Held writer, Index index) { writer.set(index, 1); };
static_assert(SetsAt<Writer&, BrandedIndex<CheckBrand>>);
static_assert(!SetsAt<Writer const&, BrandedIndex<CheckBrand>>);
static_assert(!SetsAt<Writer&, BrandedIndex<OtherBrand>> && !SetsAt<Writer&, std::size_t>);

// set takes no element whose end can free storage, because a View of that storage
// can live beside the writer.
template <class T>
concept SetsElement = requires(BrandedViewMut<T, CheckBrand>& writer, BrandedIndex<CheckBrand> index, T value) {
    writer.set(index, static_cast<T&&>(value));
};
static_assert(SetsElement<FixedArray<int, 4>>);
static_assert(!SetsElement<HeapArray<int>>);
static_assert(std::is_same_v<decltype(std::declval<Writer&>().view()), BrandedView<int const, CheckBrand>>);

// The gates of the scope over a ViewMut: the body takes the writer by reference
// and gives a value that does not hold the brand.
struct CountsWrites final {
    template <class Brand>
    constexpr std::size_t operator()(BrandedViewMut<int, Brand>& writer) const noexcept {
        return writer.size();
    }
};
struct GivesWrittenIndex final {
    template <class Brand>
    constexpr Option<BrandedIndex<Brand>> operator()(BrandedViewMut<int, Brand>& writer) const noexcept {
        return writer.view().index(0);
    }
};
struct TakesTheWriterByValue final {
    template <class Brand>
    constexpr std::size_t operator()(BrandedViewMut<int, Brand> writer) const noexcept {
        return writer.size();
    }
};
static_assert(CanMintBrandedWrites<int, CountsWrites, CheckBrand>);
static_assert(!CanMintBrandedWrites<int, GivesWrittenIndex, CheckBrand>);
static_assert(!CanMintBrandedWrites<int, TakesTheWriterByValue, CheckBrand>);

// The body gives set() a value of its own, so the mint takes no element that can
// keep a borrow of a local of the body.
struct CountsEachWrite final {
    constexpr std::size_t operator()(auto& writer) const noexcept { return writer.size(); }
};
static_assert(CanMintBrandedWrites<int, CountsEachWrite, CheckBrand>);
static_assert(!CanMintBrandedWrites<KeepsNote, CountsEachWrite, CheckBrand>);

// A scope over a ViewMut in a constant evaluation: one index reads a parallel
// run and writes the run of the scope.
[[nodiscard]] consteval int scope_writes() noexcept {
    auto values = mint_keyed(fixed_array_owner<int, 4>, FixedArray<int, 4>{1, 2, 3, 4});
    FixedArray<int, 4> const factors{10, 20, 30, 40};
    std::size_t const written = values.with_mut([&factors](auto run) noexcept {
        return mint_branded_scope(std::move(run), [&factors](auto& writer) noexcept {
            auto const held = writer.view();
            auto const factor = held.parallel(factors.view()).expect("the two runs have one count");
            for (auto const index : writer.indices()) {
                writer.set(index, held.at(index) + factor.at(index));
            }
            return writer.size();
        });
    });
    int const total = values.with_view([](auto run) noexcept {
        int sum = 0;
        for (int const& value : run) {
            sum = sum * 100 + value;
        }
        return sum;
    });
    return written == 4 ? total : -1;
}
static_assert(scope_writes() == 11223344);

}  // namespace detail::branded_checks

}  // namespace foundation::core

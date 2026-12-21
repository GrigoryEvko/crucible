// The compile-time checks of foundation/core/FixedHeapArray.h.

#include <foundation/core/FixedHeapArray.h>

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/Annotation.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::fixed_heap_array_checks {

// The array holds the pointer and the count of its storage, and the count of
// its elements is in its type.
static_assert(sizeof(FixedHeapArray<std::uint64_t, 1024>) == 2 * sizeof(std::size_t));
static_assert(FixedHeapArray<int, 7>::size() == 7);

// The array does not copy and does not move, so it holds its storage from
// its mint to its end.
static_assert(!std::is_copy_constructible_v<FixedHeapArray<int, 4>>);
static_assert(!std::is_move_constructible_v<FixedHeapArray<int, 4>>);
static_assert(!std::is_copy_assignable_v<FixedHeapArray<int, 4>>);
static_assert(!std::is_move_assignable_v<FixedHeapArray<int, 4>>);

// The gates: no zero count, no const element, no alignment that is not a
// power of two, and no alignment below the alignment of the element.
template <class T, std::size_t N, std::size_t Align = alignof(T)>
concept HasFixedHeapArray = requires { typename FixedHeapArray<T, N, Align>; };
static_assert(HasFixedHeapArray<int, 1> && HasFixedHeapArray<std::uint8_t, 16, 64>);
static_assert(!HasFixedHeapArray<int, 0>);
static_assert(!HasFixedHeapArray<int const, 2>);
static_assert(!HasFixedHeapArray<int, 2, 12>);
static_assert(!HasFixedHeapArray<std::uint64_t, 2, 4>);

// The mint takes the allocation capability, and no other tag.
static_assert(CanMintFixedHeapArray<int, 4, alignof(int), ::foundation::effects::Alloc>);
static_assert(!CanMintFixedHeapArray<int, 4, alignof(int), ::foundation::effects::IO>);

// The mint takes a count that a layout of the element at the alignment
// holds: 2^37 - 1 words of eight bytes, and no more.  An Index and a View of
// the fixed extent hold both counts.
static_assert(CanMintFixedHeapArray<std::uint64_t, (std::size_t{1} << 37) - 1, alignof(std::uint64_t),
                                    ::foundation::effects::Alloc>);
static_assert(
    !CanMintFixedHeapArray<std::uint64_t, std::size_t{1} << 37, alignof(std::uint64_t), ::foundation::effects::Alloc>);
static_assert(HasFixedHeapArray<std::uint64_t, std::size_t{1} << 37>);

// The reads give const elements and a View of the fixed extent.
static_assert(std::is_same_v<decltype(std::declval<FixedHeapArray<int, 8> const&>().view()), View<int const, 8>>);
static_assert(std::is_same_v<decltype(std::declval<FixedHeapArray<int, 8>&>().view()), View<int const, 8>>);
static_assert(std::is_same_v<decltype(std::declval<FixedHeapArray<int, 8>&>().at(index<3>())), int const&>);

// An array carries no mark of a keyed owner, and it opens no frame: no door
// lends its run to a body, with a key or with none.  A holder Keyed of
// foundation/core/Keyed.h opens the frame of the array.
struct CheckBrand final {};
inline constexpr auto touch_run = [](auto run) noexcept { static_cast<void>(run.size()); };
using TouchRun = decltype(touch_run);

template <class Array, class Body>
concept OpensWithNoKey = requires(Array& array, Body const& body) { array.with_mut(body); };
template <class Array, class Key, class Body>
concept OpensWithKey = requires(Array& array, Key& key, Body const& body) { array.with_mut(key, body); };
// The control of the two probes: a class that lends a run in each form.
struct LendsInEachForm final {
    template <class Body>
    void with_mut(Body const& body) & noexcept;
    template <class Body>
    void with_mut(LoanKey<CheckBrand>& key, Body const& body) & noexcept;
};

// The value doors of an array.
template <class Array>
concept HasValueDoors = requires(Array& array, View<int const, 8> run, View<int const> window) {
    array.set(index<0>(), 2);
    static_cast<void>(array.exchange(index<0>(), 2));
    array.fill(2);
    array.copy_from(run);
    static_cast<void>(array.copy_window(0, window));
};
template <class Array>
concept SetsElement = requires(Array& array) { array.set(index<0>(), 2); };
template <class Array>
concept CopiesWindow =
    requires(Array& array, View<int const> window) { static_cast<void>(array.copy_window(0, window)); };
static_assert(HasValueDoors<FixedHeapArray<int, 8>> && !SetsElement<FixedHeapArray<int, 8> const>);
static_assert(CopiesWindow<FixedHeapArray<int, 8>> && !CopiesWindow<FixedHeapArray<int, 8> const>);
template <class Array>
concept UpdatesElement = requires(Array& array) { array.update(index<0>(), [](int&) noexcept {}); };
static_assert(UpdatesElement<FixedHeapArray<int, 8>> && !UpdatesElement<FixedHeapArray<int, 8> const>);

static_assert(!::foundation::reflect::carries_annotation(^^FixedHeapArray<int, 8>, ^^loan_key_mark));
static_assert(!OpensWithNoKey<FixedHeapArray<int, 8>, TouchRun>);
static_assert(!OpensWithKey<FixedHeapArray<int, 8>, LoanKey<CheckBrand>, TouchRun>);
static_assert(OpensWithNoKey<LendsInEachForm, TouchRun>
              && OpensWithKey<LendsInEachForm, LoanKey<CheckBrand>, TouchRun>);

}  // namespace detail::fixed_heap_array_checks

}  // namespace foundation::core

// The compile-time checks of foundation/core/NonZeroCount.h.

#include <foundation/core/NonZeroCount.h>

#include <cstddef>
#include <type_traits>

namespace foundation::core {

namespace detail::non_zero_count_checks {

// A count holds one word, and the seal adds no byte.  The value zero is the
// niche, so an Option of a count has the size of the count.
static_assert(sizeof(NonZeroCount) == sizeof(std::size_t));
static_assert(sizeof(Option<NonZeroCount>) == sizeof(NonZeroCount));
static_assert(option_form_of<NonZeroCount> == OptionForm::niche);

// The seal refuses std::bit_cast and a lifetime start over bytes, and the
// copy and the destructor stay trivial for the ABI.
static_assert(!std::is_trivially_copyable_v<NonZeroCount>);
static_assert(std::is_trivially_copy_constructible_v<NonZeroCount> && std::is_trivially_destructible_v<NonZeroCount>);

// No number and no ElementCount becomes a count with no check, and a count
// has no default value.
static_assert(!std::is_constructible_v<NonZeroCount, std::size_t>);
static_assert(!std::is_constructible_v<NonZeroCount, int>);
static_assert(!std::is_constructible_v<NonZeroCount, ElementCount>);
static_assert(!std::is_convertible_v<ElementCount, NonZeroCount>);
static_assert(!std::is_default_constructible_v<NonZeroCount>);

// The constant door takes each count but zero.
template <std::size_t N>
concept HasConstantCount = requires { NonZeroCount::of<N>(); };
static_assert(HasConstantCount<1> && HasConstantCount<64>);
static_assert(!HasConstantCount<0>);

// check refuses zero and keeps each other count, in a constant evaluation too.
static_assert(NonZeroCount::check(ElementCount{std::size_t{0}}).is_none());
static_assert(NonZeroCount::check(ElementCount{std::size_t{1}}).expect("1 is not zero").raw() == 1);
static_assert(NonZeroCount::check(ElementCount{std::size_t{7}}).expect("7 is not zero").count()
              == ElementCount{std::size_t{7}});
static_assert(NonZeroCount::of<3>() == NonZeroCount::check(ElementCount{std::size_t{3}}).expect("3 is not zero"));
static_assert(NonZeroCount::of<2>() < NonZeroCount::of<3>());

}  // namespace detail::non_zero_count_checks

}  // namespace foundation::core

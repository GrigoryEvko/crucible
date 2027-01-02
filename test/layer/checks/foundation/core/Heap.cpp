// The compile-time checks of foundation/core/Heap.h.

#include <foundation/core/Heap.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace detail::heap_checks {

// A marker of a test file with the member that the structural gate of an
// earlier tree read.  It is not the tag, so it does not pass.
struct HomemadeMarker {
    using grants_allocation = void;
};

struct NoMarker {};

// The allocation tag is empty and costs nothing.  It is an authority, so no
// code outside its owner builds one: the default constructor is private.
// No route builds one with no constructor either: the tag is not trivially
// copyable, so std::bit_cast refuses it, and it is not an implicit-lifetime
// type, so std::start_lifetime_as refuses it.  A holder copies it.
static_assert(std::is_empty_v<Alloc>);
static_assert(!std::is_default_constructible_v<Alloc>);
static_assert(!std::is_trivially_copyable_v<Alloc> && !std::is_implicit_lifetime_v<Alloc>);
static_assert(std::is_nothrow_copy_constructible_v<Alloc> && std::is_trivially_destructible_v<Alloc>);

// The gate takes the tag and no other type.
static_assert(AllocationCapability<Alloc>);
static_assert(!AllocationCapability<HomemadeMarker>);
static_assert(!AllocationCapability<NoMarker>);
static_assert(!AllocationCapability<Alloc const>);
static_assert(!AllocationCapability<Alloc&>);
static_assert(!AllocationCapability<int>);

// No code outside StorageDoor calls a raw door (RawDoorWords): no count, no layout and
// no layout in braces converts to the private types of its arguments.
using ::foundation::alloc::Layout;
template <class... Words>
concept TakesRawWords =
    requires(Words... words) { heap_take_words_(words...); }
    || requires(Words... words) { heap_take_zeroed_words_(words...); }
    || requires(Words... words) { heap_try_take_words_(words...); }
    || requires(Words... words, ByteCount now, Block block) { heap_try_take_huge_words_(words..., now, block); }
    || requires(Words... words) { heap_try_take_zeroed_words_(words...); };
static_assert(!TakesRawWords<std::size_t, std::size_t> && !TakesRawWords<int, int>);
static_assert(!TakesRawWords<ByteCount, ::foundation::alloc::Alignment> && !TakesRawWords<Layout>);
template <class Word>
concept GivesRawWord = requires(void* storage, Word word) { heap_release_(storage, word); }
                    || requires(void* storage, Word word) { heap_release_(storage, {word}); }
                    || requires(void* storage, Word word) { heap_release_storage_(storage, word); }
                    || requires(void* storage, Word word) { heap_release_storage_(storage, {word}); };
static_assert(!GivesRawWord<Layout> && !GivesRawWord<ByteCount> && !GivesRawWord<std::size_t>);

}  // namespace detail::heap_checks

}  // namespace foundation::core

// The compile-time checks of foundation/core/RecallSlots.h.

#include <foundation/core/RecallSlots.h>

#include <foundation/core/Array.h>
#include <foundation/core/Id.h>
#include <foundation/core/Ref.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::recall_slots_checks {

struct Block final {
    FixedArray<std::uint64_t, 8> words{};
};
struct NameTag final {};
using Name = Id<NameTag, std::uint32_t>;

// One slot of a reference and its gate take 16 bytes, for each brand of the reference.  A
// slot that a second thread fills has a line of its own, and so has each mark.
template <::foundation::brand::IsBrand Brand>
consteval bool is_bin_small() {
    using Bin = RecallSlots<Ref<Block, Brand>, 1>;
    return sizeof(Bin) == 16 && Bin::slot_count == 1;
}
struct BlockBrand final {};
static_assert(is_bin_small<BlockBrand>());
using Line = RecallSlots<Name, 8, CompilerBarrier, SlotSpread::a_line_each>;
static_assert(sizeof(Line) == 10 * 64 && alignof(Line) == 64);

// Two threads hold references to the slots, so they neither copy nor move.
static_assert(!std::is_copy_constructible_v<Line> && !std::is_move_constructible_v<Line>);

// The value goes into one atomic word with its empty state.  A raw pointer and a value of
// more than a word do not.
template <class T>
concept HasSlots = requires { typename RecallSlots<T, 1>; };
static_assert(HasSlots<Name> && !HasSlots<Block*> && !HasSlots<Block>);

// The slots start empty in a constant evaluation, so constinit slots work before main.
constinit RecallSlots<Name, 1> slots_before_main{};

}  // namespace foundation::core::recall_slots_checks

// The compile-time checks of foundation/core/MarkedAddress.h.

#include <foundation/core/MarkedAddress.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::marked_address_checks {

struct HeadTag final {};
struct OtherTag final {};

enum class Erased : std::uint8_t {
    none,
    erased,
};

enum class Three : std::uint8_t {
    none,
    first,
    second,
};

using Head = MarkedAddress<HeadTag, Erased>;
using Wide = MarkedAddress<HeadTag, Three>;

// Two marks take one bit, and three marks take two.
static_assert(Head::mark_bits == 1 && Head::mark_mask == 1 && Head::alignment == 2);
static_assert(Wide::mark_bits == 2 && Wide::mark_mask == 3 && Wide::alignment == 4);

// The word is one machine word, and the empty word is the address 0 with
// no mark.
static_assert(sizeof(Head) == sizeof(std::uint64_t));
static_assert(Head{}.word() == 0 && Head{}.address() == 0 && Head{}.mark() == Erased::none);

// The mint refuses an address with a low bit, and the reads split the word.
static_assert(mint_marked_address<HeadTag, Erased>(std::uint64_t{0x1001}).is_none());
static_assert(mint_marked_address<HeadTag, Three>(std::uint64_t{0x1002}).is_none());
[[nodiscard]] consteval bool splits_its_word() {
    Head const head = mint_marked_address<HeadTag, Erased>(std::uint64_t{0x1000}).expect("an even address");
    Head const marked = head.with_mark(Erased::erased);
    return head.mark() == Erased::none && marked.address() == 0x1000 && marked.mark() == Erased::erased
        && marked.word() == 0x1001 && marked.with_mark(Erased::none) == head;
}
static_assert(splits_its_word());

// A step keeps the mark, and the order of the word with an aligned limit
// is the order of the address.
[[nodiscard]] consteval bool steps_keep_the_mark() {
    Wide const start = mint_marked_address<HeadTag, Three>(std::uint64_t{0x2000})
                           .expect("an address at four")
                           .with_mark(Three::second);
    Wide const up = start.advanced(8);
    Wide const down = start.retreated(8);
    return up.address() == 0x2008 && up.mark() == Three::second && down.address() == 0x1FF8
        && down.mark() == Three::second && up.word() >= 0x2008 && !(down.word() >= 0x2000)
        && down.word() <= 0x1FF8 + Wide::mark_mask;
}
static_assert(steps_keep_the_mark());

// The top mark of a word is the mark of its last enumerator, from each mark
// before it, and its address reads back without a mask.  The three marks of Wide
// name no value for the bits 11, so Wide has no top mark.
[[nodiscard]] consteval bool takes_the_top_mark() {
    Head const head = mint_marked_address<HeadTag, Erased>(std::uint64_t{0x1000}).expect("an even address");
    Head const marked = head.with_mark(Erased::erased);
    Head const down = head.with_top_mark().retreated(8);
    return head.with_top_mark() == marked && marked.with_top_mark() == marked
        && marked.address_under_top_mark() == marked.address() && down.address_under_top_mark() == 0xFF8
        && down.mark() == Erased::erased;
}
static_assert(takes_the_top_mark());
template <class Word>
concept HasTopMark = requires(Word const& word) { word.with_top_mark(); };
template <class Word>
concept ReadsUnderTopMark = requires(Word const& word) { word.address_under_top_mark(); };
static_assert(HasTopMark<Head> && ReadsUnderTopMark<Head> && !HasTopMark<Wide> && !ReadsUnderTopMark<Wide>);

// Two domains are two types, and no word converts to a marked address.
static_assert(!std::is_same_v<Head, MarkedAddress<OtherTag, Erased>>);
static_assert(!std::is_convertible_v<std::uint64_t, Head>);
static_assert(!std::is_constructible_v<Head, std::uint64_t>);

// The domain takes a class tag and a dense unsigned enum of 2 to 64 marks.
enum class Gap : std::uint8_t {
    none = 0,
    far = 2,
};
enum class Lone : std::uint8_t {
    none,
};
enum class Signed : std::int8_t {
    none,
    erased,
};
static_assert(MarkedAddressDomain<HeadTag, Erased> && MarkedAddressDomain<HeadTag, Three>);
static_assert(!MarkedAddressDomain<HeadTag, Gap> && !MarkedAddressDomain<HeadTag, Lone>);
static_assert(!MarkedAddressDomain<HeadTag, Signed> && !MarkedAddressDomain<int, Erased>);

}  // namespace foundation::core::detail::marked_address_checks

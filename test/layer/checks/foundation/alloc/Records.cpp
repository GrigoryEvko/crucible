// The compile-time checks of foundation/alloc/Records.h.

#include <foundation/alloc/Records.h>

#include <foundation/core/Atomic.h>
#include <foundation/reflect/NamedBytes.h>
#include <foundation/reflect/ZeroImage.h>

#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

namespace records_check {
struct Sample final {
    std::uint64_t value = 0;
};
struct SampleTag final {};
struct OtherTag final {};
struct WideTag final {
    static constexpr std::uint64_t stride = 256;
};
using SampleBuilt = Built<Sample, SampleTag>;
using SampleLink = RecordLink<Sample, SampleTag>;
using SampleHead = TaggedLink<Sample, SampleTag>;
using SampleView = RecordView<Sample, SampleTag>;
struct Lived final {
    LiveGeneration generation{0U};
    [[nodiscard]] LiveGeneration live_generation() const noexcept { return generation; }
};
struct LivedThrowing final {
    [[nodiscard]] LiveGeneration live_generation() const { return LiveGeneration{0U}; }
};
using LivedChecked = CheckedBuilt<Lived, SampleTag>;
template <class T>
concept checks_lives =
    requires(RecordView<T, SampleTag> const& view, Built<T, SampleTag> built) { view.checked(built); };
}  // namespace records_check

// A record counts its lives when live_generation() gives its generation with
// no throw.  The generation wraps at 2^32.
static_assert(CountsLives<records_check::Lived> && !CountsLives<records_check::Sample>);
static_assert(!CountsLives<records_check::LivedThrowing> && !CountsLives<int>);
static_assert(next_generation(LiveGeneration{0xFFFFFFFFU}) == LiveGeneration{0U});
static_assert(next_generation(LiveGeneration{7U}) == LiveGeneration{8U});
static_assert(records_check::checks_lives<records_check::Lived> && !records_check::checks_lives<records_check::Sample>);

// A proof is a Built and a generation in 64 bits, with a trivial copy
// constructor.  It holds a Built, so std::bit_cast builds none from bytes, and
// no number builds one.
static_assert(sizeof(records_check::LivedChecked) == 8);
static_assert(std::is_trivially_copy_constructible_v<records_check::LivedChecked>);
static_assert(!std::is_trivially_copyable_v<records_check::LivedChecked>);
static_assert(!std::is_constructible_v<records_check::LivedChecked,
                                       Built<records_check::Lived, records_check::SampleTag>, LiveGeneration>);
static_assert(!std::is_default_constructible_v<records_check::LivedChecked>);

// A Built and a link are one word with trivial copy constructors, so each
// passes in a register.  The seal makes each assignment user-provided, so
// std::bit_cast builds neither from bytes.
static_assert(sizeof(records_check::SampleBuilt) == 4 && sizeof(records_check::SampleLink) == 4);
static_assert(std::is_trivially_copy_constructible_v<records_check::SampleBuilt>);
static_assert(std::is_trivially_copy_constructible_v<records_check::SampleLink>);
static_assert(!std::is_trivially_copyable_v<records_check::SampleBuilt>);
static_assert(!std::is_trivially_copyable_v<records_check::SampleLink>);

// A Built comes only from a table, a link or a voucher, and no number
// converts to one.
static_assert(!std::is_constructible_v<records_check::SampleBuilt, std::uint32_t>);
static_assert(!std::is_default_constructible_v<records_check::SampleBuilt>);

// A Built of one tag is no Built of another tag.
static_assert(
    !std::is_convertible_v<records_check::SampleBuilt, Built<records_check::Sample, records_check::OtherTag>>);

// A new link holds none, and no number converts to a link.
static_assert(records_check::SampleLink{}.is_none());
static_assert(!std::is_constructible_v<records_check::SampleLink, std::uint32_t>);

// An Atomic holds a link and a tagged head by their word protocols, a head
// in one word of 64 bits.
static_assert(core::AtomicValue<records_check::SampleLink>);
static_assert(core::AtomicValue<records_check::SampleHead>);
static_assert(sizeof(records_check::SampleHead) == 8);
static_assert(!std::is_constructible_v<records_check::SampleHead, std::uint64_t>);

// Each byte of a Built, a link and a head is a named word, and a new link
// and a new head read zero.  So a record or a stack that holds them starts
// in zero pages.
static_assert(::foundation::reflect::NamedBytes<records_check::SampleBuilt>);
static_assert(::foundation::reflect::NamedBytes<records_check::SampleLink>
              && ::foundation::reflect::NamedBytes<records_check::SampleHead>);
static_assert(::foundation::reflect::ZeroImage<records_check::SampleLink>
              && ::foundation::reflect::ZeroImage<records_check::SampleHead>);

// A view is one word: the stride is a constant of the tag, sizeof(T) when
// the tag names none.  No number converts to a view.
static_assert(sizeof(records_check::SampleView) == 8
              && records_check::SampleView::kStride == sizeof(records_check::Sample));
static_assert(RecordView<records_check::Sample, records_check::WideTag>::kStride == 256);
static_assert(records_check::SampleView{}.is_empty());
static_assert(!std::is_constructible_v<records_check::SampleView, std::uint64_t>);

}  // namespace foundation::alloc

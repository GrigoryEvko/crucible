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
}  // namespace records_check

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

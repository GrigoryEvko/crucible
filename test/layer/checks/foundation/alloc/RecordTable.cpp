// The compile-time checks of foundation/alloc/RecordTable.h.

#include <foundation/alloc/RecordTable.h>

#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

namespace record_table_check {
struct Sample final {
    std::uint64_t value = 0;
};
struct SampleTag final {};
struct OtherTag final {};
using SampleBuilt = Built<Sample, SampleTag>;
using SampleLink = RecordLink<Sample, SampleTag>;
using SampleTable = RecordTable<Sample, SampleTag>;
}  // namespace record_table_check

// A Built and a link are one word, and each passes in a register.  The seal
// of a Built makes its assignment user-provided, so std::bit_cast builds no
// Built from bytes.  A link is trivially copyable, so an owner state and an
// Atomic hold one.
static_assert(sizeof(record_table_check::SampleBuilt) == 4 && sizeof(record_table_check::SampleLink) == 4);
static_assert(std::is_trivially_copy_constructible_v<record_table_check::SampleBuilt>);
static_assert(!std::is_trivially_copyable_v<record_table_check::SampleBuilt>);
static_assert(std::is_trivially_copyable_v<record_table_check::SampleLink>);

// A link and a tagged head have the word protocol of an Atomic, and a tagged
// head is one word of 64 bits.
static_assert(core::AtomicValue<record_table_check::SampleLink>);
static_assert(core::AtomicValue<TaggedLink<record_table_check::Sample, record_table_check::SampleTag>>);
static_assert(sizeof(TaggedLink<record_table_check::Sample, record_table_check::SampleTag>) == 8);
static_assert(
    !std::is_constructible_v<TaggedLink<record_table_check::Sample, record_table_check::SampleTag>, std::uint64_t>);

// A Built comes only from a build, and no number converts to one.
static_assert(!std::is_constructible_v<record_table_check::SampleBuilt, std::uint32_t>);
static_assert(!std::is_default_constructible_v<record_table_check::SampleBuilt>);

// A Built of one table is no Built of a table of another tag.
static_assert(!std::is_convertible_v<record_table_check::SampleBuilt,
                                     Built<record_table_check::Sample, record_table_check::OtherTag>>);

// A new link holds none, and no number converts to a link.
static_assert(record_table_check::SampleLink{}.is_none());
static_assert(!std::is_constructible_v<record_table_check::SampleLink, std::uint32_t>);

// A table holds an atomic front at its address: it does not copy or move.
static_assert(!std::is_copy_constructible_v<record_table_check::SampleTable>);
static_assert(!std::is_move_constructible_v<record_table_check::SampleTable>);

}  // namespace foundation::alloc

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
using SampleTable = RecordTable<Sample, SampleTag>;
}  // namespace record_table_check

// A table holds an atomic front at its address: it does not copy or move.
static_assert(!std::is_copy_constructible_v<record_table_check::SampleTable>);
static_assert(!std::is_move_constructible_v<record_table_check::SampleTable>);

// The view of a table is a copy that reads the records of its tag.
static_assert(std::is_same_v<decltype(std::declval<record_table_check::SampleTable const&>().view()),
                             RecordView<record_table_check::Sample, record_table_check::SampleTag>>);

}  // namespace foundation::alloc

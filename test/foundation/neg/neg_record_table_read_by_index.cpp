// The read of a record takes the Built of its build.  A read by a raw index,
// before or with no build of the record, does not compile.

#include <foundation/alloc/RecordTable.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace {

struct Sample final {
    std::uint64_t value = 0;
};

struct SampleTag final {};

}  // namespace

int main() {
    namespace alloc = ::foundation::alloc;
    namespace core = ::foundation::core;
    ::foundation::os::Reservation reservation =
        ::foundation::os::reserve(core::ByteCount{std::size_t{1} << 20}, ::foundation::os::ReserveAlignment::page)
            .expect("a reservation");
    alloc::RecordTable<Sample, SampleTag> table{reservation, alloc::RecordPlace{core::ByteCount{std::size_t{0}},
                                                                                core::ElementCount{std::size_t{64}},
                                                                                core::ByteCount{std::size_t{4096}}}};
    return static_cast<int>(table.view().at(alloc::RecordIndex{3U})->value);
}

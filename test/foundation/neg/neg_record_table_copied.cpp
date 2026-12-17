// Negative-compile test.  This file must fail to compile.
//
// A record table holds the one front of the commits of its section.  A copy
// would hold a second front, and two builds over one record would each see
// their own commit, so the table does not copy.
//
// Expected diagnostic: the deleted copy constructor of RecordTable.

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
    alloc::RecordTable<Sample, SampleTag> const table{
        reservation, alloc::RecordPlace{core::ByteCount{std::size_t{0}}, core::ElementCount{std::size_t{64}},
                                        core::ByteCount{std::size_t{4096}}}};
    alloc::RecordTable<Sample, SampleTag> const second{table};
    return static_cast<int>(second.count().raw());
}

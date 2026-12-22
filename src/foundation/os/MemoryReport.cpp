// The report of a copy of two ranges apart that overlap
// (foundation/core/MemoryForms.h).
//
// memcpy and the copies of two ranges apart of src/foundation/os/Memory.cpp
// call the report in a build with the test oracles, which each build with a
// sanitizer runs.  The report is in its own member of the archive of
// foundation, so the memory symbols of the lean build import nothing, and this
// member holds the format of the report.  The file includes no system header.

#include <foundation/core/MemoryForms.h>
#include <foundation/core/Report.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os::detail {

void refuse_overlap_(unsigned char const* to, unsigned char const* from, std::size_t size) noexcept {
    std::uintptr_t const target = __builtin_bit_cast(std::uintptr_t, to);
    std::uintptr_t const source = __builtin_bit_cast(std::uintptr_t, from);
    if (target > source) {
        ::foundation::core::fatal("a copy of two ranges apart got two ranges of {} bytes that overlap: the target {} "
                                  "starts {} bytes after the source {}.  Copy them with memmove or with "
                                  "RunRelation::may_overlap",
                                  size, target, target - source, source);
    }
    ::foundation::core::fatal("a copy of two ranges apart got two ranges of {} bytes that overlap: the target {} "
                              "starts {} bytes before the source {}.  Copy them with memmove or with "
                              "RunRelation::may_overlap",
                              size, target, source - target, source);
}

}  // namespace foundation::os::detail

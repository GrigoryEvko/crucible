// The reports of the memory floor (foundation/core/MemoryForms.h): a copy of
// two ranges apart that overlap, a run that goes past the end of its object,
// and a short run with more elements than its type gives.
//
// memcpy and the copies of two ranges apart of src/foundation/os/Memory.cpp
// call the first one, and the typed entries of foundation/core/MemoryRuns.h
// call each of them, in a build with the test oracles, which each build with a
// sanitizer runs.  A call of a _chk symbol calls the second one in each build
// (src/foundation/os/MemoryChecked.cpp).  The reports are in their own member
// of the archive of foundation, so the memory symbols of the lean build import
// nothing, and this member holds the format.  The file includes no system
// header.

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

void refuse_past_object_(void const* first, std::size_t size, std::size_t held) noexcept {
    ::foundation::core::fatal("a memory run of {} bytes at the address {} goes past the end of its object, which holds "
                              "{} bytes from there",
                              size, __builtin_bit_cast(std::uintptr_t, first), held);
}

void refuse_past_most_(std::size_t count, std::size_t most) noexcept {
    ::foundation::core::fatal(
        "a short run got {} elements, and its type gives at most {}.  Compare the count before the "
        "call, or copy the elements with copy_run",
        count, most);
}

}  // namespace foundation::os::detail

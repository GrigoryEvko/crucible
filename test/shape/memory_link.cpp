// The program of the check of the link of the memory unit.
//
// test/shape/check_memory_link.py links this unit two times.  Its one copy has a
// count that only the run knows, so it is a call of memmove, a name that the C
// library has too.  The unit calls no other function outside of it, so a link
// with no src/foundation/os/Memory.cpp can fail only at the reference of
// foundation/core/MemoryRuns.h to that file.

#include <foundation/core/MemoryRuns.h>

#include <cstddef>
#include <cstdint>

namespace {

[[gnu::noipa]] void copy_in_place(std::uint32_t& target, std::uint32_t const& source, std::size_t count) noexcept {
    ::foundation::os::copy_run<::foundation::os::RunRelation::may_overlap>(&target, &source, count);
}

// The count 1, which the compiler does not know at the call.
[[nodiscard, gnu::noipa]] std::size_t read_count() noexcept { return 1; }

}  // namespace

int main() {
    std::uint32_t const source = 7;
    std::uint32_t target = 0;
    copy_in_place(target, source, read_count());
    return target == 7 ? 0 : 1;
}

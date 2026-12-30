#pragma once

// Page faults of a stated number, for a test that counts them.
//
// touch_fresh_pages makes one minor fault for each page.  A fault is a major one when the
// kernel had to try it a second time.  HandledPages makes such faults with no disk: the touch
// of a page waits until another thread gives the page, and the kernel then tries the fault
// again.

#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <cstddef>
#include <cstdint>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[faults-of-two-threads]: no door of the base has userfaultfd, and the test needs major faults of a stated number")
#include <fcntl.h>
#include <linux/userfaultfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace crucible::test {

inline constexpr std::size_t kPageBytes = 4096;

// Writes one byte of each of count fresh pages, and gives the pages back.  The kernel gives
// each one with a fault of its own.  True when the kernel gave the memory.
[[nodiscard]] inline bool touch_fresh_pages(std::size_t count) noexcept {
    std::size_t const bytes = count * kPageBytes;
    void* const first = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (first == MAP_FAILED || ::madvise(first, bytes, MADV_NOHUGEPAGE) != 0) return false;
    for (std::size_t page = 0; page < count; ++page)
        static_cast<char volatile*>(first)[page * kPageBytes] = 1;
    return ::munmap(first, bytes) == 0;
}

// A run of pages whose first touches wait for give_a_page of another thread.
class HandledPages final {
public:
    // The pages, or a run that is not ready when the kernel refuses them.
    [[nodiscard]] static HandledPages make(std::size_t count) noexcept {
        HandledPages pages{count};
        ::uffdio_api api{};
        api.api = UFFD_API;
        ::uffdio_register range{};
        range.range.start = __builtin_bit_cast(std::uint64_t, pages.first_);
        range.range.len = count * kPageBytes;
        range.mode = UFFDIO_REGISTER_MODE_MISSING;
        pages.is_ready_ = pages.descriptor_ >= 0 && pages.first_ != MAP_FAILED
                       && ::ioctl(pages.descriptor_, UFFDIO_API, &api) == 0
                       && ::ioctl(pages.descriptor_, UFFDIO_REGISTER, &range) == 0;
        return pages;
    }

    [[nodiscard]] bool is_ready() const noexcept { return is_ready_; }
    [[nodiscard]] int descriptor() const noexcept { return descriptor_; }

    // Reads one byte of each page.
    void touch_each() const noexcept {
        for (std::size_t page = 0; page < count_; ++page)
            static_cast<void>(static_cast<char const volatile*>(first_)[page * kPageBytes]);
    }

    // Gives a page of zeros to the next touch that waits at descriptor.  True when it did.
    // The first wait ends with no page, so the touch waits a second time.  The kernel can make
    // its first try with only the lock of the region, and it does not count that one as a try.
    [[nodiscard]] static bool give_a_page(int descriptor) noexcept {
        ::uffdio_range first = wait_for_a_touch(descriptor);
        if (first.len == 0 || ::ioctl(descriptor, UFFDIO_WAKE, &first) != 0) return false;
        ::uffdio_zeropage page{};
        page.range = wait_for_a_touch(descriptor);
        return page.range.len != 0 && ::ioctl(descriptor, UFFDIO_ZEROPAGE, &page) == 0;
    }

    // The end of the pages.
    void close() const noexcept {
        if (first_ != MAP_FAILED) static_cast<void>(::munmap(first_, count_ * kPageBytes));
        if (descriptor_ >= 0) static_cast<void>(::close(descriptor_));
    }

private:
    // The page of the next touch that waits at descriptor, or a range of no bytes.
    [[nodiscard]] static ::uffdio_range wait_for_a_touch(int descriptor) noexcept {
        ::uffd_msg touch{};
        if (::read(descriptor, &touch, sizeof touch) != sizeof touch || touch.event != UFFD_EVENT_PAGEFAULT)
            return ::uffdio_range{};
        return ::uffdio_range{.start = touch.arg.pagefault.address / kPageBytes * kPageBytes, .len = kPageBytes};
    }

    explicit HandledPages(std::size_t count) noexcept
        : first_{::mmap(nullptr, count * kPageBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0)},
          count_{count},
          // Without root, the kernel gives only a descriptor for the faults of the program itself.
          descriptor_{::fixy::wrapping_narrow<int>(::syscall(SYS_userfaultfd, O_CLOEXEC | UFFD_USER_MODE_ONLY))} {}

    void* first_ = MAP_FAILED;
    std::size_t count_ = 0;
    int descriptor_ = -1;
    bool is_ready_ = false;
};

}  // namespace crucible::test
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

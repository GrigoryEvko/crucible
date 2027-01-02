// The wrappers of the allocation door and of the allocator of the C library
// that heap_call_counts.h counts with.

#include "heap_call_counts.h"

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Quantity.h>

#include <fixy/check/Check.h>

#include <cstddef>

namespace {

// The calls that gave storage, and the calls that got storage back, of each
// thread of the process.
struct CallCounts final {
    ::foundation::core::Atomic<std::size_t> takes{std::size_t{0}};
    ::foundation::core::Atomic<std::size_t> gives{std::size_t{0}};
};

constinit CallCounts door_calls{};
constinit CallCounts c_library_calls{};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[linker-wrap-heap-door]: the linker wrap of the allocation door and of the C allocator counts their calls")
namespace {

// The storage of a take or of a release, whose call counts when the storage is not null.
void* count_call(::foundation::core::Atomic<std::size_t>& calls, void* storage) noexcept {
    static_cast<void>(calls.fetch_add_acq_rel(std::size_t{storage != nullptr}));
    return storage;
}

}  // namespace

// The door takes private types that hold these words (RawDoorWords of
// foundation/core/Heap.h).  Each of them passes in the registers of its words.
extern "C" {
void* __real__ZN10foundation4core6detail16heap_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void* __real__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
    std::size_t bytes, std::size_t alignment, std::size_t written_now, foundation::core::Block block) noexcept;
void* __real__ZN10foundation4core6detail23heap_take_zeroed_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void* __real__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void* __real__ZN10foundation4core6detail27heap_try_take_zeroed_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void __real__ZN10foundation4core6detail13heap_release_EPvNS1_12RawDoorWords5GivenE(
    void* storage, foundation::alloc::Layout layout) noexcept;
void __real__ZN10foundation4core6detail21heap_release_storage_EPvNS1_12RawDoorWords5BytesE(
    void* storage, foundation::core::ByteCount bytes) noexcept;
void* __real_malloc(std::size_t bytes) noexcept;
void* __real_aligned_alloc(std::size_t alignment, std::size_t bytes) noexcept;
void* __real_calloc(std::size_t count, std::size_t bytes) noexcept;
void __real_free(void* storage) noexcept;

void* __wrap__ZN10foundation4core6detail16heap_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void* __wrap__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
    std::size_t bytes, std::size_t alignment, std::size_t written_now, foundation::core::Block block) noexcept;
void* __wrap__ZN10foundation4core6detail23heap_take_zeroed_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void* __wrap__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void* __wrap__ZN10foundation4core6detail27heap_try_take_zeroed_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void __wrap__ZN10foundation4core6detail13heap_release_EPvNS1_12RawDoorWords5GivenE(
    void* storage, foundation::alloc::Layout layout) noexcept;
void __wrap__ZN10foundation4core6detail21heap_release_storage_EPvNS1_12RawDoorWords5BytesE(
    void* storage, foundation::core::ByteCount bytes) noexcept;
void* __wrap_malloc(std::size_t bytes) noexcept;
void* __wrap_aligned_alloc(std::size_t alignment, std::size_t bytes) noexcept;
void* __wrap_calloc(std::size_t count, std::size_t bytes) noexcept;
void __wrap_free(void* storage) noexcept;

void* __wrap__ZN10foundation4core6detail16heap_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return count_call(door_calls.takes,
                      __real__ZN10foundation4core6detail16heap_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
                          bytes, alignment));
}
void* __wrap__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
    std::size_t bytes, std::size_t alignment, std::size_t written_now, foundation::core::Block block) noexcept {
    return count_call(
        door_calls.takes,
        __real__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
            bytes, alignment, written_now, block));
}
void* __wrap__ZN10foundation4core6detail23heap_take_zeroed_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return count_call(
        door_calls.takes,
        __real__ZN10foundation4core6detail23heap_take_zeroed_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
            bytes, alignment));
}
void* __wrap__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return count_call(door_calls.takes,
                      __real__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
                          bytes, alignment));
}
void* __wrap__ZN10foundation4core6detail27heap_try_take_zeroed_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return count_call(
        door_calls.takes,
        __real__ZN10foundation4core6detail27heap_try_take_zeroed_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
            bytes, alignment));
}
void __wrap__ZN10foundation4core6detail13heap_release_EPvNS1_12RawDoorWords5GivenE(
    void* storage, foundation::alloc::Layout layout) noexcept {
    __real__ZN10foundation4core6detail13heap_release_EPvNS1_12RawDoorWords5GivenE(count_call(door_calls.gives, storage),
                                                                                  layout);
}
void __wrap__ZN10foundation4core6detail21heap_release_storage_EPvNS1_12RawDoorWords5BytesE(
    void* storage, foundation::core::ByteCount bytes) noexcept {
    __real__ZN10foundation4core6detail21heap_release_storage_EPvNS1_12RawDoorWords5BytesE(
        count_call(door_calls.gives, storage), bytes);
}
void* __wrap_malloc(std::size_t bytes) noexcept { return count_call(c_library_calls.takes, __real_malloc(bytes)); }
void* __wrap_aligned_alloc(std::size_t alignment, std::size_t bytes) noexcept {
    return count_call(c_library_calls.takes, __real_aligned_alloc(alignment, bytes));
}
void* __wrap_calloc(std::size_t count, std::size_t bytes) noexcept {
    return count_call(c_library_calls.takes, __real_calloc(count, bytes));
}
void __wrap_free(void* storage) noexcept { __real_free(count_call(c_library_calls.gives, storage)); }
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace crucible::test {

std::size_t heap_takes() noexcept { return door_calls.takes.load_acquire(); }

std::size_t heap_gives() noexcept { return door_calls.gives.load_acquire(); }

void require_one_allocator(::fixy::TestRunnerCtx const& test) noexcept {
    std::size_t const c_library_takes = c_library_calls.takes.load_acquire();
    std::size_t const c_library_gives = c_library_calls.gives.load_acquire();
    bool const is_c_library = c_library_takes == heap_takes() && c_library_gives == heap_gives();
    bool const is_base = c_library_takes == 0 && c_library_gives == 0;
    CRUCIBLE_TEST_ASSERT(test, heap_takes() != 0 && (is_c_library || is_base));
}

bool fills_its_slot(std::size_t capacity, std::size_t element_bytes) noexcept {
    std::size_t const bytes =
        ::foundation::core::checked_mul(capacity, element_bytes).expect("the storage of a test has a count of bytes");
    for (::foundation::alloc::SizeClass const size_class :
         ::foundation::alloc::class_of_rounded_bytes(::foundation::core::ByteCount{bytes})) {
        return bytes + element_bytes > ::foundation::alloc::slot_bytes(size_class).raw();
    }
    return true;
}

}  // namespace crucible::test

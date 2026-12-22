// The bodies of the allocation door of the Ref family
// (foundation/core/Heap.h).
//
// The file holds two arms of the door, and the constant
// CRUCIBLE_HEAP_ON_HEARTH of the build picks one (cmake/HeapDoor.cmake).
//
// With no constant, the door calls the allocator of the C library through the
// builtins of GCC, so the file includes no system header.  Each builtin
// compiles to a call of the function of the C library with the same name, and
// this member of the archive of foundation is the one member that imports
// malloc, calloc, aligned_alloc and free (rule R5, the doors of the rule
// artifact-symbols).  The allocator of the C library owns the state of the
// heap, so the door issues no raw system call.  In a build with a sanitizer,
// each release body compares the bytes of the release with the bytes of the
// allocation.
//
// With the constant, the door takes each block from the allocator of the base
// (foundation/alloc/AmbientBlock.h), and it imports no function of the
// allocator of the C library.
//
// In a build with a sanitizer, the file also holds the hook of the default
// options of the sanitizer, so its allocator gives a null pointer as the
// allocator of the C library does.

#include <foundation/core/Heap.h>

#include <foundation/alloc/Layout.h>
#include <foundation/core/Report.h>
#include <foundation/os/Poison.h>
#if defined(CRUCIBLE_HEAP_ON_HEARTH)
#include <foundation/alloc/AmbientBlock.h>
#include <foundation/alloc/TakeRefusal.h>
#include <foundation/os/Errno.h>
#endif

#include <cstddef>
#include <utility>

// The two reads of the allocator of a sanitizer that the release bodies call:
// whether it owns a block, and the bytes that the allocation of the block
// asked for.  AddressSanitizer and ThreadSanitizer share them.  Each
// declaration is noexcept, because a function of the runtime throws no
// exception.
#if (defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)) && !defined(CRUCIBLE_HEAP_ON_HEARTH)
extern "C" {
int __sanitizer_get_ownership(void const volatile* storage) noexcept;
std::size_t __sanitizer_get_allocated_size(void const volatile* storage) noexcept;
}
#endif

namespace foundation::core::detail {

#if !defined(CRUCIBLE_HEAP_ON_HEARTH)
// The sign of this arm of the door for the linker.  Each link of foundation
// names it as a need (cmake/HeapDoor.cmake), so the linker takes this member
// from the archive of foundation.  A second body of the door in the same link
// then defines each function of the door two times, and the link fails.
void heap_door_of_the_c_library_() noexcept;
void heap_door_of_the_c_library_() noexcept {}
#endif

namespace {

using ::foundation::alloc::AllocError;

// The largest alignment of the zeroed door, and the alignment of each block
// of malloc of glibc on x86_64 and aarch64 (MALLOC_ALIGNMENT, two words).  A
// larger alignment of the plain door goes to aligned_alloc.
constexpr std::size_t kMallocAlignment = 16;

[[noreturn, gnu::cold, gnu::noinline]] void refuse_zeroed_alignment_(std::size_t bytes,
                                                                     std::size_t alignment) noexcept {
    fatal("the zeroed allocation door got a request of {} bytes at the alignment {}: calloc gives at most the "
          "alignment {}.  Take a layout of a smaller alignment, and align inside the block",
          bytes, alignment, kMallocAlignment);
}

#if defined(CRUCIBLE_HEAP_ON_HEARTH)

// Why the allocator gave no storage: the part of the allocator of the base
// that refused, and the error.
using Refusal = ::foundation::alloc::TakeRefusal;

// The error of a refusal, for the caller of a door that can fail.
[[nodiscard]] AllocError error_of_(Refusal refusal) noexcept { return ::foundation::alloc::alloc_error_of(refusal); }

// The end of the process at a request that got no storage, with the text of
// the part that refused.  A request at the alignment of a huge page also names
// the catalog entry of the remediation.
[[noreturn, gnu::cold, gnu::noinline]] void no_storage_(std::size_t bytes, std::size_t alignment,
                                                        Refusal refusal) noexcept {
    ::foundation::alloc::RefusalText const reason = ::foundation::alloc::refusal_text_of(refusal);
    if (alignment >= kHugePageBytes.raw()) {
        fatal("the allocator gave no storage for {} bytes at the alignment {}: {}.  The catalog entry "
              "foundation::diag::HugePageAllocationFailed gives the remediation",
              bytes, alignment, reason.view());
    }
    fatal("the allocator gave no storage for {} bytes at the alignment {}: {}", bytes, alignment, reason.view());
}

// The bytes of a request, rounded up to a whole count of its alignment, which
// the ambient blocks take (the bytes of foundation/alloc/AmbientBlock.h).
[[nodiscard, gnu::always_inline]] inline ByteCount rounded_request_(std::size_t bytes, std::size_t alignment) noexcept {
    return ByteCount{(bytes + (alignment - 1)) & ~(alignment - 1)};
}

// The storage of bytes at the alignment from the allocator of the base, or
// null when it refuses.  Its blocks of more than 2 MiB start at a whole count
// of 2 MiB, so it has no block at a larger alignment.  Each door shares this
// pick.
[[nodiscard, gnu::always_inline]] inline void* take_or_null_(std::size_t bytes, std::size_t alignment) noexcept {
    if (alignment > kHugePageBytes.raw()) [[unlikely]] {
        return nullptr;
    }
    return __builtin_bit_cast(void*,
                              ::foundation::alloc::detail::AmbientBlockDoor::take(rounded_request_(bytes, alignment)));
}

// True when a slot holds the block of a request.  A slot keeps the bytes of
// its last owner, so a zeroed door writes zero into them.  A larger block is a
// span, and SpanSource::take promises zero in each byte of the request, also
// for a span that an owner wrote and gave back (foundation/alloc/Spans.h).
[[nodiscard, gnu::always_inline]] inline bool is_slot_request_(std::size_t bytes, std::size_t alignment) noexcept {
    return rounded_request_(bytes, alignment).raw() <= ::foundation::alloc::kLargestSlotBytes;
}

// The zeroed storage of bytes, or null when the allocator refuses.  The bytes
// come from a Layout, so they are above zero, as the clear asks.  The size
// decides one time, before the take: a test of the size after the take joins
// the test of null, and -fharden-compares doubles the compound condition.  The
// door keeps the largest alignment of the arm of the C library.
[[nodiscard, gnu::always_inline]] inline void* take_zeroed_or_null_(std::size_t bytes, std::size_t alignment) noexcept {
    if (alignment > kMallocAlignment) [[unlikely]] {
        refuse_zeroed_alignment_(bytes, alignment);
    }
    if (!is_slot_request_(bytes, alignment)) [[unlikely]] {
        return take_or_null_(bytes, alignment);
    }
    void* const storage = take_or_null_(bytes, alignment);
    if (storage == nullptr) [[unlikely]] {
        return nullptr;
    }
    zeroize_storage_(storage, bytes);
    return storage;
}

// The two takes with the reason of a refusal, for the cold path of each door.
[[nodiscard, gnu::cold, gnu::noinline]] Result<void*, Refusal> ask_storage_(std::size_t bytes,
                                                                            std::size_t alignment) noexcept {
    if (alignment > kHugePageBytes.raw()) {
        return err(Refusal{::foundation::alloc::TakePart::span_memory, ::foundation::os::Errno::enomem});
    }
    CRUCIBLE_TRY(first,
                 ::foundation::alloc::detail::AmbientBlockDoor::take_or_refusal(rounded_request_(bytes, alignment)));
    return __builtin_bit_cast(void*, first);
}

[[nodiscard, gnu::cold, gnu::noinline]] Result<void*, Refusal> ask_zeroed_storage_(std::size_t bytes,
                                                                                   std::size_t alignment) noexcept {
    CRUCIBLE_TRY(storage, ask_storage_(bytes, alignment));
    if (is_slot_request_(bytes, alignment)) zeroize_storage_(storage, bytes);
    return storage;
}

// The storage of the rounded bytes back to the allocator of the base.
[[gnu::always_inline]] inline void give_storage_(void* storage, ByteCount bytes) noexcept {
    ::foundation::alloc::detail::AmbientBlockDoor::release(
        __builtin_bit_cast(::foundation::alloc::AddressWord, storage), bytes);
}

#else

// Why the allocator gave no storage.  The allocator of the C library gives no
// reason, so the refusal is out_of_memory.
using Refusal = AllocError;

[[nodiscard]] AllocError error_of_(Refusal refusal) noexcept { return refusal; }

// The end of the process at a request that got no storage.  A request at the
// alignment of a huge page names the catalog entry of the remediation.
[[noreturn, gnu::cold, gnu::noinline]] void no_storage_(std::size_t bytes, std::size_t alignment,
                                                        Refusal /*refusal*/) noexcept {
    if (alignment >= kHugePageBytes.raw()) {
        fatal("the allocator gave no storage for {} bytes at the alignment {}.  The catalog entry "
              "foundation::diag::HugePageAllocationFailed gives the remediation",
              bytes, alignment);
    }
    fatal("the allocator gave no storage for {} bytes at the alignment {}: the host has no memory left", bytes,
          alignment);
}

// The storage of bytes at the alignment from the allocator of the C library,
// or null when it refuses: malloc up to its own alignment, and aligned_alloc
// above it.  The plain door and the door that can fail share it, so the two
// take the same pick.
[[nodiscard, gnu::always_inline]] inline void* take_or_null_(std::size_t bytes, std::size_t alignment) noexcept {
    return alignment <= kMallocAlignment ? __builtin_malloc(bytes) : __builtin_aligned_alloc(alignment, bytes);
}

// The zeroed storage of bytes from calloc, or null when it refuses.  calloc
// of the C library writes zero only into a block of its own free list.  A
// block that it maps new comes from fresh pages of the kernel, which hold
// zero, so a large block costs no write.  The calloc of ThreadSanitizer
// writes zero into each block.  An alignment above the alignment of calloc
// ends the process.
[[nodiscard, gnu::always_inline]] inline void* take_zeroed_or_null_(std::size_t bytes, std::size_t alignment) noexcept {
    if (alignment > kMallocAlignment) [[unlikely]] {
        refuse_zeroed_alignment_(bytes, alignment);
    }
    return __builtin_calloc(1, bytes);
}

// The storage that a function of the C library gave, or out_of_memory for its
// null pointer.
[[nodiscard]] Result<void*, Refusal> taken_or_refused_(void* storage) noexcept {
    if (storage == nullptr) return err(AllocError::out_of_memory);
    return storage;
}

// The two takes with the reason of a refusal, for the cold path of each door.
[[nodiscard, gnu::cold, gnu::noinline]] Result<void*, Refusal> ask_storage_(std::size_t bytes,
                                                                            std::size_t alignment) noexcept {
    return taken_or_refused_(take_or_null_(bytes, alignment));
}

[[nodiscard, gnu::cold, gnu::noinline]] Result<void*, Refusal> ask_zeroed_storage_(std::size_t bytes,
                                                                                   std::size_t alignment) noexcept {
    return taken_or_refused_(take_zeroed_or_null_(bytes, alignment));
}

// Compares the bytes of a release with the bytes of the allocation, which the
// allocator of a sanitizer keeps for each block (the bytes of a release of
// foundation/core/Heap.h).  Other bytes end the process.  A block that the
// allocator does not own, such as one of a second release, passes to the free,
// which gives the report of the sanitizer.  A build with no sanitizer compares
// nothing, and the function is empty.  Complexity: O(1).
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
void compare_release_bytes_(void const* storage, std::size_t bytes) noexcept {
    if (__sanitizer_get_ownership(storage) == 0) return;
    std::size_t const taken = __sanitizer_get_allocated_size(storage);
    if (taken != bytes) [[unlikely]] {
        fatal("the allocation door got a block of {} bytes back with the count of {} bytes: an owner gives back the "
              "bytes of the layout of its allocation",
              taken, bytes);
    }
}
#else
[[gnu::always_inline]] inline void compare_release_bytes_(void const* /*storage*/, std::size_t /*bytes*/) noexcept {}
#endif

// The storage back to the allocator of the C library, whose free finds the
// size of the storage in its own record of the block.
[[gnu::always_inline]] inline void give_storage_(void* storage, ByteCount bytes) noexcept {
    compare_release_bytes_(storage, bytes.raw());
    __builtin_free(storage);
}

#endif

// The storage of the second request of a plain door, or the end of the process
// with the reason of its refusal.
[[nodiscard, gnu::cold, gnu::noinline, gnu::returns_nonnull]] void*
storage_or_end_(Result<void*, Refusal> second, std::size_t bytes, std::size_t alignment) noexcept {
    if (second.is_err()) {
        no_storage_(bytes, alignment, second.err().expect("the test above found a refusal"));
    }
    return std::move(second).expect("a take with no error holds storage");
}

}  // namespace

// Heap.h gives the declaration the attribute returns_nonnull.  GCC 16 at -O3
// still suggests the attribute for a function that has it, also when the
// definition spells it again, so the suggestion is off for these bodies.
//
// The two words come from a Layout (the words of a layout of Heap.h), so the
// bytes are above zero and the alignment is a power of two, and no body tests
// them again.
//
// Each take gives a pointer or null, so the path with storage builds no
// result.  Only a refusal asks a second time, for the reason.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsuggest-attribute=returns_nonnull"
void* heap_take_words_(std::size_t bytes, std::size_t alignment) noexcept {
    void* const storage = take_or_null_(bytes, alignment);
    if (storage == nullptr) [[unlikely]] {
        return storage_or_end_(ask_storage_(bytes, alignment), bytes, alignment);
    }
    return storage;
}

void* heap_take_zeroed_words_(std::size_t bytes, std::size_t alignment) noexcept {
    void* const storage = take_zeroed_or_null_(bytes, alignment);
    if (storage == nullptr) [[unlikely]] {
        return storage_or_end_(ask_zeroed_storage_(bytes, alignment), bytes, alignment);
    }
    return storage;
}
#pragma GCC diagnostic pop

// The bodies of the two doors that can fail: the same picks.  A refusal gives
// a null pointer to the door of Heap.h, which then asks again for the reason.
void* heap_try_take_words_(std::size_t bytes, std::size_t alignment) noexcept {
    return take_or_null_(bytes, alignment);
}

void* heap_try_take_zeroed_words_(std::size_t bytes, std::size_t alignment) noexcept {
    return take_zeroed_or_null_(bytes, alignment);
}

HeapTake heap_ask_again_(std::size_t bytes, std::size_t alignment) noexcept {
    return ask_storage_(bytes, alignment).map_err([](Refusal refusal) noexcept { return error_of_(refusal); });
}

HeapTake heap_ask_again_zeroed_(std::size_t bytes, std::size_t alignment) noexcept {
    return ask_zeroed_storage_(bytes, alignment).map_err([](Refusal refusal) noexcept { return error_of_(refusal); });
}

// The bytes of a layout can end inside a step of its alignment.  The
// allocator of the base takes them rounded up, and the allocator of the C
// library takes them as the allocation gave them.
void heap_release_(void* storage, ::foundation::alloc::Layout layout) noexcept {
#if defined(CRUCIBLE_HEAP_ON_HEARTH)
    give_storage_(storage, ::foundation::alloc::rounded_bytes_of(layout));
#else
    give_storage_(storage, layout.bytes());
#endif
}

void heap_release_storage_(void* storage, ByteCount bytes) noexcept { give_storage_(storage, bytes); }

#if defined(__SANITIZE_ADDRESS__)

// The bodies of the door of the spare storage of Heap.h, in a build with
// AddressSanitizer.
void heap_poison_(void const* first, std::size_t bytes) noexcept { ::foundation::os::poison_bytes(first, bytes); }

void heap_unpoison_(void const* first, std::size_t bytes) noexcept { ::foundation::os::unpoison_bytes(first, bytes); }

#endif

}  // namespace foundation::core::detail

// The default options of the sanitizer of the build.  The allocator of
// AddressSanitizer and of ThreadSanitizer ends the process at a request that
// it cannot give, unless allocator_may_return_null is set.  With the option,
// malloc, calloc and aligned_alloc give a null pointer, as the allocator of
// the C library does.  So the plain door ends the process through its own
// fatal exit with its text, and a door that can fail gives its error, in each
// build.  operator new of the C++ library still ends the process at such a
// request in AddressSanitizer.  The runtime reads the hook by its C name at
// its start, before main, and the options of the environment come after it,
// so an option of the environment wins.  An environment that sets
// allocator_may_return_null=0 thus brings back the end of the process in the
// allocator of the sanitizer, and a door that can fail then gives no error in
// that process.  The hook of AddressSanitizer also arms the pointer pair
// checks, which each unit of such a build compiles in (CMakeLists.txt, the
// pointer pair checks): with detect_invalid_pointer_pairs=2, an order compare
// or a subtraction of two addresses in two objects ends the process with a
// report, also in a run with no option in the environment.  Each executable
// of such a build links this file, because its link names the hook as a need
// (CMakeLists.txt, the link option of crucible_dialect).  The test launcher
// also gives each test the option at the end of ASAN_OPTIONS
// (utils/assay/loop/teststep.py, the environment), so an option of the
// environment does not turn the checks off there.  The hook of
// ThreadSanitizer keeps halt_on_error, so the first race ends each process
// of the tree, as the environment of the tests asks.  Each executable of a
// build with ThreadSanitizer links this file too, through the same link
// option with the name of its hook.  A library that the
// process loads after the start of the runtime gives no option.  The runtime
// declares each hook as a weak function, and this file declares it again
// with default visibility, so the executable exports it, and the runtime
// calls it.
#if defined(__SANITIZE_ADDRESS__)
extern "C" {
[[gnu::visibility("default")]] char const* __asan_default_options() noexcept;
}

char const* __asan_default_options() noexcept { return "allocator_may_return_null=1:detect_invalid_pointer_pairs=2"; }
#endif

#if defined(__SANITIZE_THREAD__)
extern "C" {
[[gnu::visibility("default")]] char const* __tsan_default_options() noexcept;
}

char const* __tsan_default_options() noexcept { return "allocator_may_return_null=1:halt_on_error=1"; }
#endif

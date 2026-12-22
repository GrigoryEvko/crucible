// The bodies of the allocation door of the Ref family
// (foundation/core/Heap.h).
//
// The door calls the allocator of the C library through the builtins of
// GCC, so the file includes no system header.  Each builtin compiles to a
// call of the function of the C library with the same name, and this member
// of the archive of foundation is the one member that imports malloc,
// calloc, aligned_alloc and free (rule R5, the doors of the rule
// artifact-symbols).
// The allocator of the C library owns the state of the
// heap, so the door issues no raw system call.  In a build with a sanitizer,
// each release body compares the bytes of the release with the bytes of the
// allocation.  The file then also holds the hook of the default options of
// the sanitizer, so its allocator gives a null pointer as the allocator of
// the C library does.

#include <foundation/core/Heap.h>

#include <foundation/core/Report.h>
#include <foundation/os/Poison.h>

#include <cstddef>

// The two reads of the allocator of a sanitizer that the release bodies call:
// whether it owns a block, and the bytes that the allocation of the block
// asked for.  AddressSanitizer and ThreadSanitizer share them.  Each
// declaration is noexcept, because a function of the runtime throws no
// exception.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
extern "C" {
int __sanitizer_get_ownership(void const volatile* storage) noexcept;
std::size_t __sanitizer_get_allocated_size(void const volatile* storage) noexcept;
}
#endif

namespace foundation::core::detail {

namespace {

// The alignment of each block of malloc of glibc on x86_64 and aarch64
// (MALLOC_ALIGNMENT, two words).  A larger alignment goes to
// aligned_alloc.
constexpr std::size_t kMallocAlignment = 16;

[[noreturn, gnu::cold, gnu::noinline]] void refuse_zeroed_alignment_(std::size_t bytes,
                                                                     std::size_t alignment) noexcept {
    fatal("the zeroed allocation door got a request of {} bytes at the alignment {}: calloc gives at most the "
          "alignment {}.  Take a layout of a smaller alignment, and align inside the block",
          bytes, alignment, kMallocAlignment);
}

// A request at the alignment of a huge page that gets no storage names the
// catalog entry of the remediation.
[[noreturn, gnu::cold, gnu::noinline]] void no_storage_(std::size_t bytes, std::size_t alignment) noexcept {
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
[[nodiscard, gnu::always_inline]] inline void* take_storage_(std::size_t bytes, std::size_t alignment) noexcept {
    return alignment <= kMallocAlignment ? __builtin_malloc(bytes) : __builtin_aligned_alloc(alignment, bytes);
}

// The zeroed storage of bytes from calloc, or null when it refuses.  calloc
// of the C library writes zero only into a block of its own free list.  A
// block that it maps new comes from fresh pages of the kernel, which hold
// zero, so a large block costs no write.  The calloc of ThreadSanitizer
// writes zero into each block.  An alignment above the alignment of calloc
// ends the process.
[[nodiscard, gnu::always_inline]] inline void* take_zeroed_storage_(std::size_t bytes, std::size_t alignment) noexcept {
    if (alignment > kMallocAlignment) [[unlikely]] {
        refuse_zeroed_alignment_(bytes, alignment);
    }
    return __builtin_calloc(1, bytes);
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

}  // namespace

// Heap.h gives the declaration the attribute returns_nonnull.  GCC 16 at -O3
// still suggests the attribute for a function that has it, also when the
// definition spells it again, so the suggestion is off for these bodies.
//
// The two words come from a Layout (the words of a layout of Heap.h), so the
// bytes are above zero and the alignment is a power of two, and no body tests
// them again.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsuggest-attribute=returns_nonnull"
void* heap_take_words_(std::size_t bytes, std::size_t alignment) noexcept {
    void* const storage = take_storage_(bytes, alignment);
    if (storage == nullptr) [[unlikely]] {
        no_storage_(bytes, alignment);
    }
    return storage;
}

void* heap_take_zeroed_words_(std::size_t bytes, std::size_t alignment) noexcept {
    void* const storage = take_zeroed_storage_(bytes, alignment);
    if (storage == nullptr) [[unlikely]] {
        no_storage_(bytes, alignment);
    }
    return storage;
}
#pragma GCC diagnostic pop

// The bodies of the two doors that can fail: the same picks, and the null
// pointer of a refusal goes back to the door of Heap.h, which gives the error.
void* heap_try_take_words_(std::size_t bytes, std::size_t alignment) noexcept {
    return take_storage_(bytes, alignment);
}

void* heap_try_take_zeroed_words_(std::size_t bytes, std::size_t alignment) noexcept {
    return take_zeroed_storage_(bytes, alignment);
}

// The free of the C library finds the size of the storage in its own record
// of the block, so each release body gives it the storage alone.
void heap_release_(void* storage, ::foundation::alloc::Layout layout) noexcept {
    compare_release_bytes_(storage, layout.bytes().raw());
    __builtin_free(storage);
}

void heap_release_storage_(void* storage, ::foundation::core::ByteCount bytes) noexcept {
    compare_release_bytes_(storage, bytes.raw());
    __builtin_free(storage);
}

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

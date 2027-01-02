// The bodies of the allocation door of the Ref family
// (foundation/core/Heap.h).
//
// The file holds two arms of the door, and the constant
// CRUCIBLE_HEAP_ON_HEARTH of the build picks one (cmake/HeapDoor.cmake).
//
// With the constant, the door takes each block from the allocator of the base
// (foundation/alloc/AmbientBlock.h), and it imports no function of the
// allocator of the C library.  The library foundation has the constant in each
// build with no AddressSanitizer and no ThreadSanitizer.
//
// With no constant, the door calls the allocator of the C library through the
// builtins of GCC, so the file includes no system header.  The runtime of the
// sanitizer puts its own allocator behind these names.  Each builtin compiles
// to a call of the function with the same name, and this member of the archive
// of foundation is the one member that imports malloc, calloc, aligned_alloc
// and free (rule R5, the doors of the rule artifact-symbols).  Each release
// body compares the bytes of the release with the bytes of the allocation.
// Two programs of test/ compile this arm with no sanitizer: the test of the
// clear of a secret in test/ct, which reads the block at the call of free, and
// the prover of the order proof, which links no library of the base.
//
// In a build with a sanitizer, the file also holds the hook of the default
// options of the sanitizer, so its allocator gives a null pointer as the
// allocator of the C library does.

// The arm of the file.  The file reads the constant of the build one time,
// before its first include, because foundation/core/Heap.h poisons the name.
#if defined(CRUCIBLE_HEAP_ON_HEARTH)
#define CRUCIBLE_TAKES_FROM_THE_BASE_ 1
#else
#define CRUCIBLE_TAKES_FROM_THE_BASE_ 0
#endif

#include <foundation/core/Heap.h>

#include <foundation/alloc/Layout.h>
#include <foundation/core/Report.h>
#include <foundation/os/Poison.h>
#if CRUCIBLE_TAKES_FROM_THE_BASE_
#include <foundation/alloc/AmbientBlock.h>
#include <foundation/alloc/TakeRefusal.h>
#endif

#include <cstddef>
#include <utility>

// The two reads of the allocator of a sanitizer that the release bodies call:
// whether it owns a block, and the bytes that the allocation of the block
// asked for.  AddressSanitizer and ThreadSanitizer share them.  Each
// declaration is noexcept, because a function of the runtime throws no
// exception.
#if (defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)) && !CRUCIBLE_TAKES_FROM_THE_BASE_
extern "C" {
int __sanitizer_get_ownership(void const volatile* storage) noexcept;
std::size_t __sanitizer_get_allocated_size(void const volatile* storage) noexcept;
}
#endif

namespace foundation::core::detail {

// The sign of the arm for the linker.  Each link of foundation names the sign
// of the arm that the build picked as a need (cmake/HeapDoor.cmake), so the
// linker takes this member from the archive of foundation.  A body of the
// other arm in the same link then defines each function of the door two times,
// and the link fails.
#if CRUCIBLE_TAKES_FROM_THE_BASE_
void heap_door_of_the_base_() noexcept;
void heap_door_of_the_base_() noexcept {}
#else
void heap_door_of_the_c_library_() noexcept;
void heap_door_of_the_c_library_() noexcept {}
#endif

namespace {

using ::foundation::alloc::AllocError;

#if CRUCIBLE_TAKES_FROM_THE_BASE_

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

// A take that starts again from the two words of a request.
using ColdTake = void* (*)(std::size_t, std::size_t) noexcept;

// The block of a request from the bin of its class.  An empty bin leaves for the
// take TakeSlot, and a request of more than 2 MiB for the take TakeLarge.  It is the
// whole hot path of the two plain takes, and it writes nothing when it leaves.  So
// a cold take gets the two words of the request as they came, and the hot path
// needs no frame, no spill and no test of a null pointer.
template <ColdTake TakeSlot, ColdTake TakeLarge>
[[nodiscard, gnu::always_inline]] inline void* take_ready_block_(std::size_t bytes, std::size_t alignment) noexcept {
    using Door = ::foundation::alloc::detail::ConstantBlockDoor;
    Option<::foundation::alloc::SizeClass> const size_class = ::foundation::alloc::detail::class_of_last_byte_(
        ::foundation::alloc::detail::last_byte_of_request_(bytes, alignment));
    if (size_class.is_none()) [[unlikely]] {
        return TakeLarge(bytes, alignment);
    }
    ::foundation::alloc::SizeClass const found =
        Option<::foundation::alloc::SizeClass>{size_class}.expect("the test above found a class");
    ::foundation::alloc::HeapFront& front = ::foundation::alloc::current_front();
    if (!Door::holds_block(front, found)) [[unlikely]] {
        return TakeSlot(bytes, alignment);
    }
    return __builtin_bit_cast(void*, Door::pop(front, found));
}

// The storage of bytes at the alignment from a slab or from the span source, or
// null when the allocator refuses.  The alignment of a Layout is at most 2 MiB, where
// each span starts, so this take tests no alignment.
[[nodiscard, gnu::always_inline]] inline void* take_or_null_(std::size_t bytes, std::size_t alignment) noexcept {
    return __builtin_bit_cast(void*,
                              ::foundation::alloc::detail::AmbientBlockDoor::take(rounded_request_(bytes, alignment)));
}
// The same for a request of more than 2 MiB, from the large blocks first.  It needs
// more registers, so a refill of a bin does not share a function with it.
[[nodiscard, gnu::always_inline]] inline void* take_large_or_null_(std::size_t bytes, std::size_t alignment) noexcept {
    return __builtin_bit_cast(void*, ::foundation::alloc::detail::AmbientBlockDoor::take_large(
                                         rounded_request_(bytes, alignment), alignment));
}

// The same storage for a thread that writes its first written_now bytes now and that
// can wait, or null when the allocator refuses (the huge pages of a take of
// foundation/alloc/Spans.h).
[[nodiscard]] void* take_huge_or_null_(std::size_t bytes, std::size_t alignment, ByteCount written_now,
                                       Block block) noexcept {
    return __builtin_bit_cast(void*, ::foundation::alloc::detail::AmbientBlockDoor::take_huge(
                                         rounded_request_(bytes, alignment), written_now, block));
}

// True when a slot holds the block of a request.  A slot keeps the bytes of
// its last owner, so a zeroed door writes zero into them.  A larger block is a
// span, which knows its old bytes, so its own zeroed take clears those alone
// (zero and poison of foundation/alloc/Spans.h).
[[nodiscard, gnu::always_inline]] inline bool is_slot_request_(std::size_t bytes, std::size_t alignment) noexcept {
    return rounded_request_(bytes, alignment).raw() <= ::foundation::alloc::kLargestSlotBytes;
}

// The zeroed storage of bytes, or null when the allocator refuses.  The bytes
// come from a Layout, so they are above zero, as the clear asks.  The size
// decides one time, before the take: a test of the size after the take joins
// the test of null, and -fharden-compares doubles the compound condition.
[[nodiscard, gnu::always_inline]] inline void* take_zeroed_or_null_(std::size_t bytes, std::size_t alignment) noexcept {
    if (!is_slot_request_(bytes, alignment)) [[unlikely]] {
        using Door = ::foundation::alloc::detail::AmbientBlockDoor;
        ByteCount const rounded = rounded_request_(bytes, alignment);
        ::foundation::alloc::AddressWord const large = Door::take_zeroed_large(rounded, alignment);
        return __builtin_bit_cast(void*, large == ::foundation::alloc::AddressWord{0} ? Door::take_zeroed_span(rounded)
                                                                                      : large);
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
    CRUCIBLE_TRY(first,
                 ::foundation::alloc::detail::AmbientBlockDoor::take_or_refusal(rounded_request_(bytes, alignment)));
    return __builtin_bit_cast(void*, first);
}

[[nodiscard, gnu::cold, gnu::noinline]] Result<void*, Refusal> ask_zeroed_storage_(std::size_t bytes,
                                                                                   std::size_t alignment) noexcept {
    if (!is_slot_request_(bytes, alignment)) {
        CRUCIBLE_TRY(first, ::foundation::alloc::detail::AmbientBlockDoor::take_zeroed_span_or_refusal(
                                rounded_request_(bytes, alignment)));
        return __builtin_bit_cast(void*, first);
    }
    CRUCIBLE_TRY(storage, ask_storage_(bytes, alignment));
    zeroize_storage_(storage, bytes);
    return storage;
}

// The two cold paths of a release.  Each one starts the release again from its two
// words.  The first one has a full bin, a block of another heap whose envelope is
// full or not open, and an address that the allocator refuses.  The second one has a
// large block and a span.  A program calls it for each large block, so it has no mark for
// cold code.
[[gnu::cold, gnu::noinline]] void give_slot_cold_(void* storage, ByteCount bytes) noexcept {
    ::foundation::alloc::detail::AmbientBlockDoor::release(
        __builtin_bit_cast(::foundation::alloc::AddressWord, storage), bytes);
}
[[gnu::noinline]] void give_large_apart_(void* storage, ByteCount bytes) noexcept {
    ::foundation::alloc::detail::AmbientBlockDoor::release_large(
        __builtin_bit_cast(::foundation::alloc::AddressWord, storage), bytes);
}

// The storage of the rounded bytes back to the allocator of the base.  The hot
// path changes nothing when it releases nothing, so a cold path gets the same words.
[[gnu::always_inline]] inline void give_storage_(void* storage, ByteCount bytes) noexcept {
    Option<::foundation::alloc::SizeClass> const size_class = ::foundation::alloc::class_of_rounded_bytes(bytes);
    if (size_class.is_none()) [[unlikely]] {
        return give_large_apart_(storage, bytes);
    }
    if (!::foundation::alloc::detail::AmbientBlockDoor::try_release(
            __builtin_bit_cast(::foundation::alloc::AddressWord, storage),
            Option<::foundation::alloc::SizeClass>{size_class}.expect("the test above found a class"))) [[unlikely]] {
        give_slot_cold_(storage, bytes);
    }
}

#else

// The alignment of each block of malloc and of calloc of glibc on x86_64 and
// aarch64 (MALLOC_ALIGNMENT, two words).  A larger alignment goes to
// aligned_alloc.
constexpr std::size_t kMallocAlignment = 16;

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

// The bytes that this arm asks the C library for.  The bytes of a layout can end
// inside a step of its alignment, and the aligned_alloc of a sanitizer refuses such
// a request.  So a request of aligned_alloc rounds the bytes up to a whole count of
// the alignment.  A request of malloc keeps its bytes, and a sanitizer then finds an
// access past the last one.  Each take and each release read this function, so the
// two name the same bytes.
[[nodiscard, gnu::always_inline]] inline std::size_t asked_bytes_(std::size_t bytes, std::size_t alignment) noexcept {
    return alignment <= kMallocAlignment ? bytes : (bytes + (alignment - 1)) & ~(alignment - 1);
}

// The storage of bytes at the alignment from the allocator of the C library,
// or null when it refuses: malloc up to its own alignment, and aligned_alloc
// above it.  The plain door and the door that can fail share it, so the two
// take the same pick.
[[nodiscard, gnu::always_inline]] inline void* take_or_null_(std::size_t bytes, std::size_t alignment) noexcept {
    return alignment <= kMallocAlignment ? __builtin_malloc(bytes)
                                         : __builtin_aligned_alloc(alignment, asked_bytes_(bytes, alignment));
}

// The allocator of a sanitizer picks the pages of its blocks itself, so the take
// for a thread that can wait gives its plain block.
[[nodiscard]] void* take_huge_or_null_(std::size_t bytes, std::size_t alignment, ByteCount /*written_now*/,
                                       Block /*block*/) noexcept {
    return take_or_null_(bytes, alignment);
}

// The zeroed storage of bytes, or null when the allocator refuses.  Up to its
// own alignment, calloc of the C library writes zero only into a block of its
// own free list: a block that it maps new comes from fresh pages of the
// kernel, which hold zero.  The C library has no zeroed form of aligned_alloc,
// so the door writes zero into each byte of a block at a larger alignment.
[[nodiscard, gnu::always_inline]] inline void* take_zeroed_or_null_(std::size_t bytes, std::size_t alignment) noexcept {
    if (alignment <= kMallocAlignment) return __builtin_calloc(1, bytes);
    void* const storage = __builtin_aligned_alloc(alignment, asked_bytes_(bytes, alignment));
    if (storage == nullptr) [[unlikely]] {
        return nullptr;
    }
    zeroize_storage_(storage, bytes);
    return storage;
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
#if CRUCIBLE_TAKES_FROM_THE_BASE_
namespace {

// The paths of the plain take behind the bins, with the end of the process at a
// refusal: the refill of a bin and the claim of a heap, and a large block or a span.
// Each one starts the take again from its two words.  A large block comes at each take
// from the second one, so that path has no mark for cold code, which would make it small
// and not fast.
[[nodiscard, gnu::cold, gnu::noinline, gnu::returns_nonnull]] void* take_slot_cold_(std::size_t bytes,
                                                                                    std::size_t alignment) noexcept {
    void* const storage = take_or_null_(bytes, alignment);
    if (storage == nullptr) [[unlikely]] {
        return storage_or_end_(ask_storage_(bytes, alignment), bytes, alignment);
    }
    return storage;
}
[[nodiscard, gnu::noinline, gnu::returns_nonnull]] void* take_large_apart_(std::size_t bytes,
                                                                           std::size_t alignment) noexcept {
    // A larger alignment asks the bins and the spans, and this test comes before each register that the large blocks need.
    if (alignment > ::foundation::alloc::kGranuleBytes) [[unlikely]]
        return take_slot_cold_(bytes, alignment);
    void* const storage = take_large_or_null_(bytes, alignment);
    if (storage == nullptr) [[unlikely]] {
        return storage_or_end_(ask_storage_(bytes, alignment), bytes, alignment);
    }
    return storage;
}

// The same paths for the take that can fail, with a null pointer for a refusal.
[[nodiscard, gnu::cold, gnu::noinline]] void* try_take_slot_cold_(std::size_t bytes, std::size_t alignment) noexcept {
    return take_or_null_(bytes, alignment);
}
[[nodiscard, gnu::noinline]] void* try_take_large_apart_(std::size_t bytes, std::size_t alignment) noexcept {
    if (alignment > ::foundation::alloc::kGranuleBytes) [[unlikely]]
        return try_take_slot_cold_(bytes, alignment);
    return take_large_or_null_(bytes, alignment);
}

// The same paths for the take of a block that goes back by its address alone.
[[nodiscard, gnu::cold, gnu::noinline]] void* try_take_of_address_cold_(std::size_t bytes,
                                                                        std::size_t alignment) noexcept {
    return __builtin_bit_cast(void*,
                              ::foundation::alloc::detail::take_of_address_cold_(rounded_request_(bytes, alignment)));
}
[[nodiscard, gnu::noinline]] void* try_take_large_of_address_apart_(std::size_t bytes, std::size_t alignment) noexcept {
    return __builtin_bit_cast(void*,
                              ::foundation::alloc::detail::take_large_of_address_(rounded_request_(bytes, alignment)));
}

}  // namespace

void* heap_take_words_(RawDoorWords::Bytes asked, RawDoorWords::Alignment aligned) noexcept {
    return take_ready_block_<take_slot_cold_, take_large_apart_>(std::to_underlying(asked),
                                                                 std::to_underlying(aligned));
}
#else
void* heap_take_words_(RawDoorWords::Bytes asked, RawDoorWords::Alignment aligned) noexcept {
    std::size_t const bytes = std::to_underlying(asked);
    std::size_t const alignment = std::to_underlying(aligned);
    void* const storage = take_or_null_(bytes, alignment);
    if (storage == nullptr) [[unlikely]] {
        return storage_or_end_(ask_storage_(bytes, alignment), bytes, alignment);
    }
    return storage;
}
#endif

void* heap_take_zeroed_words_(RawDoorWords::Bytes asked, RawDoorWords::Alignment aligned) noexcept {
    std::size_t const bytes = std::to_underlying(asked);
    std::size_t const alignment = std::to_underlying(aligned);
    void* const storage = take_zeroed_or_null_(bytes, alignment);
    if (storage == nullptr) [[unlikely]] {
        return storage_or_end_(ask_zeroed_storage_(bytes, alignment), bytes, alignment);
    }
    return storage;
}
#pragma GCC diagnostic pop

// The bodies of the doors that can fail: the same picks.  A refusal gives
// a null pointer to the door of Heap.h, which then asks again for the reason.
void* heap_try_take_words_(RawDoorWords::Bytes asked, RawDoorWords::Alignment aligned) noexcept {
    std::size_t const bytes = std::to_underlying(asked);
    std::size_t const alignment = std::to_underlying(aligned);
#if CRUCIBLE_TAKES_FROM_THE_BASE_
    return take_ready_block_<try_take_slot_cold_, try_take_large_apart_>(bytes, alignment);
#else
    return take_or_null_(bytes, alignment);
#endif
}

void* heap_try_take_huge_words_(RawDoorWords::Bytes asked, RawDoorWords::Alignment aligned,
                                RawDoorWords::WrittenNow written_now, Block block) noexcept {
    return take_huge_or_null_(std::to_underlying(asked), std::to_underlying(aligned),
                              ByteCount{std::to_underlying(written_now)}, block);
}

void* heap_try_take_zeroed_words_(RawDoorWords::Bytes asked, RawDoorWords::Alignment aligned) noexcept {
    return take_zeroed_or_null_(std::to_underlying(asked), std::to_underlying(aligned));
}

HeapTake heap_ask_again_(RawDoorWords::Bytes asked, RawDoorWords::Alignment aligned) noexcept {
    return ask_storage_(std::to_underlying(asked), std::to_underlying(aligned)).map_err([](Refusal refusal) noexcept {
        return error_of_(refusal);
    });
}

HeapTake heap_ask_again_zeroed_(RawDoorWords::Bytes asked, RawDoorWords::Alignment aligned) noexcept {
    return ask_zeroed_storage_(std::to_underlying(asked), std::to_underlying(aligned))
        .map_err([](Refusal refusal) noexcept { return error_of_(refusal); });
}

// The bytes of a layout can end inside a step of its alignment.  The
// allocator of the base takes them rounded up, and the allocator of the C
// library takes the bytes that the allocation asked for (asked_bytes_).
void heap_release_(void* storage, RawDoorWords::Given given) noexcept {
#if CRUCIBLE_TAKES_FROM_THE_BASE_
    give_storage_(storage, ::foundation::alloc::rounded_bytes_of(given.layout_));
#else
    give_storage_(storage, ByteCount{asked_bytes_(given.layout_.bytes().raw(), given.layout_.alignment().value())});
#endif
}

void heap_release_storage_(void* storage, RawDoorWords::Bytes rounded) noexcept {
    give_storage_(storage, ByteCount{std::to_underlying(rounded)});
}

// The bodies of the two doors of a block that goes back by its address alone.  The allocator of the C library finds the
// bytes of each block itself.
void* heap_try_take_of_address_(RawDoorWords::Bytes asked) noexcept {
    std::size_t const bytes = std::to_underlying(asked);
#if CRUCIBLE_TAKES_FROM_THE_BASE_
    return take_ready_block_<try_take_of_address_cold_, try_take_large_of_address_apart_>(bytes,
                                                                                          kAddressBlockAlignment);
#else
    return take_or_null_(bytes, kAddressBlockAlignment);
#endif
}

void heap_release_address_(void* storage) noexcept {
#if CRUCIBLE_TAKES_FROM_THE_BASE_
    ::foundation::alloc::detail::AmbientBlockDoor::release_address(
        __builtin_bit_cast(::foundation::alloc::AddressWord, storage));
#else
    __builtin_free(storage);
#endif
}

bool heap_holds_address_([[maybe_unused]] void const* storage) noexcept {
#if CRUCIBLE_TAKES_FROM_THE_BASE_
    return ::foundation::alloc::detail::AmbientBlockDoor::holds_address(
        __builtin_bit_cast(::foundation::alloc::AddressWord, storage));
#else
    return true;
#endif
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

// The C symbols memcpy, memmove, memset and memcmp of the base, on the forms
// of foundation/core/MemoryForms.h at the level of the build.
//
// GCC emits a call of these symbols for each copy of a struct and for each
// builtin of a count that is not constant, also under ASan and TSan.  This
// file is the library foundation_memory, and foundation gives each program
// and each shared library that links it the library as a whole archive
// (CMakeLists.txt).  The definitions are then in a regular object of each
// link, and a regular object wins over each shared definition: the one of
// glibc, and the interceptor of libasan and of libtsan.  A member of a plain
// archive would lose to them, because the link takes a shared definition
// first when the runtime comes first on the line.
//
// Each symbol is hidden.  So each call of the link binds to it, and no
// program and no shared library of the base exports it.  Python, PyTorch and
// each other library of the process keep the symbols of glibc.
//
// GCC can also expand a copy or a fill of a count that is not constant into
// its own form, with no call: at -march=native on a core with fast short rep
// movsb, code that GCC compiles for size, such as cold code, holds an inline
// rep movsb or rep stosb.  Such a site runs no body of this file, so a count
// of the calls of these symbols does not count it.  In a build with a
// sanitizer each such site is a call of the symbol.  The patch 0017 of
// utils/toolchain/gcc/patches keeps each memcpy and each memset of the source
// a call, and -mstringop-strategy=libcall of CMakeLists.txt does it for the
// copy of a whole struct.
//
// memcpy runs the body of memmove, so an overlap of its two ranges gives the
// bytes of the source at run time.  In the lean build the two names have one
// address.  That is no permission to overlap the ranges of memcpy:
// GCC treats each call of memcpy as a call with two ranges apart at the call
// site, so a caller of the base passes no overlapping ranges to memcpy.
// Where an overlap can occur, the base calls memmove.  A build with the
// test oracles, which is each build with a sanitizer, ends the process at a
// memcpy whose two ranges overlap (MemoryProfile of MemoryForms.h), through
// the report of src/foundation/os/MemoryReport.cpp.  Two equal ranges pass,
// because GCC copies a struct onto itself with memcpy.
//
// Under AddressSanitizer each symbol also compares each whole range with the
// shadow before its first access.  A bad byte then gets one access of one
// byte, which the sanitizer checks, so its report names the first bad byte
// and the kind of the access.  The vector loads of the forms would name the
// start of a load, and memcmp stops at the first difference, so a range that
// runs past its block after it would get no report.  The lean build compiles
// none of these checks.
//
// The start step memory_facts of foundation/StartOrder.h reads the vendor and
// the cache of level 3 that CPUID names, and it writes the count from which a
// copy of two ranges apart stores past the caches (memory_starts_ of
// MemoryForms.h, by the rule of foundation/os/StreamStart.h).  Before the step
// the count is the largest count, so a copy of an earlier start step stores
// through the caches, with the same bytes
// (test/foundation/test_os_memory_start.cpp).  The object also holds the count
// of a clear, which the symbol memset does not read: the span source of the
// allocator does (src/foundation/alloc/Spans.cpp).
//
// The unit compiles with -ffreestanding and -fno-tree-loop-distribute-patterns
// (CMakeLists.txt), so GCC turns no loop of a form into a call of the symbol
// that the form implements.  Under ASan and TSan each load and each store of a
// form that GCC emits carries the check of the build.  GCC gives no check to a
// builtin of the target, so a form gives each chunk that it stores past the
// caches to the sanitizer first (foundation/core/BuiltinAccess.h), and it takes
// no masked access (MemoryProfile).  The runtime then sees each copy of the
// base.  The file includes no system header.

#include <foundation/StartOrder.h>
#include <foundation/core/MemoryCalls.h>
#include <foundation/core/MemoryForms.h>
#include <foundation/os/StreamStart.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os::detail {

// The start fact, with no store past the caches before the start step: a copy
// before the step gives the same bytes.
[[gnu::visibility("hidden")]] constinit StreamStarts memory_starts_{};

namespace {

// The hook of the start fact, at the start step memory_facts of
// foundation/StartOrder.h: the starts of the calling core
// (foundation/os/StreamStart.h).  A hypervisor can give the words of another
// cache, which changes the speed of a long copy and never its bytes.  The hook
// holds the words of CPUID in its frame, and a guard of the frame would import
// __stack_chk_fail of glibc into the memory symbols, which import nothing.
// The hook holds no buffer and runs one time, so it takes no guard.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::memory_facts)),
  gnu::no_stack_protector]] void
load_memory_facts() noexcept {
#if defined(__x86_64__)
    StreamStarts const starts = read_stream_starts();
    __atomic_store_n(&memory_starts_.copy, starts.copy, __ATOMIC_RELEASE);
    __atomic_store_n(&memory_starts_.clear, starts.clear, __ATOMIC_RELEASE);
#endif
}

}  // namespace

}  // namespace foundation::os::detail

#if defined(__SANITIZE_ADDRESS__)

extern "C" {

// The door of the runtime of AddressSanitizer: the first poisoned byte of a
// range, or null for a range with none.
void* __asan_region_is_poisoned(void const volatile* start, std::size_t size);

}  // extern "C"

#endif

namespace foundation::os::detail {

namespace {

#if defined(__SANITIZE_ADDRESS__)

// One read of one byte, which AddressSanitizer checks.
[[gnu::cold, gnu::noinline]] void read_byte_checked_(unsigned char const volatile* at) noexcept {
    static_cast<void>(*at);
}

// One write of one byte, which AddressSanitizer checks before the store.
[[gnu::cold, gnu::noinline]] void write_byte_checked_(unsigned char volatile* at) noexcept { *at = 0; }

#endif

// The checks of the ranges of one call of a symbol in a build with the shadow
// (MemoryProfile::checks_shadow), and nothing in each other build.  A range
// of no byte has no check.
[[gnu::always_inline]] inline void check_read_range_(unsigned char const* from, std::size_t size) noexcept {
#if defined(__SANITIZE_ADDRESS__)
    if constexpr (kMemoryProfile.checks_shadow) {
        if (size == 0) return;
        void const* const poisoned = __asan_region_is_poisoned(from, size);
        if (poisoned != nullptr) [[unlikely]]
            read_byte_checked_(static_cast<unsigned char const*>(poisoned));
    }
#else
    static_cast<void>(from);
    static_cast<void>(size);
#endif
}

[[gnu::always_inline]] inline void check_write_range_(unsigned char* to, std::size_t size) noexcept {
#if defined(__SANITIZE_ADDRESS__)
    if constexpr (kMemoryProfile.checks_shadow) {
        if (size == 0) return;
        void* const poisoned = __asan_region_is_poisoned(to, size);
        if (poisoned != nullptr) [[unlikely]]
            write_byte_checked_(static_cast<unsigned char*>(poisoned));
    }
#else
    static_cast<void>(to);
    static_cast<void>(size);
#endif
}

// The alignment of each symbol with a body: a power of two that is not less
// than its size at each level.  The symbol then stands whole in one page of
// code at each link order (test/shape/check_symbol_places.py).  A core fetches a
// path that runs over the end of a page slower, so without the alignment the
// code that links before a symbol sets the cost of a short call: a compare of 16
// bytes takes 2.2 ns inside a page and 2.6 ns over its end.  In the lean build
// memmove is a second name of memcpy, so it stands where memcpy stands.  A copy
// that stores each long run past the caches holds one loop, so half the
// alignment is sufficient for it.
constexpr std::size_t kCopyAlignment = 2048;
constexpr std::size_t kPastCacheCopyAlignment = 1024;
constexpr std::size_t kFillAlignment = 1024;
constexpr std::size_t kCompareAlignment = 2048;
constexpr std::size_t kEqualAlignment = 1024;

// The place of the blocks of a copy.  A copy jumps to the block of its size
// class, and a core fetches a short block slower when the block runs over the
// end of a cache line.  With no rule each change of a form moves the blocks, and
// the copies of some other size lose about 0.5 ns.  With chunks of 64 bytes each
// jump of a copy goes to a multiple of 32 bytes, so no short block has that cost.
// A copy of 8 to 15 bytes then takes 3.4 ns and not 3.8 ns.  A loop also starts
// at such a place: a copy of 2048 bytes between two alignments then takes 33 ns
// and not 35 ns, with fewer stalls of the back end.  Some moves of 4 to 16 KiB
// between two alignments take 3 to 5 percent more with these places, and the cause
// is not found: no start of their loops is fast in each build.
//
// Only the copies of this level have these places, because some other calls lose
// with them.  A compare of at most 32 bytes then runs through the padding, and it
// takes 21 percent more.  With chunks of 32 bytes a copy of 16 to 31 bytes takes 15
// percent more in each of four link orders.  The attribute adds this one option to
// those of the unit.
#if defined(__AVX512F__)
#define CRUCIBLE_COPY_PLACES gnu::optimize("align-labels=32")
#else
#define CRUCIBLE_COPY_PLACES
#endif

// The checks of a copy of two ranges apart, as memcpy makes them.
[[gnu::always_inline]] inline void check_apart_(unsigned char* to, unsigned char const* from,
                                                std::size_t size) noexcept {
    if constexpr (kMemoryProfile.checks_overlap) {
        if (overlaps_(to, from, size)) [[unlikely]]
            refuse_overlap_(to, from, size);
    }
    check_read_range_(from, size);
    check_write_range_(to, size);
}

}  // namespace

// The bodies of the typed entries (foundation/core/MemoryCalls.h).  Each one
// makes the checks of the symbol that it stands for, and it has an alignment as
// that symbol has.

[[gnu::aligned(kCopyAlignment), CRUCIBLE_COPY_PLACES]] void
copy_apart_by_fact_out_(unsigned char* to, unsigned char const* from, std::size_t size) noexcept {
    check_apart_(to, from, size);
    copy_apart_bytes_<StoreClass::by_start_fact>(to, from, size);
}

[[gnu::aligned(kCopyAlignment), CRUCIBLE_COPY_PLACES]] void
copy_apart_through_caches_out_(unsigned char* to, unsigned char const* from, std::size_t size) noexcept {
    check_apart_(to, from, size);
    copy_apart_bytes_<StoreClass::through_caches>(to, from, size);
}

[[gnu::aligned(kPastCacheCopyAlignment), CRUCIBLE_COPY_PLACES]] void
copy_apart_past_caches_out_(unsigned char* to, unsigned char const* from, std::size_t size) noexcept {
    check_apart_(to, from, size);
    copy_apart_bytes_<StoreClass::past_caches>(to, from, size);
}

[[gnu::aligned(kPastCacheCopyAlignment), CRUCIBLE_COPY_PLACES]] void
copy_apart_unfenced_out_(unsigned char* to, unsigned char const* from, std::size_t size) noexcept {
    check_apart_(to, from, size);
    if (size > 8 * kMemoryChunkBytes) {
        copy_up_<LoopStores::past_caches_unfenced>(to, from, size);
    } else {
        copy_apart_bytes_<StoreClass::through_caches>(to, from, size);
    }
}

[[gnu::aligned(kCopyAlignment), CRUCIBLE_COPY_PLACES]] void
move_bytes_out_(unsigned char* to, unsigned char const* from, std::size_t size) noexcept {
    check_read_range_(from, size);
    check_write_range_(to, size);
    copy_bytes_(to, from, size);
}

[[gnu::aligned(kFillAlignment)]] void fill_bytes_out_(unsigned char* to, unsigned char value,
                                                      std::size_t size) noexcept {
    check_write_range_(to, size);
    fill_bytes_(to, value, size);
}

[[gnu::aligned(kFillAlignment)]] void fill_past_caches_out_(unsigned char* to, unsigned char value,
                                                            std::size_t size) noexcept {
    check_write_range_(to, size);
    fill_bytes_<StoreClass::past_caches>(to, value, size);
}

[[gnu::aligned(kFillAlignment)]] void fill_unfenced_out_(unsigned char* to, unsigned char value,
                                                         std::size_t size) noexcept {
    check_write_range_(to, size);
    if (size > 8 * kMemoryChunkBytes) {
        fill_long_<LoopStores::past_caches_unfenced>(to, spread_chunk_(value), size);
    } else {
        fill_bytes_(to, value, size);
    }
}

[[gnu::aligned(kFillAlignment)]] void fill_words_out_(unsigned char* to, std::size_t count,
                                                      std::uint16_t word) noexcept {
    check_write_range_(to, count * sizeof(word));
    fill_words_(to, count, word);
}

[[gnu::aligned(kFillAlignment)]] void fill_words_out_(unsigned char* to, std::size_t count,
                                                      std::uint32_t word) noexcept {
    check_write_range_(to, count * sizeof(word));
    fill_words_(to, count, word);
}

[[gnu::aligned(kFillAlignment)]] void fill_words_out_(unsigned char* to, std::size_t count,
                                                      std::uint64_t word) noexcept {
    check_write_range_(to, count * sizeof(word));
    fill_words_(to, count, word);
}

[[gnu::aligned(kCompareAlignment)]] int compare_bytes_out_(unsigned char const* left, unsigned char const* right,
                                                           std::size_t size) noexcept {
    check_read_range_(left, size);
    check_read_range_(right, size);
    return compare_bytes_(left, right, size);
}

// The equality has no C symbol beside it: GCC emits a call of memcmp for
// __builtin_bcmp too, so no code of the base would reach a symbol bcmp.  The bit cast
// builds the answer with no call of its constructor.  The constructor takes the address
// of the answer, and a build with a stack protector then guards the frame, which
// imports __stack_chk_fail of glibc into the memory symbols.
[[gnu::aligned(kEqualAlignment)]] RunEquality equate_bytes_out_(unsigned char const* left, unsigned char const* right,
                                                                std::size_t size) noexcept {
    check_read_range_(left, size);
    check_read_range_(right, size);
    return __builtin_bit_cast(RunEquality, unequal_bytes_(left, right, size));
}

[[gnu::aligned(kCompareAlignment)]] std::size_t find_byte_out_(unsigned char const* text, std::size_t size,
                                                               unsigned char byte) noexcept {
    check_read_range_(text, size);
    return find_byte_(text, size, byte);
}

[[gnu::aligned(kCompareAlignment)]] std::size_t find_bytes_out_(unsigned char const* text, std::size_t size,
                                                                unsigned char const* needle,
                                                                std::size_t needle_size) noexcept {
    check_read_range_(text, size);
    check_read_range_(needle, needle_size);
    return find_bytes_(text, size, needle, needle_size);
}

}  // namespace foundation::os::detail

extern "C" {

[[gnu::visibility("hidden"), gnu::aligned(::foundation::os::detail::kCopyAlignment), CRUCIBLE_COPY_PLACES]] void*
memcpy(void* to, void const* from, std::size_t size) noexcept;
[[gnu::visibility("hidden")]] void* memmove(void* to, void const* from, std::size_t size) noexcept;
[[gnu::visibility("hidden"), gnu::aligned(::foundation::os::detail::kFillAlignment)]] void*
memset(void* to, int value, std::size_t size) noexcept;
[[gnu::visibility("hidden"), gnu::aligned(::foundation::os::detail::kCompareAlignment)]] int
memcmp(void const* left, void const* right, std::size_t size) noexcept;

}  // extern "C"

void* memcpy(void* to, void const* from, std::size_t size) noexcept {
    namespace memory = ::foundation::os::detail;
    unsigned char* const target = static_cast<unsigned char*>(to);
    unsigned char const* const source = static_cast<unsigned char const*>(from);
    if constexpr (memory::kMemoryProfile.checks_overlap) {
        if (memory::overlaps_(target, source, size)) [[unlikely]]
            memory::refuse_overlap_(target, source, size);
    }
    memory::check_read_range_(source, size);
    memory::check_write_range_(target, size);
    memory::copy_bytes_(target, source, size);
    return to;
}

// memmove has a body of its own only in a build with the test oracles: memcpy
// refuses an overlap there, and memmove must take it.  In each other build the
// two run the same code, so memmove is an alias of memcpy: one address, one
// body and no jump.  An attribute takes no constant as its condition, so the
// unit reads the macro of has_test_oracles, and the assertion of each arm ties
// the arm to the profile.
#if defined(CRUCIBLE_QTT_TRACK_CONSUME) && CRUCIBLE_QTT_TRACK_CONSUME
static_assert(::foundation::os::detail::kMemoryProfile.checks_overlap,
              "memmove has a body of its own only beside a memcpy that refuses an overlap");
void* memmove(void* to, void const* from, std::size_t size) noexcept {
    namespace memory = ::foundation::os::detail;
    unsigned char* const target = static_cast<unsigned char*>(to);
    unsigned char const* const source = static_cast<unsigned char const*>(from);
    memory::check_read_range_(source, size);
    memory::check_write_range_(target, size);
    memory::copy_bytes_(target, source, size);
    return to;
}
#else
static_assert(!::foundation::os::detail::kMemoryProfile.checks_overlap,
              "memmove cannot be an alias of a memcpy that refuses an overlap");
extern "C" [[gnu::alias("memcpy")]] void* memmove(void* to, void const* from, std::size_t size) noexcept;
#endif

// The C interface gives the byte as an int, and the fill takes its low 8
// bits, as the C standard states.  The bits of the int as unsigned, masked to
// 8 bits, give the byte with no cast that drops bits in silence.
void* memset(void* to, int value, std::size_t size) noexcept {
    unsigned const bits = __builtin_bit_cast(unsigned, value);
    unsigned char* const target = static_cast<unsigned char*>(to);
    ::foundation::os::detail::check_write_range_(target, size);
    ::foundation::os::detail::fill_bytes_(target, static_cast<unsigned char>(bits & 0xFFU), size);
    return to;
}

int memcmp(void const* left, void const* right, std::size_t size) noexcept {
    unsigned char const* const left_bytes = static_cast<unsigned char const*>(left);
    unsigned char const* const right_bytes = static_cast<unsigned char const*>(right);
    ::foundation::os::detail::check_read_range_(left_bytes, size);
    ::foundation::os::detail::check_read_range_(right_bytes, size);
    return ::foundation::os::detail::compare_bytes_(left_bytes, right_bytes, size);
}

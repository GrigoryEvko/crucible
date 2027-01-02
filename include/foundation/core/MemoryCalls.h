#pragma once

// The declarations of the bodies of the memory floor for a run-time count.
//
// Each body stands one time in the library foundation_memory
// (src/foundation/os/Memory.cpp), at the level of the build, beside the C
// symbols memcpy, memmove, memset and memcmp.  The typed entries of
// foundation/core/MemoryRuns.h call them.  A body makes the checks of its
// build that the C symbols make (MemoryProfile of
// foundation/core/MemoryForms.h): a copy of two ranges apart ends the process
// when the ranges overlap, and each body compares its ranges with the shadow
// of AddressSanitizer.  The lean build compiles none of these checks.
//
// The header holds no form, so a header that most units include can call a body
// without the compile time of foundation/core/MemoryForms.h.  equal_bytes_ chooses
// between the units of GCC in line and the call of the equality.

#include <cstddef>
#include <cstdint>

namespace foundation::os {

// The answer of the equality of two runs.  It holds bits that are 0 for two equal
// runs.  Other bits give no order, so the type has one question and no conversion.
// It passes in one register, as the int of a compare does.  A body that gives a bool
// would compare the bits itself, and a build with -fharden-compares makes such a
// compare two times.  With this type the caller makes the one compare.
class RunEquality final {
public:
    explicit constexpr RunEquality(std::uint64_t unequal_bits) noexcept : unequal_bits_{unequal_bits} {}

    [[nodiscard]] constexpr bool is_equal() const noexcept { return unequal_bits_ == 0; }

private:
    std::uint64_t unequal_bits_{1};
};

}  // namespace foundation::os

namespace foundation::os::detail {

// The copies of two ranges apart, one for each class of stores.  The caller
// proves that the ranges share no byte.
[[gnu::visibility("hidden")]] void copy_apart_by_fact_out_(unsigned char* to, unsigned char const* from,
                                                           std::size_t size) noexcept;
[[gnu::visibility("hidden")]] void copy_apart_through_caches_out_(unsigned char* to, unsigned char const* from,
                                                                  std::size_t size) noexcept;
[[gnu::visibility("hidden")]] void copy_apart_past_caches_out_(unsigned char* to, unsigned char const* from,
                                                               std::size_t size) noexcept;
// The copy of two ranges that can overlap.
[[gnu::visibility("hidden")]] void move_bytes_out_(unsigned char* to, unsigned char const* from,
                                                   std::size_t size) noexcept;
// The fills, through the caches and past them.
[[gnu::visibility("hidden")]] void fill_bytes_out_(unsigned char* to, unsigned char value, std::size_t size) noexcept;
[[gnu::visibility("hidden")]] void fill_past_caches_out_(unsigned char* to, unsigned char value,
                                                         std::size_t size) noexcept;
// The fill of count words, one body for each width of a word.  The target is a
// multiple of the width.  The order of the arguments is the order of a loop over
// the elements, so a caller moves no value and computes no size for the call.
[[gnu::visibility("hidden")]] void fill_words_out_(unsigned char* to, std::size_t count, std::uint16_t word) noexcept;
[[gnu::visibility("hidden")]] void fill_words_out_(unsigned char* to, std::size_t count, std::uint32_t word) noexcept;
[[gnu::visibility("hidden")]] void fill_words_out_(unsigned char* to, std::size_t count, std::uint64_t word) noexcept;
// The copy and the fill past the caches with no fence.  The caller fences the
// stores before a later store that another thread reads.
[[gnu::visibility("hidden")]] void copy_apart_unfenced_out_(unsigned char* to, unsigned char const* from,
                                                            std::size_t size) noexcept;
[[gnu::visibility("hidden")]] void fill_unfenced_out_(unsigned char* to, unsigned char value,
                                                      std::size_t size) noexcept;
// The compare, with the int of memcmp.
[[nodiscard, gnu::visibility("hidden")]] int compare_bytes_out_(unsigned char const* left, unsigned char const* right,
                                                                std::size_t size) noexcept;
// The equality.  It searches no first difference, so a caller that needs no order
// takes it.
[[nodiscard, gnu::visibility("hidden")]] RunEquality
equate_bytes_out_(unsigned char const* left, unsigned char const* right, std::size_t size) noexcept;
// The position of the first byte equal to byte, or size when the range holds none.
[[nodiscard, gnu::visibility("hidden")]] std::size_t find_byte_out_(unsigned char const* text, std::size_t size,
                                                                    unsigned char byte) noexcept;
// The position of the first run equal to a needle of one byte to size bytes, or size when
// the range holds none.
[[nodiscard, gnu::visibility("hidden")]] std::size_t find_bytes_out_(unsigned char const* text, std::size_t size,
                                                                     unsigned char const* needle,
                                                                     std::size_t needle_size) noexcept;

// The characters of a text as the bytes that the two searches read.
[[nodiscard, gnu::always_inline]] inline unsigned char const* bytes_of_text_(char const* first) noexcept {
    return static_cast<unsigned char const*>(static_cast<void const*>(first));
}

// True when GCC knows count at the place of the call, also when it learns the count
// only after it put the function of the caller in line.  A door asks this for a count
// that no type holds.  A count that a type holds is a template argument, and it needs
// no question.
//
// Each arm of the test gives the right result for each count, so the answer selects
// only the faster arm.  That needs both arms to stay in the code until GCC gives the
// answer.  A plain __builtin_constant_p(count) has this property only with the patch
// 0019 of utils/toolchain/gcc/patches, and this header does not depend on it:
//   - The inliner of GCC 16 without the patch (set_cond_stmt_execution_predicate of
//     ipa-fnsummary.cc) marks the arm for a count that is not known as dead when it
//     knows the count itself, and it makes each call in that arm unreachable code.
//   - A later pass gives the answer.  It can fail to see a count that came through
//     a struct.  Then its answer is 0, and the program runs into the arm that is
//     gone, with a wrong result and no message.
//
// The mark needs a question about a parameter, a field of a parameter, or arithmetic
// with constants on one of them.  The inliner looks through no call, except a call
// that returns its own argument, and a byte swap returns another value.  Thus it
// marks no arm here, and each arm stays until a pass folds the answer to 0 or 1.  A
// byte swap of a constant is a constant, and a byte swap of another count is not, so
// the answer is the same.  The byte swap costs no instruction: only the question
// reads it.
//
// This reads the source of GCC 16.  A later GCC can learn to look through the byte
// swap.  test_core_known_count runs the shape that failed, and
// test/shape/check_constant_question.py watches the inliner for both forms.
[[nodiscard, gnu::always_inline]] inline bool is_known_count_(std::size_t count) noexcept {
    return __builtin_constant_p(__builtin_bswap64(count));
}

// The same question about the bits of a value of at most eight bytes.
[[nodiscard, gnu::always_inline]] inline bool is_known_bits_(std::uint64_t bits) noexcept {
    return is_known_count_(bits);
}

// True when the size bytes at left and at right are the same.  For a short count that
// GCC knows, the compare is some units in line, and each unit of a literal is a
// constant of its compare.  The answer is right for each other count too.
[[nodiscard, gnu::always_inline]] inline bool equal_in_line_(void const* left, void const* right,
                                                             std::size_t size) noexcept {
    return __builtin_memcmp(left, right, size) == 0;
}

// The same with one call of the equality.
[[nodiscard, gnu::always_inline]] inline bool equal_by_call_(void const* left, void const* right,
                                                             std::size_t size) noexcept {
    return equate_bytes_out_(static_cast<unsigned char const*>(left), static_cast<unsigned char const*>(right), size)
        .is_equal();
}

// The same for a count that no type holds.  A count of at most KnownBytes that GCC
// knows stands in line, and each other count is one call.
template <std::size_t KnownBytes>
[[nodiscard, gnu::always_inline]] inline bool equal_bytes_(void const* left, void const* right,
                                                           std::size_t size) noexcept {
    if (is_known_count_(size) && size <= KnownBytes) return equal_in_line_(left, right, size);
    return equal_by_call_(left, right, size);
}

// The same for a count that a type holds, with no question to GCC.
template <std::size_t KnownBytes, std::size_t Bytes>
[[nodiscard, gnu::always_inline]] inline bool equal_constant_bytes_(void const* left, void const* right) noexcept {
    if constexpr (Bytes <= KnownBytes) {
        return equal_in_line_(left, right, Bytes);
    } else {
        return equal_by_call_(left, right, Bytes);
    }
}

#if defined(__AVX2__)

// The places of the first step of a search, which stands in line in the caller
// (foundation/core/Algorithms.h).  Only the levels from x86-64-v3 on have one.
inline constexpr std::size_t kFirstStepPlaces = 16;

// The places of the first step whose byte is equal to byte: bit i for place i.
[[nodiscard, gnu::always_inline]] inline std::uint32_t first_step_mask_(unsigned char const* text,
                                                                        unsigned char byte) noexcept {
    typedef unsigned char Bytes __attribute__((vector_size(kFirstStepPlaces)));
    typedef unsigned char Unaligned __attribute__((vector_size(kFirstStepPlaces), aligned(1), may_alias));
    typedef char Signs __attribute__((vector_size(kFirstStepPlaces)));
    Bytes const held = *static_cast<Unaligned const*>(static_cast<void const*>(text));
    Bytes const wanted = Bytes{} + byte;
    return __builtin_bit_cast(std::uint32_t, __builtin_ia32_pmovmskb128(__builtin_bit_cast(Signs, held == wanted)));
}

// The least size of a needle that has_needle_words_ compares.
inline constexpr std::size_t kNeedleWordBytes = 8;

// True when the needle of at least kNeedleWordBytes bytes stands at place.  The two words at its
// ends hold each byte of a needle of up to 16 bytes, so such a compare has no loop.  A longer
// needle takes one call for the bytes between them.
[[nodiscard, gnu::always_inline]] inline bool has_needle_words_(unsigned char const* place, unsigned char const* needle,
                                                                std::size_t needle_size) noexcept {
    typedef std::uint64_t Word __attribute__((aligned(1), may_alias));
    auto const word_at = [](unsigned char const* at) noexcept {
        return *static_cast<Word const*>(static_cast<void const*>(at));
    };
    if (word_at(place) != word_at(needle)) return false;
    std::size_t const last = needle_size - kNeedleWordBytes;
    if (word_at(place + last) != word_at(needle + last)) return false;
    if (needle_size <= 2 * kNeedleWordBytes) return true;
    return equal_by_call_(place + kNeedleWordBytes, needle + kNeedleWordBytes, needle_size - 2 * kNeedleWordBytes);
}

// The first place of a mask that is not 0.
[[nodiscard, gnu::always_inline]] inline std::size_t first_place_of_(std::uint32_t mask) noexcept {
    return std::size_t{__builtin_bit_cast(unsigned, __builtin_ctz(mask))};
}

#endif

}  // namespace foundation::os::detail

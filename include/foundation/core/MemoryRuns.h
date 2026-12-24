#pragma once

// The typed entries of the memory floor: the copy, the fill, the compare and
// the word of a run of elements, with the facts of the call in the type.
//
//   copy_fixed<Bytes, Relation>(to, from)    the elements of a constant count
//                                            of bytes
//   copy_run<Relation, Store>(to, from, n)   n elements
//   copy_short<Most, Relation>(to, from, n)  n elements, at most Most, with no
//                                            call and no loop
//   fill_run<Store>(to, value, n)            value in n elements of one byte
//   fill_word_run(to, value, n)              value in n elements of 2, 4 or 8
//                                            bytes
//   equal_fixed<Bytes>(left, right)          true when a constant count of
//                                            bytes is the same
//   equal_run(left, right, n)                true when the bytes of n elements
//                                            are the same
//   equate_run(left, right, n)               the same as a RunEquality, for a
//                                            caller that gives the answer on
//   compare_run(left, right, n)              the int of memcmp of n elements
//   load_word<Width>(at)                     the word of Width bytes at an
//                                            address, the lowest byte first
//   store_word<Width>(at, word)              its store
//   StreamBatch                              some runs of stores past the
//                                            caches under one fence
//
// The entries take pointers, so only the doors of the base call them.  A door
// proves the bounds and the relation of its runs, and it gives the entry the
// proof as a type.
//
// Facts (foundation/core/MemoryFacts.h)
//   RunRelation   apart, two runs that share no byte, or may_overlap.  The
//                 door proves apart, for example with two brands.  A build
//                 with the test oracles ends the process when two runs that a
//                 door gives as apart overlap (MemoryProfile of
//                 foundation/core/MemoryForms.h)
//   StoreClass    the stores of a long copy or fill
//   may_overlap takes the class of the start fact only: a store past the
//   caches can go behind a load of the same copy.  The floor derives the
//   direction of a copy, so a door gives none.
//
// Object
//   Each entry reads the size that GCC knows of the object of each run at its
//   call.  A run that GCC proves past the end of its object ends the build, and
//   a build with the oracles ends the process when GCC knows the size only at
//   run time.  The lean build makes no compare at run time
//
// Constant evaluation
//   GCC 16 refuses the forms in a constant evaluation: the vector types, a
//   cast from a pointer to void, and a relational compare of the pointers of
//   two objects.  So each entry has a second arm for it, a loop over the
//   elements.  That arm refuses a read of a padding byte, a write past the
//   target, a read of an element with no value, and two runs that a door gives
//   as apart and that overlap.
//
// Body
//   A constant count of at most eight chunks takes its pieces in line, each byte
//   in one piece (CopyPiece of foundation/core/MemoryForms.h).  So a reader that
//   takes the same pieces right after the copy waits for no store.  Two runs
//   apart store each piece before they load the next one.  Two runs that can
//   overlap load each piece before the first store, up to 256 bytes
//   (kConstantRunBytes).
//
//   A copy of two runs that can overlap and a fill through the caches take the
//   builtin of GCC, which stands in line for a small count that GCC knows, also
//   when it knows the count only after it inlines a door (the builtins of a typed
//   entry in foundation/core/MemoryForms.h).  A copy of two runs apart takes the
//   builtin for such a count (is_known_count_ of foundation/core/MemoryCalls.h,
//   which keeps both arms).  The builtin overlaps two moves at some counts, such
//   as 28 and 56 bytes, and a reader then waits.  A door with the count in its
//   type calls copy_fixed for this reason.  Each other call is a call of a body
//   that foundation/core/MemoryCalls.h declares.  Complexity: linear in the bytes.
//
//   copy_short always stands in line, for a run of at most 128 bytes whose
//   count GCC does not know, such as a push of some items into a ring.  An
//   element of whole words of 8 or 4 bytes moves word by word, so a load never
//   waits for the stores that wrote the elements one by one a moment before
//   (copy_short_ of foundation/core/MemoryForms.h).  The caller compares the
//   count with Most.  A count past Most that GCC knows ends the build, and a
//   build with the oracles ends the process at each other one
//
// Link
//   A builtin that GCC does not expand is a call of memcpy, memmove or memset.  The
//   C library has functions of these names, so a program that does not link
//   src/foundation/os/Memory.cpp would take them with no error.  Thus each unit
//   that includes this header names a variable of that file, and a program or a
//   shared library with no such file does not link
//   (test/shape/check_memory_link.py).  The rule artifact-symbols also refuses each
//   program and each library of the build that takes one of these functions from
//   the C library, or that exports one

#include <foundation/core/CopyElement.h>
#include <foundation/core/MemoryBodies.h>
#include <foundation/core/MemoryCalls.h>
#include <foundation/core/MemoryFacts.h>
#include <foundation/core/MemoryForms.h>

#include <cstddef>
#include <cstdint>

// The reference of each unit that includes the entries to a variable that only
// src/foundation/os/Memory.cpp defines (the link).  Its section is not loaded, so
// a program pays no byte of memory and no instruction for it.
__asm__(".pushsection .foundation_memory_unit,\"\",%%progbits\n"
        "\t.dc.a %cc0\n"
        "\t.popsection\n"
        :
        : "-s"(&::foundation::os::detail::memory_starts_));

namespace foundation::os {

// An element of one byte that a fill writes as its byte.
template <class T>
concept ByteRunElement = sizeof(T) == 1 && core::detail::ByteCopyElement<T>;

// The widths of a word of a byte run.
template <std::size_t Width>
concept WordWidth = Width == 1 || Width == 2 || Width == 4 || Width == 8;

// An element that a fill writes as one word: 2, 4 or 8 bytes with the alignment of
// the word.  A byte copy has no padding byte, so each bit of the word is a bit of the
// value.  An element with a smaller alignment, such as a pair of words of 4 bytes, can
// start beside a multiple of its size, and the aligned stores of the fill would put
// its halves at the wrong places.
template <class T>
concept WordRunElement =
    WordWidth<sizeof(T)> && sizeof(T) != 1 && alignof(T) == sizeof(T) && core::detail::ByteCopyElement<T>;

namespace detail {

template <std::size_t Width>
struct WordOfWidth;
template <>
struct WordOfWidth<1> final {
    using type = std::uint8_t;
};
template <>
struct WordOfWidth<2> final {
    using type = std::uint16_t;
};
template <>
struct WordOfWidth<4> final {
    using type = std::uint32_t;
};
template <>
struct WordOfWidth<8> final {
    using type = std::uint64_t;
};

// The bytes of an object, for the arms of a constant evaluation.
template <std::size_t Count>
struct ByteImage final {
    unsigned char bytes[Count]{};
};

// The bytes of a run, from its first element.
template <class T>
[[nodiscard, gnu::always_inline]] inline unsigned char* bytes_of_run_(T* first) noexcept {
    return static_cast<unsigned char*>(static_cast<void*>(first));
}
template <class T>
[[nodiscard, gnu::always_inline]] inline unsigned char const* bytes_of_run_(T const* first) noexcept {
    return static_cast<unsigned char const*>(static_cast<void const*>(first));
}

// A call of one of these functions ends the build.  An entry calls it only for a
// run that GCC proves past the end of its object, and GCC removes each other
// call.
[[gnu::error("a memory run writes past the end of the object of its target")]] void run_past_target_() noexcept;
[[gnu::error("a memory run reads past the end of the object of its source")]] void run_past_source_() noexcept;
[[gnu::error("a short run has more elements than its type gives")]] void run_past_most_() noexcept;

// The compare of a run of size bytes with the size that GCC knows of its
// object at the call: a variable, a member, an array or a block of an
// allocation door.  A pointer of a View or of a parameter has no such size, and
// the compare is then false.  The size is the one of the closest object, so a
// run of a member array ends at the end of that array.  In each build, a size
// and a count that GCC knows at compile time end the build when the run goes
// past the object.  A build with the oracles also compares a size that GCC knows
// only at run time.  The lean build makes no compare at run time.
template <class T>
[[gnu::always_inline]] inline void check_target_(T* first, std::size_t size) noexcept {
    std::size_t const held = __builtin_dynamic_object_size(first, 1);
    if (__builtin_constant_p(held < size) && held < size) run_past_target_();
    if constexpr (kMemoryProfile.checks_object) {
        if (held < size) [[unlikely]]
            refuse_past_object_(first, size, held);
    }
}
template <class T>
[[gnu::always_inline]] inline void check_source_(T const* first, std::size_t size) noexcept {
    std::size_t const held = __builtin_dynamic_object_size(first, 1);
    if (__builtin_constant_p(held < size) && held < size) run_past_source_();
    if constexpr (kMemoryProfile.checks_object) {
        if (held < size) [[unlikely]]
            refuse_past_object_(first, size, held);
    }
}

// The compare of the two runs of a copy in line with their relation.  A build
// with the oracles ends the process when two runs that a door gives as apart
// overlap, and two equal runs pass, as in memcpy.  The bodies of Memory.cpp make
// the same compare for each call of a body.  The lean build makes none.
template <RunRelation Relation>
[[gnu::always_inline]] inline void check_relation_(unsigned char const* to, unsigned char const* from,
                                                   std::size_t size) noexcept {
    if constexpr (kMemoryProfile.checks_overlap && Relation == RunRelation::apart) {
        if (overlaps_(to, from, size)) [[unlikely]]
            refuse_overlap_(to, from, size);
    }
}

// The compare of the count of a short run with the most elements of its type.
// A count that GCC knows ends the build.  A build with the oracles also compares
// a count of the run time.  The lean build makes no compare.
template <std::size_t Most>
[[gnu::always_inline]] inline void check_most_(std::size_t count) noexcept {
    if (__builtin_constant_p(count > Most) && count > Most) run_past_most_();
    if constexpr (kMemoryProfile.checks_object) {
        if (count > Most) [[unlikely]]
            refuse_past_most_(count, Most);
    }
}

// A call of this function ends a constant evaluation of a copy whose two runs
// overlap although its door gives them as apart.
void two_runs_apart_overlap_() noexcept;

// True when two pointers name one place, in a constant evaluation.  GCC always knows
// the answer for two places of one object.  For two objects it does not always know
// it: with -fno-delete-null-pointer-checks, which each build of the tree has, the
// address of an inline variable is no known value.  Two such objects share no place, so
// an answer that GCC does not know is false.
[[nodiscard]] consteval bool is_same_place_(void const* left, void const* right) noexcept {
    return __builtin_constant_p(left == right) && left == right;
}

// The copy of a constant evaluation.  It finds the direction with equality
// compares, because a relational compare of the pointers of two objects is no
// constant.  Complexity: O(count).
template <RunRelation Relation, class T>
consteval void copy_elements_(T* to, T const* from, std::size_t count) noexcept {
    bool is_target_in_source = false;
    bool is_source_in_target = false;
    for (std::size_t index = 1; index < count; ++index) {
        is_target_in_source = is_target_in_source || is_same_place_(to, from + index);
        is_source_in_target = is_source_in_target || is_same_place_(from, to + index);
    }
    if constexpr (Relation == RunRelation::apart) {
        if (is_target_in_source || is_source_in_target) two_runs_apart_overlap_();
    }
    if (is_target_in_source) {
        for (std::size_t left = count; left > 0; --left)
            to[left - 1] = from[left - 1];
    } else if (!is_same_place_(to, from)) {
        for (std::size_t index = 0; index < count; ++index)
            to[index] = from[index];
    }
}

// The compare of a constant evaluation: the bytes of each element, in the
// order of their addresses.  Complexity: O(count).
template <class T>
[[nodiscard]] consteval int compare_elements_(T const* left, T const* right, std::size_t count) noexcept {
    for (std::size_t index = 0; index < count; ++index) {
        auto const left_image = __builtin_bit_cast(ByteImage<sizeof(T)>, left[index]);
        auto const right_image = __builtin_bit_cast(ByteImage<sizeof(T)>, right[index]);
        for (std::size_t byte = 0; byte < sizeof(T); ++byte) {
            int const difference = byte_difference_(left_image.bytes[byte], right_image.bytes[byte]);
            if (difference != 0) return difference;
        }
    }
    return 0;
}

}  // namespace detail

inline namespace CRUCIBLE_SIMD_TARGET {

// Copies Bytes bytes, a constant count of whole elements.
template <std::size_t Bytes, RunRelation Relation, core::detail::ByteCopyElement T>
    requires(Bytes % sizeof(T) == 0)
[[gnu::always_inline]] constexpr void copy_fixed(T* to, T const* from) noexcept {
    if consteval {
        detail::copy_elements_<Relation>(to, from, Bytes / sizeof(T));
    } else {
        detail::check_target_(to, Bytes);
        detail::check_source_(from, Bytes);
        if constexpr (Bytes == 0) {
            return;
        } else if constexpr (Bytes <= detail::kConstantRunBytes<Relation>) {
            detail::check_relation_<Relation>(detail::bytes_of_run_(to), detail::bytes_of_run_(from), Bytes);
            if constexpr (Relation == RunRelation::apart) {
                detail::copy_apart_constant_<Bytes>(detail::bytes_of_run_(to), detail::bytes_of_run_(from));
            } else {
                detail::copy_constant_<Bytes>(detail::bytes_of_run_(to), detail::bytes_of_run_(from));
            }
        } else if constexpr (Relation == RunRelation::may_overlap
                             || Bytes <= detail::kKnownRunBytes<StoreClass::by_start_fact>) {
            detail::check_relation_<Relation>(detail::bytes_of_run_(to), detail::bytes_of_run_(from), Bytes);
            detail::copy_by_builtin_<Relation>(detail::bytes_of_run_(to), detail::bytes_of_run_(from), Bytes);
        } else {
            detail::copy_apart_by_fact_out_(detail::bytes_of_run_(to), detail::bytes_of_run_(from), Bytes);
        }
    }
}

// Copies count elements.
template <RunRelation Relation, StoreClass Store = StoreClass::by_start_fact, core::detail::ByteCopyElement T>
    requires(Relation == RunRelation::apart || Store == StoreClass::by_start_fact)
[[gnu::always_inline]] constexpr void copy_run(T* to, T const* from, std::size_t count) noexcept {
    if consteval {
        detail::copy_elements_<Relation>(to, from, count);
    } else {
        unsigned char* const target = detail::bytes_of_run_(to);
        unsigned char const* const source = detail::bytes_of_run_(from);
        std::size_t const size = count * sizeof(T);
        detail::check_target_(to, size);
        detail::check_source_(from, size);
        if constexpr (Relation == RunRelation::may_overlap) {
            detail::copy_by_builtin_<Relation>(target, source, size);
        } else if (detail::is_known_count_(size) && size <= detail::kKnownRunBytes<Store>) {
            detail::check_relation_<Relation>(target, source, size);
            detail::copy_by_builtin_<Relation>(target, source, size);
        } else if constexpr (Store == StoreClass::by_start_fact) {
            detail::copy_apart_by_fact_out_(target, source, size);
        } else if constexpr (Store == StoreClass::through_caches) {
            detail::copy_apart_through_caches_out_(target, source, size);
        } else {
            detail::copy_apart_past_caches_out_(target, source, size);
        }
    }
}

// Copies count elements, at most Most, with no call and no loop.  The moves
// follow each other, a load and then its store, so only two runs apart take
// them.
template <std::size_t Most, RunRelation Relation, core::detail::ByteCopyElement T>
    requires(Relation == RunRelation::apart && Most > 0 && Most <= detail::kShortRunBytes / sizeof(T))
[[gnu::always_inline]] constexpr void copy_short(T* to, T const* from, std::size_t count) noexcept {
    if consteval {
        if (count > Most) detail::run_past_most_();
        detail::copy_elements_<Relation>(to, from, count);
    } else {
        unsigned char* const target = detail::bytes_of_run_(to);
        unsigned char const* const source = detail::bytes_of_run_(from);
        std::size_t const size = count * sizeof(T);
        detail::check_most_<Most>(count);
        detail::check_target_(to, size);
        detail::check_source_(from, size);
        detail::check_relation_<Relation>(target, source, size);
        detail::copy_short_<Most * sizeof(T), sizeof(T)>(target, source, size);
    }
}

// Writes value into count elements of one byte.
//
// The fill past the caches is for a run that no cache holds, such as a large
// block that a program used before and that a zeroed mint fills again.  It is
// slower than the fill through the caches when a cache holds the run, and most
// of all when a core then reads the run.  For a run that no cache holds, a read
// right after the fill takes its gain away: at 256 KiB the two fills are level,
// and a longer run keeps a small gain.  The entry cannot see where the run is,
// so the caller states it with Store.  A fresh page of the kernel holds zeros,
// so it takes no fill.
template <StoreClass Store = StoreClass::by_start_fact, ByteRunElement T>
[[gnu::always_inline]] constexpr void fill_run(T* to, T value, std::size_t count) noexcept {
    if consteval {
        for (std::size_t index = 0; index < count; ++index)
            to[index] = value;
    } else {
        detail::check_target_(to, count);
        unsigned char const byte = __builtin_bit_cast(unsigned char, value);
        if (Store != StoreClass::past_caches
            || (detail::is_known_count_(count) && count <= detail::kKnownRunBytes<Store>)) {
            detail::fill_by_builtin_(detail::bytes_of_run_(to), byte, count);
        } else {
            detail::fill_past_caches_out_(detail::bytes_of_run_(to), byte, count);
        }
    }
}

// Writes value into count elements of one word, with one call of the body of its
// width.  The body has the size classes of the fill of bytes, so a run of some
// elements takes one store or two and no loop.
template <WordRunElement T>
[[gnu::always_inline]] constexpr void fill_word_run(T* to, T value, std::size_t count) noexcept {
    if consteval {
        for (std::size_t index = 0; index < count; ++index)
            to[index] = value;
    } else {
        using Word = typename detail::WordOfWidth<sizeof(T)>::type;
        detail::check_target_(to, count * sizeof(T));
        detail::fill_words_out_(detail::bytes_of_run_(to), count, __builtin_bit_cast(Word, value));
    }
}

// True when the Bytes bytes of two runs are the same, a constant count of
// whole elements.
template <std::size_t Bytes, core::CompareElement T>
    requires(Bytes > 0 && Bytes % sizeof(T) == 0)
[[nodiscard, gnu::always_inline]] constexpr bool equal_fixed(T const* left, T const* right) noexcept {
    if consteval {
        return detail::compare_elements_(left, right, Bytes / sizeof(T)) == 0;
    } else {
        detail::check_source_(left, Bytes);
        detail::check_source_(right, Bytes);
        if constexpr (Bytes <= detail::kEqualConstantBytes) {
            return detail::equal_constant_<Bytes>(detail::bytes_of_run_(left), detail::bytes_of_run_(right));
        } else {
            return detail::equate_bytes_out_(detail::bytes_of_run_(left), detail::bytes_of_run_(right), Bytes)
                .is_equal();
        }
    }
}

// The int of memcmp of count elements: the difference of the first two bytes
// that differ, as unsigned char, or 0.
template <core::CompareElement T>
[[nodiscard, gnu::always_inline]] constexpr int compare_run(T const* left, T const* right, std::size_t count) noexcept {
    if consteval {
        return detail::compare_elements_(left, right, count);
    } else {
        detail::check_source_(left, count * sizeof(T));
        detail::check_source_(right, count * sizeof(T));
        return detail::compare_bytes_out_(detail::bytes_of_run_(left), detail::bytes_of_run_(right), count * sizeof(T));
    }
}

// The equality of the bytes of count elements, as the answer that the body gives.  The
// body searches no first difference, so it takes less time than compare_run.
template <core::CompareElement T>
[[nodiscard, gnu::always_inline]] constexpr RunEquality equate_run(T const* left, T const* right,
                                                                   std::size_t count) noexcept {
    if consteval {
        return RunEquality{detail::compare_elements_(left, right, count) == 0 ? 0U : 1U};
    } else {
        detail::check_source_(left, count * sizeof(T));
        detail::check_source_(right, count * sizeof(T));
        return detail::equate_bytes_out_(detail::bytes_of_run_(left), detail::bytes_of_run_(right), count * sizeof(T));
    }
}

// True when the bytes of count elements are the same.
template <core::CompareElement T>
[[nodiscard, gnu::always_inline]] constexpr bool equal_run(T const* left, T const* right, std::size_t count) noexcept {
    return equate_run(left, right, count).is_equal();
}

// The word of the Width bytes at an address, the lowest byte first.  The bytes
// need no alignment.
template <std::size_t Width>
    requires WordWidth<Width>
[[nodiscard, gnu::always_inline]] constexpr typename detail::WordOfWidth<Width>::type
load_word(std::byte const* at) noexcept {
    using Word = typename detail::WordOfWidth<Width>::type;
    if consteval {
        detail::ByteImage<Width> image{};
        for (std::size_t index = 0; index < Width; ++index)
            image.bytes[index] = static_cast<unsigned char>(at[index]);
        return __builtin_bit_cast(Word, image);
    } else {
        detail::check_source_(at, Width);
        if constexpr (Width == 1) {
            return static_cast<Word>(*at);
        } else {
            return detail::load_unit_<Width>(detail::bytes_of_run_(at));
        }
    }
}

// Writes the Width bytes of a word at an address, the lowest byte first.
template <std::size_t Width>
    requires WordWidth<Width>
[[gnu::always_inline]] constexpr void store_word(std::byte* at,
                                                 typename detail::WordOfWidth<Width>::type word) noexcept {
    if consteval {
        auto const image = __builtin_bit_cast(detail::ByteImage<Width>, word);
        for (std::size_t index = 0; index < Width; ++index)
            at[index] = static_cast<std::byte>(image.bytes[index]);
    } else {
        detail::check_target_(at, Width);
        if constexpr (Width == 1) {
            *at = static_cast<std::byte>(word);
        } else {
            detail::store_unit_<Width>(detail::bytes_of_run_(at), word);
        }
    }
}

}  // namespace CRUCIBLE_SIMD_TARGET

class StreamBatch;

// The proof that a store fence follows each store past the caches of a batch.
// Only the end of a StreamBatch makes one, so a door that publishes the runs
// of a batch can ask for it.  Each constructor is user-provided, so the proof is
// neither trivially copyable nor an implicit-lifetime type, and no bit copy and
// no start of a lifetime builds one.  The copy stays public, so a holder can
// pass the proof along.
class StoresFenced final {
    friend class StreamBatch;
    constexpr StoresFenced() noexcept {}

public:
    constexpr StoresFenced(StoresFenced const&) noexcept {}
};

// Some copies and fills past the caches under one fence.  A copy past the
// caches is weakly ordered, and each one alone ends with a store fence.  A
// batch of many runs, such as the shards of one tensor, fences them one time:
// end() fences each store of the batch and gives the proof.  A batch that no
// end() ends fences its stores at the end of its scope.  The batch has no copy
// and no move, so no store of it leaves that scope.  A run of at most eight
// chunks stores through the caches.
class StreamBatch final {
public:
    StreamBatch() noexcept = default;
    StreamBatch(StreamBatch const&) = delete("the end of the batch fences its stores in the scope of the batch");
    StreamBatch&
    operator=(StreamBatch const&) = delete("the end of the batch fences its stores in the scope of the batch");
    ~StreamBatch() {
        if (!is_fenced_) detail::fence_stores_past_caches_();
    }

    // Copies count elements of a run that shares no byte with the target.
    template <core::detail::ByteCopyElement T>
    [[gnu::always_inline]] void copy(T* to, T const* from, std::size_t count) & noexcept {
        is_fenced_ = false;
        detail::check_target_(to, count * sizeof(T));
        detail::check_source_(from, count * sizeof(T));
        detail::copy_apart_unfenced_out_(detail::bytes_of_run_(to), detail::bytes_of_run_(from), count * sizeof(T));
    }

    // Writes value into count elements of one byte.
    template <ByteRunElement T>
    [[gnu::always_inline]] void fill(T* to, T value, std::size_t count) & noexcept {
        is_fenced_ = false;
        detail::check_target_(to, count);
        detail::fill_unfenced_out_(detail::bytes_of_run_(to), __builtin_bit_cast(unsigned char, value), count);
    }

    // Fences each store of the batch.  Each store of the caller after the call
    // comes after them.
    [[nodiscard]] StoresFenced end() && noexcept {
        detail::fence_stores_past_caches_();
        is_fenced_ = true;
        return StoresFenced{};
    }

private:
    bool is_fenced_ = false;
};

}  // namespace foundation::os

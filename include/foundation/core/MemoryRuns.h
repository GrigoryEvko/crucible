#pragma once

// The typed entries of the memory floor: the copy, the fill, the compare and
// the word of a run of elements, with the facts of the call in the type.
//
//   copy_fixed<Bytes, Relation>(to, from)    the elements of a constant count
//                                            of bytes
//   copy_run<Relation, Store>(to, from, n)   n elements
//   fill_run<Store>(to, value, n)            value in n elements of one byte
//   equal_fixed<Bytes>(left, right)          true when a constant count of
//                                            bytes is the same
//   equal_run(left, right, n)                true when the bytes of n elements
//                                            are the same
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
// Facts
//   RunRelation   apart, two runs that share no byte, or may_overlap.  The
//                 door proves apart, for example with two brands.  A build
//                 with the test oracles ends the process when two runs that a
//                 door gives as apart overlap (MemoryProfile of
//                 foundation/core/MemoryForms.h)
//   StoreClass    the stores of a long copy or fill (StoreClass of
//                 foundation/core/MemoryForms.h)
//   may_overlap with past_caches does not compile: a store past the caches
//   can go behind a load of the same copy.  The floor derives the direction
//   of a copy, so a door gives none.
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
//   A constant count of at most eight chunks takes the units of its class in
//   line, each load before each store, so it holds for an overlap too.  Each
//   other call is a call of a body of foundation/core/MemoryBodies.h.
//   Complexity: linear in the bytes.

#include <foundation/core/CopyElement.h>
#include <foundation/core/MemoryBodies.h>
#include <foundation/core/MemoryForms.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

// Two runs of a copy: they share no byte, or they can.
enum class RunRelation : std::uint8_t {
    apart,
    may_overlap,
};

// An element of one byte that a fill writes as its byte.
template <class T>
concept ByteRunElement = sizeof(T) == 1 && core::detail::ByteCopyElement<T>;

// The widths of a word of a byte run.
template <std::size_t Width>
concept WordWidth = Width == 1 || Width == 2 || Width == 4 || Width == 8;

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

// A call of this function ends a constant evaluation of a copy whose two runs
// overlap although its door gives them as apart.
void two_runs_apart_overlap_() noexcept;

// The copy of a constant evaluation.  It finds the direction with equality
// compares, because a relational compare of the pointers of two objects is no
// constant.  Complexity: O(count).
template <RunRelation Relation, class T>
consteval void copy_elements_(T* to, T const* from, std::size_t count) noexcept {
    bool is_target_in_source = false;
    bool is_source_in_target = false;
    for (std::size_t index = 1; index < count; ++index) {
        is_target_in_source = is_target_in_source || to == from + index;
        is_source_in_target = is_source_in_target || from == to + index;
    }
    if constexpr (Relation == RunRelation::apart) {
        if (is_target_in_source || is_source_in_target) two_runs_apart_overlap_();
    }
    if (is_target_in_source) {
        for (std::size_t left = count; left > 0; --left)
            to[left - 1] = from[left - 1];
    } else if (to != from) {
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
        if constexpr (Bytes == 0) {
            return;
        } else if constexpr (Bytes <= 8 * detail::kMemoryChunkBytes) {
            detail::copy_constant_<Bytes>(detail::bytes_of_run_(to), detail::bytes_of_run_(from));
        } else if constexpr (Relation == RunRelation::apart) {
            detail::copy_apart_by_fact_out_(detail::bytes_of_run_(to), detail::bytes_of_run_(from), Bytes);
        } else {
            detail::move_bytes_out_(detail::bytes_of_run_(to), detail::bytes_of_run_(from), Bytes);
        }
    }
}

// Copies count elements.
template <RunRelation Relation, StoreClass Store = StoreClass::by_start_fact, core::detail::ByteCopyElement T>
    requires(Relation == RunRelation::apart || Store != StoreClass::past_caches)
[[gnu::always_inline]] constexpr void copy_run(T* to, T const* from, std::size_t count) noexcept {
    if consteval {
        detail::copy_elements_<Relation>(to, from, count);
    } else {
        unsigned char* const target = detail::bytes_of_run_(to);
        unsigned char const* const source = detail::bytes_of_run_(from);
        std::size_t const size = count * sizeof(T);
        if constexpr (Relation == RunRelation::may_overlap) {
            detail::move_bytes_out_(target, source, size);
        } else if constexpr (Store == StoreClass::by_start_fact) {
            detail::copy_apart_by_fact_out_(target, source, size);
        } else if constexpr (Store == StoreClass::through_caches) {
            detail::copy_apart_through_caches_out_(target, source, size);
        } else {
            detail::copy_apart_past_caches_out_(target, source, size);
        }
    }
}

// Writes value into count elements of one byte.
template <StoreClass Store = StoreClass::by_start_fact, ByteRunElement T>
[[gnu::always_inline]] constexpr void fill_run(T* to, T value, std::size_t count) noexcept {
    if consteval {
        for (std::size_t index = 0; index < count; ++index)
            to[index] = value;
    } else {
        unsigned char const byte = __builtin_bit_cast(unsigned char, value);
        if constexpr (Store == StoreClass::past_caches) {
            detail::fill_past_caches_out_(detail::bytes_of_run_(to), byte, count);
        } else {
            detail::fill_bytes_out_(detail::bytes_of_run_(to), byte, count);
        }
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
        if constexpr (Bytes <= detail::kEqualConstantBytes) {
            return detail::equal_constant_<Bytes>(detail::bytes_of_run_(left), detail::bytes_of_run_(right));
        } else {
            return detail::compare_bytes_out_(detail::bytes_of_run_(left), detail::bytes_of_run_(right), Bytes) == 0;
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
        return detail::compare_bytes_out_(detail::bytes_of_run_(left), detail::bytes_of_run_(right), count * sizeof(T));
    }
}

// True when the bytes of count elements are the same.
template <core::CompareElement T>
[[nodiscard, gnu::always_inline]] constexpr bool equal_run(T const* left, T const* right, std::size_t count) noexcept {
    return compare_run(left, right, count) == 0;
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
    void copy(T* to, T const* from, std::size_t count) & noexcept {
        is_fenced_ = false;
        detail::copy_apart_unfenced_out_(detail::bytes_of_run_(to), detail::bytes_of_run_(from), count * sizeof(T));
    }

    // Writes value into count elements of one byte.
    template <ByteRunElement T>
    void fill(T* to, T value, std::size_t count) & noexcept {
        is_fenced_ = false;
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

#pragma once

// The tail of an op: the data scalars of an op past its inline slots.
//
// An entry of the trace ring holds five scalar slots.  An op with more
// scalars keeps its first four inline, and slot 4 holds a digest of each
// scalar from position 4 on (ScalarArgs of vessel/torch/entry_slots.h).  The
// digest folds the position and the tag of a data scalar, and no value, so a
// new value of such a scalar, such as the eps of a fused optimizer, keeps the
// entry.  The tail holds the value of each such data scalar, at most
// kScalarTailCapacity of them.  The replay binds the values of the tail as it
// binds the inline data slots.  A data scalar past the capacity folds its
// value into the digest, as a structural scalar does.
//
// One tail of an op is one record of the tail ring of the metadata log
// (crucible/MetaLog.h), 176 bytes:
//   bytes   0 to 127   the value of each data scalar, in the order of the ops
//   bytes 128 to 143   the position of each, the index of the argument of the op
//   bytes 144 to 159   the tag of each (ScalarType2)
//   byte  160          the count of the data scalars, 1 to kScalarTailCapacity
//   bytes 161 to 167   pad, zero
//   bytes 168 to 175   the position of the op in the trace ring
// The background pairs each tail with the entry at its position in the ring,
// and the pairing checks the position in each build.
//
// A region keeps the tail of each op as a run of ScalarTailSlot records.

#include <crucible/Types.h>

#include <fixy/Core.h>
#include <foundation/contracts/Pre.h>

#include <cstdint>

namespace crucible {

// The most data scalars past the inline slots that the tail of one op holds.
inline constexpr uint32_t kScalarTailCapacity = 16;

// The index of a data scalar in the tail of an op.
using TailIndex = ::fixy::Index<kScalarTailCapacity>;

// The position of an op in the trace ring: the count of the entries that the
// ring took before it.  The tail of the op holds it, and the pairing compares
// it with the position of the entry.
enum class TracePosition : uint64_t {
};

// The index of a tail in the tail ring of the metadata log: the count of the
// tails that the ring took before it.
enum class TailRecord : uint64_t {
};

// The tail of one op of a run of ops: the index of its tail in the tails of
// the run, or no tail.  A run of ops for a build (BgBuildWork) and a loaded
// trace each hold the tails of their ops in one array, and each op names its
// tail here.
class OpTail {
public:
    constexpr OpTail() noexcept = default;

    [[nodiscard]] static constexpr OpTail at(uint32_t index) noexcept {
        CRUCIBLE_PRE(index != kNone);
        return OpTail{index};
    }

    // The index of the tail of the op, or none for an op with no tail.
    [[nodiscard]] constexpr ::fixy::Option<uint32_t> index() const noexcept {
        if (word_ == kNone) return ::fixy::none;
        return ::fixy::Option<uint32_t>::some(word_);
    }
    [[nodiscard]] constexpr bool has_tail() const noexcept { return word_ != kNone; }

    constexpr bool operator==(OpTail const&) const noexcept = default;

private:
    static constexpr uint32_t kNone = ~uint32_t{0};
    explicit constexpr OpTail(uint32_t word) noexcept : word_{word} {}

    uint32_t word_ = kNone;
};

// One data scalar of the tail of an op of a region: its value, the index of
// its argument, and its tag.  The six pad bytes are zero.
struct ScalarTailSlot {
    int64_t value = 0;
    uint8_t position = 0;
    ScalarType2 tag = ScalarType2::INT;
    ::fixy::FixedArray<uint8_t, 6> pad{};

    constexpr bool operator==(ScalarTailSlot const&) const noexcept = default;
};

// The tail of one op, one record of the tail ring of the metadata log (the
// layout above).  A tail is trivially copyable, so the ring copies its bytes.
class ScalarTail {
public:
    constexpr ScalarTail() noexcept = default;

    // Appends one data scalar, or gives false when the tail is full.  The
    // caller then folds the value of the scalar into the digest of the op.
    // O(1).
    [[nodiscard]] constexpr bool try_append(int64_t value, uint8_t position, ScalarType2 tag) noexcept {
        for (const TailIndex index : TailIndex::check(count_)) {
            values_.set(index, value);
            positions_.set(index, position);
            tags_.set(index, tag);
            ++count_;
            return true;
        }
        return false;
    }

    // The count of the data scalars of the tail.
    [[nodiscard]] constexpr uint32_t size() const noexcept { return count_; }
    [[nodiscard]] constexpr bool empty() const noexcept { return count_ == 0; }

    // The data scalar at index, below the count.
    [[nodiscard]] constexpr ScalarTailSlot slot(TailIndex index) const noexcept {
        CRUCIBLE_PRE(index.raw() < count_);
        return ScalarTailSlot{.value = values_.at(index), .position = positions_.at(index), .tag = tags_.at(index)};
    }

    // The value of the data scalar at index, below the count.
    [[nodiscard]] constexpr int64_t value(TailIndex index) const noexcept {
        CRUCIBLE_PRE(index.raw() < count_);
        return values_.at(index);
    }

    // True when the tail holds what try_append writes from a recording path:
    // at most kScalarTailCapacity scalars, each at a position past the four
    // inline slots before the digest, in increasing order, each with a tag
    // that names a ScalarType2, and zero in each byte past the count and in
    // the pad.  A tail from outside the program, such as a record of a trace
    // file, passes this test before a reader takes it.  O(kScalarTailCapacity).
    [[nodiscard]] constexpr bool is_well_formed() const noexcept {
        if (count_ > kScalarTailCapacity) return false;
        uint32_t next_position = kScalarSlots - 1;
        for (const TailIndex index : ::fixy::IndexRange<kScalarTailCapacity>{}) {
            const bool is_held = index.raw() < count_;
            const uint8_t position = positions_.at(index);
            const uint8_t tag = ::fixy::bit_cast<uint8_t>(tags_.at(index));
            if (!is_held) {
                if (values_.at(index) != 0 || position != 0 || tag != 0) return false;
                continue;
            }
            if (position < next_position || tag > ::fixy::bit_cast<uint8_t>(ScalarType2::NONE)) return false;
            next_position = uint32_t{position} + 1;
        }
        for (const uint8_t byte : pad_) {
            if (byte != 0) return false;
        }
        return true;
    }

    // The position of the op in the trace ring.  The record path writes it
    // in the slot of the ring that it reserved for the op.
    [[nodiscard]] constexpr TracePosition trace_position() const noexcept { return trace_position_; }
    constexpr void set_trace_position(TracePosition position) noexcept { trace_position_ = position; }

    constexpr bool operator==(ScalarTail const&) const noexcept = default;

private:
    ::fixy::FixedArray<int64_t, kScalarTailCapacity> values_{};
    ::fixy::FixedArray<uint8_t, kScalarTailCapacity> positions_{};
    ::fixy::FixedArray<ScalarType2, kScalarTailCapacity> tags_{};
    uint8_t count_ = 0;
    ::fixy::FixedArray<uint8_t, 7> pad_{};
    TracePosition trace_position_{};
};

}  // namespace crucible

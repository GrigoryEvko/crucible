#pragma once

// The tail of an op: the scalars of an op past its inline slots, and the
// lengths of its lists.
//
// An entry of the trace ring holds five scalar slots.  An op with more
// scalars keeps its first four inline, and slot 4 holds a digest of each
// scalar from position 4 on (ScalarArgs of vessel/torch/entry_slots.h).  The
// digest folds the position and the tag of a data scalar, and no value, so a
// new value of such a scalar, such as the eps of a fused optimizer, keeps the
// entry.  The tail holds the value of each such data scalar, at most
// kTailValueCapacity of them.  The replay binds the values of the tail as it
// binds the inline data slots.  A data scalar past the capacity folds its
// value into the digest, as a structural scalar does.
//
// Each scalar of the tail has a role (TailRole):
//   - DATA: a data scalar past the inline slots.  The follow binds its value.
//   - STRUCTURAL: a structural scalar past the inline slots.  Its value also
//     folds into the digest, so the tail keeps it only for a reader.
//   - LENGTH: the length of one list argument of an op with two or more
//     lists.  The slots flatten each list with no length, and the guard word
//     folds each length (ListShape of vessel/torch/entry_slots.h), so the
//     tail keeps the lengths for a reader that splits the slots.
//   - LEFT_OUT: the count of the tensors of the op that have no record.  An
//     entry has a record for at most kMaxOpInputs inputs and kMaxOpOutputs
//     outputs (crucible/OpRecords.h), and an argument such as a storage can hold
//     a tensor with none.  A reader that needs each tensor then refuses the op.
//     The plan of a region keeps each slot born before the op alive until it,
//     because the op can read a storage that its records do not name.
//
// The value scalars (DATA and STRUCTURAL) come first, in the order of their
// positions, each at a position past the four inline slots before the
// digest.  The LENGTH scalars follow: the length of list i at the position
// i, for each list in the order of the arguments, each length at most
// kMaxTailLength.  An op with more than kMaxTailLists lists, with a longer
// list, or with no room for its lengths has one LENGTH scalar in their place,
// at the position kSaturatedLengths with the value zero: the saturated mark.
// A reader that needs the lengths then refuses the op, and the guard word
// still folds each length.  The LEFT_OUT scalar comes last, at the position 0,
// and an op with a record for each tensor has none.  The value scalars take at
// most kTailValueCapacity slots, and the lengths leave one slot free, so the
// saturated mark and the LEFT_OUT scalar always fit.
//
// One tail of an op is one record of the tail ring of the metadata log
// (crucible/MetaLog.h), 176 bytes:
//   bytes   0 to 127   the value of each scalar, in the order above
//   bytes 128 to 143   the position of each
//   bytes 144 to 159   the kind byte of each: the tag (ScalarType2) in bits
//                      0 to 5, and the role (TailRole) in bits 6 and 7
//   byte  160          the count of the scalars, 1 to kScalarTailCapacity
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

// The most scalars that the tail of one op holds.
inline constexpr uint32_t kScalarTailCapacity = 16;

// The most scalars of a tail before its LEFT_OUT scalar, which has a slot of
// its own.
inline constexpr uint32_t kTailListCapacity = kScalarTailCapacity - 1;

// The most value scalars (DATA and STRUCTURAL) of a tail.  One slot more stays
// for the saturated mark.
inline constexpr uint32_t kTailValueCapacity = kTailListCapacity - 1;

// The most lists whose lengths a tail holds, the largest length that it
// holds, and the position of the saturated mark.  A held length is a value
// of a byte, so TailOrder tests a length with the narrow of a byte.
inline constexpr uint32_t kMaxTailLists = 8;
inline constexpr uint64_t kMaxTailLength = ::fixy::max_of<uint8_t>;
inline constexpr uint8_t kSaturatedLengths = ::fixy::max_of<uint8_t>;

// The index of a scalar in the tail of an op.
using TailIndex = ::fixy::Index<kScalarTailCapacity>;

// The role of a scalar of the tail (the rules at the head of this file).
// DATA is zero, so the kind byte of a data scalar is its tag.
enum class TailRole : uint8_t {
    DATA = 0,
    STRUCTURAL = 1,
    LENGTH = 2,
    LEFT_OUT = 3,
};

// The kind byte of a scalar of the tail: the tag in its low kTailTagBits bits
// and the role above them.  The check file of this header proves that each
// tag fits below the role.
inline constexpr uint32_t kTailTagBits = 6;
inline constexpr uint8_t kTailTagMask = (uint8_t{1} << kTailTagBits) - 1;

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

// One scalar of the tail of an op of a region: its value, its position, its
// tag and its role.  The five pad bytes are zero.
struct ScalarTailSlot {
    int64_t value = 0;
    uint8_t position = 0;
    ScalarType2 tag = ScalarType2::INT;
    TailRole role = TailRole::DATA;
    ::fixy::FixedArray<uint8_t, 5> pad{};

    constexpr bool operator==(ScalarTailSlot const&) const noexcept = default;
};

// The position and the kind byte of a scalar of a tail, as the tail holds them.
// A holder of many tails keeps the value and the mark of each scalar, 10 bytes
// (PendingOps of crucible/BackgroundThread.h).
struct TailMark {
    uint8_t position = 0;
    uint8_t kind = 0;

    constexpr bool operator==(TailMark const&) const noexcept = default;
};

// The kind byte of a scalar of the tail.
[[nodiscard]] constexpr uint8_t tail_kind_byte(ScalarType2 tag, TailRole role) noexcept {
    return ::fixy::narrow<uint8_t>(::fixy::bit_cast<uint8_t>(tag) | (::fixy::bit_cast<uint8_t>(role) << kTailTagBits))
        .expect("a tag below 64 and a role below 4 fill one byte");
}

// The tag and the role of a kind byte, or no value when the byte names no
// tag or no role.
[[nodiscard]] constexpr ::fixy::Option<ScalarTailSlot> tail_kind_of(uint8_t kind) noexcept {
    const uint8_t tag_bits = ::fixy::narrow<uint8_t>(kind & kTailTagMask).expect("a masked byte fits a byte");
    const uint8_t role_bits = ::fixy::narrow<uint8_t>(kind >> kTailTagBits).expect("a shifted byte fits a byte");
    for (const ScalarType2 tag : ::fixy::enum_from<ScalarType2>(tag_bits)) {
        for (const TailRole role : ::fixy::enum_from<TailRole>(role_bits))
            return ::fixy::Option<ScalarTailSlot>::some(ScalarTailSlot{.tag = tag, .role = role});
    }
    return ::fixy::none;
}

// The walk of the order of the scalars of a tail (the rules at the head of
// this file).  take gives false for a scalar that no recording path writes
// after the scalars before it, and is_complete gives false for a run of
// lengths that misses a list.  ScalarTail::is_well_formed and the load of a
// region (crucible/Serialize.h) walk each tail with it.  O(1) for each
// scalar.
class TailOrder {
public:
    [[nodiscard]] constexpr bool take(ScalarTailSlot const& slot) noexcept {
        if (has_left_out_) return false;
        if (slot.role == TailRole::LEFT_OUT) {
            has_left_out_ = slot.position == 0 && slot.tag == ScalarType2::INT && slot.value > 0;
            return has_left_out_;
        }
        if (slot.role == TailRole::LENGTH) return take_length_(slot);
        if (lengths_ != 0 || is_saturated_) return false;
        if (slot.position < next_position_ || values_ == kTailValueCapacity) return false;
        next_position_ = uint32_t{slot.position} + 1;
        ++values_;
        return true;
    }

    // A tail holds the lengths of two or more lists, or no length, or the
    // saturated mark.
    [[nodiscard]] constexpr bool is_complete() const noexcept { return lengths_ != 1; }

private:
    [[nodiscard]] constexpr bool take_length_(ScalarTailSlot const& slot) noexcept {
        if (is_saturated_ || slot.tag != ScalarType2::INT) return false;
        if (slot.position == kSaturatedLengths) {
            if (lengths_ != 0 || slot.value != 0) return false;
            is_saturated_ = true;
            return true;
        }
        // kMaxTailLength is the largest value of a byte (the check file).
        const bool is_held_length = !::fixy::narrow<uint8_t>(slot.value).is_none();
        if (slot.position != lengths_ || lengths_ == kMaxTailLists || !is_held_length) return false;
        ++lengths_;
        return true;
    }

    uint32_t next_position_ = kScalarSlots - 1;
    uint32_t values_ = 0;
    uint32_t lengths_ = 0;
    bool is_saturated_ = false;
    bool has_left_out_ = false;
};

// The tail of one op, one record of the tail ring of the metadata log (the
// layout above).  A tail is trivially copyable, so the ring copies its bytes.
class ScalarTail {
public:
    constexpr ScalarTail() noexcept = default;

    // Appends one data scalar, or gives false when the tail holds
    // kTailValueCapacity value scalars.  The caller then folds the value of
    // the scalar into the digest of the op.  O(1).
    [[nodiscard]] constexpr bool try_append(int64_t value, uint8_t position, ScalarType2 tag) noexcept {
        if (count_ >= kTailValueCapacity) return false;
        return try_append_slot(ScalarTailSlot{.value = value, .position = position, .tag = tag});
    }

    // Appends one structural scalar, or gives false when the tail holds
    // kTailValueCapacity value scalars.  The digest of the op folds its value
    // in each case.  O(1).
    [[nodiscard]] constexpr bool try_append_structural(int64_t value, uint8_t position, ScalarType2 tag) noexcept {
        if (count_ >= kTailValueCapacity) return false;
        return try_append_slot(
            ScalarTailSlot{.value = value, .position = position, .tag = tag, .role = TailRole::STRUCTURAL});
    }

    // Appends one scalar of any role, or gives false when the tail is full.
    // The caller keeps the order of the head of this file, which
    // is_well_formed tests.  O(1).
    [[nodiscard]] constexpr bool try_append_slot(ScalarTailSlot const& slot) noexcept {
        for (const TailIndex index : TailIndex::check(count_)) {
            values_.set(index, slot.value);
            positions_.set(index, slot.position);
            kinds_.set(index, tail_kind_byte(slot.tag, slot.role));
            ++count_;
            return true;
        }
        return false;
    }

    // Appends a scalar that a tail held, with its mark.  The scalars of one tail
    // in their order give that tail again, so the tail is not full.  O(1).
    constexpr void append_marked(int64_t value, TailMark mark) noexcept {
        const TailIndex index = TailIndex::check(count_).expect("a tail held at most kScalarTailCapacity scalars");
        values_.set(index, value);
        positions_.set(index, mark.position);
        kinds_.set(index, mark.kind);
        ++count_;
    }

    // The count of the scalars of the tail.
    [[nodiscard]] constexpr uint32_t size() const noexcept { return count_; }
    [[nodiscard]] constexpr bool empty() const noexcept { return count_ == 0; }

    // The scalar at index, below the count.  The kind byte of a held scalar
    // names a tag and a role: try_append_slot writes it, and is_well_formed
    // tests a record from outside.
    [[nodiscard]] constexpr ScalarTailSlot slot(TailIndex index) const noexcept {
        CRUCIBLE_PRE(index.raw() < count_);
        ScalarTailSlot read =
            tail_kind_of(kinds_.at(index)).expect("a held scalar has a kind byte of a tag and a role");
        read.value = values_.at(index);
        read.position = positions_.at(index);
        return read;
    }

    // The value of the scalar at index, below the count.
    [[nodiscard]] constexpr int64_t value(TailIndex index) const noexcept {
        CRUCIBLE_PRE(index.raw() < count_);
        return values_.at(index);
    }

    // The mark of the scalar at index, below the count.
    [[nodiscard]] constexpr TailMark mark(TailIndex index) const noexcept {
        CRUCIBLE_PRE(index.raw() < count_);
        return TailMark{.position = positions_.at(index), .kind = kinds_.at(index)};
    }

    // True when the tail holds a value scalar: a scalar of the op past its
    // inline slots, so the last inline slot of the op holds the digest.  The
    // value scalars come first, so only the first scalar tells it.  O(1).
    [[nodiscard]] constexpr bool has_value_scalar() const noexcept {
        if (count_ == 0) return false;
        const TailRole role = slot(::fixy::index<0>()).role;
        return role == TailRole::DATA || role == TailRole::STRUCTURAL;
    }

    // True when a tensor of the op has no record.  The LEFT_OUT scalar comes
    // last, so only the last scalar tells it.  O(1).
    [[nodiscard]] constexpr bool has_left_out_tensor() const noexcept {
        if (count_ == 0) return false;
        const TailIndex last = TailIndex::check(count_ - 1u).expect("a tail holds at most kScalarTailCapacity scalars");
        return slot(last).role == TailRole::LEFT_OUT;
    }

    // The count of the data scalars of the tail: the scalars that the follow
    // binds.  The role fills the two high bits of a kind byte, and DATA is zero.
    // Each byte past the count is zero too.  So each byte with one of the two bits is
    // a scalar with another role.  O(1).
    [[nodiscard]] constexpr uint32_t data_count() const noexcept {
        constexpr uint64_t kHighBits = 0x8080808080808080u;
        uint32_t others = 0;
        for (const uint64_t kinds : ::fixy::bit_cast<::fixy::FixedArray<uint64_t, 2>>(kinds_))
            others += ::fixy::narrow<uint32_t>(::fixy::popcount((kinds | (kinds << 1)) & kHighBits))
                          .expect("a count of bits is not negative");
        return count_ - others;
    }

    // True when the tail holds what a recording path writes: at most
    // kScalarTailCapacity scalars, each with a kind byte of a tag and a role,
    // in the order of the head of this file (TailOrder), and zero in each
    // byte past the count and in the pad.  A tail from outside the program,
    // such as a record of a trace file, passes this test before a reader
    // takes it.  O(kScalarTailCapacity).
    [[nodiscard]] constexpr bool is_well_formed() const noexcept {
        if (count_ > kScalarTailCapacity) return false;
        TailOrder order{};
        for (const TailIndex index : ::fixy::IndexRange<kScalarTailCapacity>{}) {
            if (index.raw() >= count_) {
                if (values_.at(index) != 0 || positions_.at(index) != 0 || kinds_.at(index) != 0) return false;
                continue;
            }
            bool is_taken = false;
            for (ScalarTailSlot read : tail_kind_of(kinds_.at(index))) {
                read.value = values_.at(index);
                read.position = positions_.at(index);
                is_taken = order.take(read);
            }
            if (!is_taken) return false;
        }
        for (const uint8_t byte : pad_) {
            if (byte != 0) return false;
        }
        return order.is_complete();
    }

    // The position of the op in the trace ring.  The record path writes it
    // in the slot of the ring that it reserved for the op.
    [[nodiscard]] constexpr TracePosition trace_position() const noexcept { return trace_position_; }
    constexpr void set_trace_position(TracePosition position) noexcept { trace_position_ = position; }

    constexpr bool operator==(ScalarTail const&) const noexcept = default;

private:
    ::fixy::FixedArray<int64_t, kScalarTailCapacity> values_{};
    ::fixy::FixedArray<uint8_t, kScalarTailCapacity> positions_{};
    ::fixy::FixedArray<uint8_t, kScalarTailCapacity> kinds_{};
    uint8_t count_ = 0;
    ::fixy::FixedArray<uint8_t, 7> pad_{};
    TracePosition trace_position_{};
};

}  // namespace crucible

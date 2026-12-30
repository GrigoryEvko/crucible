#pragma once

// The flags of an op, each in one byte.
//
//   OpFlags         the flags of an entry of the ring: the five fields that the
//                   front end gives, and the tag of scalar slot 4
//   StoredOpFlags   the flags of an op of a region: four of these fields, whose
//                   byte goes to an image of a region and to a trace file
//   OpFlagsRefusal  why a door refuses a byte from outside
//
// The header stands apart from crucible/TraceRing.h, because an op of a region
// holds the stored flags, and most units read the region and not the ring.

#include <crucible/Types.h>

#include <fixy/Core.h>

#include <cstdint>

namespace crucible {

namespace side {

// The six fields of the flags of an op (OpFlags).
struct InferenceModeField final {};
struct MutableField final {};
struct PhaseField final {};
struct TorchFunctionField final {};
struct GradEnabledField final {};
struct FifthTagField final {};

}  // namespace side

// Why a door of the flags of an op refuses a byte from outside.
enum class OpFlagsRefusal : uint8_t {
    // The byte sets the tag of scalar slot 4, which only the scalar slots of
    // an entry give.
    TagOfAScalarSlot,
    // A stored byte sets the gradient mode, which a trace record keeps in a
    // byte of its own and an image of a region does not keep.
    GradientInStoredFlags,
    // The byte of the gradient mode of a trace record is neither 0 nor 1.
    GradientByteNotABit,
};

// The flags of an op in one byte: the inference mode at bit 0, the mutability
// at bit 1, the phase of the training step in bits 2 and 3, the torch function
// mode at bit 4, the gradient mode at bit 5, and the tag of scalar slot 4 in
// bits 6 and 7.  The front end gives the first five fields, and the scalar
// slots of the entry give the tag.  The byte is part of an entry, a trace
// file and an image of a region, so the layout is a format.
//
// A byte of the tree comes through a builder.  A byte from outside comes
// through the door of its boundary, which refuses a pattern that no front end
// gives: from_caller_byte for a caller of the C entries, from_record for a
// trace file, and from_stored_byte for an image of a region.
class OpFlags {
    using Word =
        ::fixy::PackedWord<uint8_t, ::fixy::BitField<side::InferenceModeField, 1>,
                           ::fixy::BitField<side::MutableField, 1>, ::fixy::BitField<side::PhaseField, 2>,
                           ::fixy::BitField<side::TorchFunctionField, 1>, ::fixy::BitField<side::GradEnabledField, 1>,
                           ::fixy::BitField<side::FifthTagField, kScalarTypeBits>>;

public:
    constexpr OpFlags() noexcept = default;

    // The flags of the byte of a caller of the C entries: the five fields of
    // the front end.  A byte that sets the tag of scalar slot 4 gives the
    // refusal TagOfAScalarSlot.  One compare.  The result is a
    // Result<OpFlags, OpFlagsRefusal>.  The return type of each door of a
    // byte is deduced, so the Result is named only where this class is
    // complete.
    [[nodiscard]] static constexpr auto from_caller_byte(uint8_t byte) noexcept {
        using Answer = ::fixy::Result<OpFlags, OpFlagsRefusal>;
        const OpFlags flags{word_of_(byte)};
        if (flags.word_.get<side::FifthTagField>() != 0) return Answer{::fixy::err(OpFlagsRefusal::TagOfAScalarSlot)};
        return Answer{flags};
    }

    // The flags of the stored byte of an image of a region: the inference
    // mode, the mutability, the phase and the torch function mode.  A byte
    // that sets the gradient mode or the tag of scalar slot 4 gives its
    // refusal.
    [[nodiscard]] static constexpr auto from_stored_byte(uint8_t byte) noexcept {
        using Answer = ::fixy::Result<OpFlags, OpFlagsRefusal>;
        const OpFlags flags{word_of_(byte)};
        if (flags.word_.get<side::GradEnabledField>() != 0) {
            return Answer{::fixy::err(OpFlagsRefusal::GradientInStoredFlags)};
        }
        if (flags.word_.get<side::FifthTagField>() != 0) return Answer{::fixy::err(OpFlagsRefusal::TagOfAScalarSlot)};
        return Answer{flags};
    }

    // The flags of a trace record: the stored byte, as from_stored_byte reads
    // it, and the gradient mode in a byte of its own, 0 or 1.  A gradient byte
    // of another value gives the refusal GradientByteNotABit.
    [[nodiscard]] static constexpr auto from_record(uint8_t stored, uint8_t gradient) noexcept {
        using Answer = ::fixy::Result<OpFlags, OpFlagsRefusal>;
        if (gradient > 1) return Answer{::fixy::err(OpFlagsRefusal::GradientByteNotABit)};
        return from_stored_byte(stored).match(
            [gradient](OpFlags flags) noexcept { return Answer{gradient != 0 ? flags.with_grad_enabled() : flags}; },
            [](OpFlagsRefusal refusal) noexcept { return Answer{::fixy::err(refusal)}; });
    }

    [[nodiscard]] constexpr bool is_inference_mode() const noexcept {
        return word_.get<side::InferenceModeField>() != 0;
    }
    [[nodiscard]] constexpr bool is_mutable() const noexcept { return word_.get<side::MutableField>() != 0; }
    [[nodiscard]] constexpr TrainingPhase phase() const noexcept {
        return ::fixy::enum_from_field<TrainingPhase, 2>(word_.get<side::PhaseField>());
    }
    [[nodiscard]] constexpr bool is_torch_function() const noexcept {
        return word_.get<side::TorchFunctionField>() != 0;
    }
    [[nodiscard]] constexpr bool is_grad_enabled() const noexcept { return word_.get<side::GradEnabledField>() != 0; }
    [[nodiscard]] constexpr ScalarType2 fifth_tag() const noexcept {
        return ::fixy::enum_from_field<ScalarType2, kScalarTypeBits>(word_.get<side::FifthTagField>());
    }

    // The same flags with one field set.  Each one-bit field takes the value
    // 1, and an enumerator of TrainingPhase and of ScalarType2 is below four,
    // so each write keeps each bit of its value.
    [[nodiscard]] constexpr OpFlags with_inference_mode() const noexcept {
        return OpFlags{word_.with_low_bits<side::InferenceModeField>(uint8_t{1})};
    }
    [[nodiscard]] constexpr OpFlags with_mutable() const noexcept {
        return OpFlags{word_.with_low_bits<side::MutableField>(uint8_t{1})};
    }
    [[nodiscard]] constexpr OpFlags with_phase(TrainingPhase phase) const noexcept {
        return OpFlags{word_.with_low_bits<side::PhaseField>(::fixy::bit_cast<uint8_t>(phase))};
    }
    [[nodiscard]] constexpr OpFlags with_torch_function() const noexcept {
        return OpFlags{word_.with_low_bits<side::TorchFunctionField>(uint8_t{1})};
    }
    [[nodiscard]] constexpr OpFlags with_grad_enabled() const noexcept {
        return OpFlags{word_.with_low_bits<side::GradEnabledField>(uint8_t{1})};
    }
    [[nodiscard]] constexpr OpFlags with_fifth_tag(ScalarType2 tag) const noexcept {
        return OpFlags{word_.with_low_bits<side::FifthTagField>(::fixy::bit_cast<uint8_t>(tag))};
    }

    // The same flags with no gradient mode and with the tag zero for scalar
    // slot 4: the fields that an op of a region holds (StoredOpFlags).
    [[nodiscard]] constexpr OpFlags without_ring_fields() const noexcept {
        return OpFlags{
            word_.with_low_bits<side::GradEnabledField>(uint8_t{0}).with_low_bits<side::FifthTagField>(uint8_t{0})};
    }

    // The byte of the flags.
    [[nodiscard]] constexpr uint8_t bits() const noexcept { return word_.bits(); }

    [[nodiscard]] friend constexpr bool operator==(OpFlags, OpFlags) noexcept = default;

private:
    constexpr explicit OpFlags(Word word) noexcept : word_{word} {}

    // The fields fill the byte, so each byte is a word of the layout.
    [[nodiscard]] static constexpr Word word_of_(uint8_t byte) noexcept {
        return Word::from_bits(byte).expect("the fields fill the byte");
    }

    Word word_{};
};

// The flags that an op of a region holds, in one byte: the inference mode, the
// mutability, the phase and the torch function mode, at their bits of OpFlags.
// The op holds the gradient mode in a field of its own, and the tag of scalar
// slot 4 in the word of its scalar kinds.  So no value of this type has one of
// the two, and its byte is the byte of an image of a region and of a trace
// record.
class StoredOpFlags {
public:
    constexpr StoredOpFlags() noexcept = default;

    // The stored fields of the flags of an entry of the ring, or of a stored byte
    // that OpFlags::from_stored_byte took.  One mask.
    [[nodiscard]] static constexpr StoredOpFlags of(OpFlags flags) noexcept {
        return StoredOpFlags{flags.without_ring_fields()};
    }

    [[nodiscard]] constexpr bool is_inference_mode() const noexcept { return flags_.is_inference_mode(); }
    [[nodiscard]] constexpr bool is_mutable() const noexcept { return flags_.is_mutable(); }
    [[nodiscard]] constexpr TrainingPhase phase() const noexcept { return flags_.phase(); }
    [[nodiscard]] constexpr bool is_torch_function() const noexcept { return flags_.is_torch_function(); }

    // The byte of the flags.
    [[nodiscard]] constexpr uint8_t bits() const noexcept { return flags_.bits(); }

    [[nodiscard]] friend constexpr bool operator==(StoredOpFlags, StoredOpFlags) noexcept = default;

private:
    constexpr explicit StoredOpFlags(OpFlags flags) noexcept : flags_{flags} {}

    OpFlags flags_{};
};

}  // namespace crucible

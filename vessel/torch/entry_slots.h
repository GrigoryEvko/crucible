#pragma once

// The scalar slots of a trace entry, and the digest of what does not fit.
//
// A trace entry holds five scalars inline (TraceRing::Entry::scalar_values),
// and it has a record for at most kMaxOpInputs inputs and kMaxOpOutputs outputs
// (crucible/OpRecords.h).
// The content hash of a region folds the scalars and the input metadata that
// the entry carries, so a scalar or an input tensor past those limits would
// stay out of the hash.  A fused optimizer step carries one step size for
// each parameter, and two steps that differ only past the fifth scalar would
// then hash equal.
//
// An operation that overflows a limit keeps the scalars before its digest
// slot as they are, and the digest slot holds the overflow digest.  The
// digest folds each scalar with its tag, the count of the scalars, the
// metadata of each input tensor past the metadata limit, and the count of
// those tensors.  The digest slot has the tag INT.  An operation that
// overflows no limit keeps its scalars as they are and has no digest, so its
// entry is the entry that a path with no digest writes.
//
// Each slot has the tag of its boxed value (ScalarType2 of TraceRing.h).  Each
// argument that gives no input record gives a slot, also an absent one and one
// that no slot can hold (the slots of an argument with no plain value).
//
// The guard word of an entry (compute_shape_hash) folds the input metadata
// and the scalar slots after they are written.
//
// The boxed fallback, the unboxed kernels and the C entries use these types,
// so the three paths write the same entry for one operation.  The header
// holds no PyTorch type, so a test of each build can drive it.

#include <crucible/MerkleDag.h>
#include <crucible/OpRecords.h>
#include <crucible/ScalarTail.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <foundation/reflect/Hash.h>

#include <cstdint>

namespace crucible::vessel {

// The slots of the frame of one op on each recording path.  An op with more
// tensors keeps its records in a run of the heap (crucible/OpRecords.h), and its
// entry is the same on each path.
inline constexpr uint32_t MAX_INLINE_METAS = 32;

// The inline scalar slots of a trace entry.
inline constexpr uint16_t kInlineScalars =
    static_cast<uint16_t>(decltype(crucible::TraceRing::Entry::scalar_values)::size());

// The index of an inline scalar slot.
using ScalarSlot = crucible::ScalarSlot;

// The seed of each overflow fold: "overflow" in ASCII.
inline constexpr uint64_t kOverflowSeed = 0x6f766572666c6f77ULL;

// =====================================================================
// FNV-1a
//
// One definition for both recording paths, the Python ctypes path in
// vessel_api.cpp and the list of exceptions below.  The background thread
// joins a trace entry to the schema table on this hash, so two spellings of
// the fold would give two schema hashes for one operator.  The guard word of
// an entry is a different fold (compute_shape_hash).
// =====================================================================

inline constexpr uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
inline constexpr uint64_t kFnvPrime = 0x100000001b3ULL;

// One step of the fold: one byte goes into the accumulator.
[[nodiscard]] constexpr uint64_t fnv1a_step(uint64_t accumulator, uint8_t byte) noexcept {
    return (accumulator ^ byte) * kFnvPrime;
}

// The fold over the characters of a text.  Complexity: O(n) in the
// characters.
[[nodiscard]] constexpr uint64_t fnv1a_text(::fixy::TextView text, uint64_t accumulator = kFnvOffset) noexcept {
    for (const char character : text)
        accumulator = fnv1a_step(accumulator, static_cast<uint8_t>(character));
    return accumulator;
}

// =====================================================================
// The schema hash of a name
//
// The schema hash of an operator is the fold over its name, "namespace::name"
// with ".overload" when the overload is named.  The value zero is the sentinel
// of no schema: the content hash and the region cache key on it, and the
// schema table refuses it.  A name comes from outside the program: the
// libtorch that the process links gives the names of the fallback, and Python
// gives the names of crucible_hash_string.  So a fold can be zero.  The door
// maps the fold zero to kZeroFoldSchemaHash and keeps each other fold.  Its
// type tells that the hash is not zero, so no later reader tests it, and no
// name ends the process.  The fallback, crucible_hash_string, the list of the
// structural scalars and the generator of aten_op_table.h
// (utils/assay/loop/derive/aten_ops.py) give one schema hash for one name.
// =====================================================================

// A schema hash that is not zero.
using NameSchemaHash = ::fixy::NonZero<crucible::SchemaHash>;

// The schema hash of each name whose fold is zero: the fold of the empty
// text, which no schema name has.
inline constexpr uint64_t kZeroFoldSchemaHash = kFnvOffset;

// The schema hash of a fold: kZeroFoldSchemaHash for the fold zero, and the
// fold for each other fold.  Complexity: constant.
[[nodiscard]] constexpr NameSchemaHash schema_hash_of_fold(crucible::SchemaHash fold) noexcept {
    const crucible::SchemaHash hash = fold.raw() == 0 ? crucible::SchemaHash{kZeroFoldSchemaHash} : fold;
    return ::fixy::mint_refined<::fixy::non_zero>(hash);
}

// The schema hash of a name.  Complexity: O(n) in the characters.
[[nodiscard]] constexpr NameSchemaHash schema_hash_of_name(::fixy::TextView name) noexcept {
    return schema_hash_of_fold(crucible::SchemaHash{fnv1a_text(name)});
}

// =====================================================================
// The role of a scalar argument
//
// The type of an argument in the ATen schema gives the role of each slot that
// it fills (ScalarRole of crucible/Types.h).  An argument of the type Scalar,
// float or double, and each element of a list of them, is data.  An argument
// of each other type is structural.  An optional takes the role of its
// payload, and an absent optional fills one structural slot.  The rule reads
// the schema of PyTorch, which is its stable contract, and no value of the
// argument.
//
// A data value never changes the shape of an output or the op sequence: an
// op whose decomposition depends on the value runs other nested ops, and the
// guard of the first different op diverges.  A kernel that takes a data value
// gives each value its meaning at run time, also a value with an arm of its
// own, such as beta = 0 of addmm, which reads no element of its input.
//
// The list below gives the role structural to the arguments of the type
// Scalar or float whose value changes the shape of an output or picks the arm
// of the kernel.  Each row names the schema, the position of the argument in
// the schema, and the reason.
// =====================================================================

// The position of an argument in the schema of an operator.  The unboxed
// kernels and the boxed fallback count the arguments in the same order.  An
// operator of the table of aten_op_table.h has at most 32 arguments, and an
// argument at a later position is structural on the two paths.  The position
// is an Index in the role of an argument, so the inline scalar slot of an op
// (crucible::ScalarSlot), whose Index<5> converts to an Index<32>, is no
// position.
inline constexpr uint32_t kMaxSchemaArguments = 32;

namespace side {

// The role of the index of an argument of a schema.
struct SchemaArgument final {};

}  // namespace side

using ArgumentPosition = ::fixy::Side<side::SchemaArgument, ::fixy::Index<kMaxSchemaArguments>>;

// The position at a number, or no value past the last position.  One compare.
[[nodiscard]] constexpr ::fixy::Option<ArgumentPosition> argument_position_at(size_t position) noexcept {
    for (const ::fixy::Index<kMaxSchemaArguments> index : ::fixy::Index<kMaxSchemaArguments>::check(position))
        return ::fixy::Option<ArgumentPosition>::some(ArgumentPosition{index});
    return ::fixy::Option<ArgumentPosition>{::fixy::none};
}

// One argument of the type Scalar or float that is structural.
struct StructuralScalar {
    ::fixy::TextView schema;
    uint32_t position = 0;
    ::fixy::TextView reason;
};

inline constexpr ::fixy::FixedArray<StructuralScalar, 16> kStructuralScalars{
    // The kernel of pow picks an arm by the exponent: a square, a square
    // root, a reciprocal or a general power.  So the value guards the arm.
    StructuralScalar{"aten::pow.Tensor_Scalar", 1, "the exponent picks the arm of the kernel"},
    StructuralScalar{"aten::pow.Tensor_Scalar_out", 1, "the exponent picks the arm of the kernel"},
    StructuralScalar{"aten::pow_.Scalar", 1, "the exponent picks the arm of the kernel"},
    // The values of arange give the count of the elements of its output.
    StructuralScalar{"aten::arange", 0, "the end gives the length of the output"},
    StructuralScalar{"aten::arange.start", 0, "the start gives the length of the output"},
    StructuralScalar{"aten::arange.start", 1, "the end gives the length of the output"},
    StructuralScalar{"aten::arange.start_step", 0, "the start gives the length of the output"},
    StructuralScalar{"aten::arange.start_step", 1, "the end gives the length of the output"},
    StructuralScalar{"aten::arange.start_step", 2, "the step gives the length of the output"},
    StructuralScalar{"aten::arange.out", 0, "the end gives the length of the output"},
    StructuralScalar{"aten::arange.start_out", 0, "the start gives the length of the output"},
    StructuralScalar{"aten::arange.start_out", 1, "the end gives the length of the output"},
    StructuralScalar{"aten::arange.start_out", 2, "the step gives the length of the output"},
    // The order of a vector norm picks the arm of the reduction: a count, a
    // sum of the magnitudes, a root of the sum of the squares, a maximum or a
    // general power.  clip_grad_norm_ calls the two of them.
    StructuralScalar{"aten::linalg_vector_norm", 1, "the order picks the arm of the reduction"},
    StructuralScalar{"aten::_foreach_norm.Scalar", 1, "the order picks the arm of the reduction"},
    StructuralScalar{"aten::norm.Scalar", 1, "the order picks the arm of the reduction"},
};

// True when the argument at position of the operator of schema_hash is in
// kStructuralScalars.  O(rows): the unboxed kernels ask at compile time, and
// the boxed fallback asks once for each schema, in its cold miss.
[[nodiscard]] constexpr bool is_structural_scalar(crucible::SchemaHash schema_hash,
                                                  ArgumentPosition position) noexcept {
    for (const StructuralScalar& row : kStructuralScalars) {
        if (schema_hash_of_name(row.schema).value() == schema_hash && row.position == position.value().raw())
            return true;
    }
    return false;
}

// The positions of the operator of schema_hash that kStructuralScalars names,
// one bit for each: bit i for the position i.  The same answer as
// is_structural_scalar at each position, from one walk of the rows, so O(rows).
[[nodiscard]] constexpr uint32_t structural_positions_of(crucible::SchemaHash schema_hash) noexcept {
    uint32_t positions = 0;
    for (const StructuralScalar& row : kStructuralScalars) {
        if (row.position < kMaxSchemaArguments && schema_hash_of_name(row.schema).value() == schema_hash)
            positions |= uint32_t{1} << row.position;
    }
    return positions;
}

// The arguments of a schema whose slots are data: the set of their positions.
// An argument past kMaxSchemaArguments is structural.  The set is a BitSet of
// one word of 32 bits, keyed by the position.  A cache slot of the boxed
// fallback keeps the word of the set (bits()), and from_bits gives the set
// back.
class DataArguments {
public:
    constexpr DataArguments() noexcept = default;

    // The door from the word of a cache slot.  A word of 32 bits holds no bit
    // past the positions, so each word gives a set.
    [[nodiscard]] static constexpr DataArguments from_bits(uint32_t bits) noexcept {
        return DataArguments{::fixy::mint_bit_set_from_bits<kMaxSchemaArguments, ArgumentPosition>(bits).expect(
            "a word of 32 bits holds only the bits of the positions")};
    }

    // The same arguments with the argument at position data.
    [[nodiscard]] constexpr DataArguments with_data(ArgumentPosition position) const noexcept {
        DataArguments changed{*this};
        changed.positions_.set(position);
        return changed;
    }

    // The role of the argument at position, and structural past the last
    // position.
    [[nodiscard]] constexpr crucible::ScalarRole role(size_t position) const noexcept {
        for (const ArgumentPosition argument : argument_position_at(position))
            return positions_.test(argument) ? crucible::ScalarRole::DATA : crucible::ScalarRole::STRUCTURAL;
        return crucible::ScalarRole::STRUCTURAL;
    }

    [[nodiscard]] constexpr uint32_t bits() const noexcept { return positions_.bits(); }

private:
    using Positions = ::fixy::BitSet<kMaxSchemaArguments, ArgumentPosition>;

    constexpr explicit DataArguments(const Positions& positions) noexcept : positions_{positions} {}

    Positions positions_{};
};

// =====================================================================
// The slots of an argument with no plain value
//
// Each argument of an operation, and each element of a list argument, gives an
// input record or a scalar slot.  So no argument leaves the entry with no
// trace, and two operations that differ in an argument differ in their
// entries, as far as the record path can read the argument.  An integer, a
// float and a bool are the value of their slot.  The other arguments follow
// these rules, on each of the three recording paths:
//
//   an absent argument   None of an optional, an undefined tensor, and a None
//                        in a list.  A slot of the tag NONE whose value is the
//                        place of the argument (absent_slot).  Two calls that
//                        leave out another argument then give two entries,
//                        such as clamp with a tensor min and with a tensor max.
//   a text               a slot of the tag INT that holds the text itself, for
//                        a text of at most kMaxSlotText bytes (text_slot).  A
//                        longer text is an opaque argument.
//   a device             a slot of the tag INT that holds the type and the
//                        index (device_slot)
//   an opaque argument   one that no slot can hold, such as a complex number,
//                        a symbolic number or a generator.  A slot of the tag
//                        NONE whose top bit is set, over a fold of the kind and
//                        of what the path can read (opaque_slot).
//
// A replay reads the value of each slot back, except of an opaque one.  So the
// prepare of a replay refuses an operation with an opaque argument, and
// is_opaque_slot tells it from an absent one.  An opaque slot of a generator
// folds the kind alone, because the record path cannot tell two generators
// apart.
//
// Each of these slots is structural: another value is another operation, and
// the replay guard diverges at it.
//
// An opaque argument of some kinds can hold a tensor of the program, such as
// the storage of set_ or a list of lists of tensors.  No record names that
// tensor, so the operation has a tensor with no record.  The push of the slot
// counts it (is_hiding_slot), and the tail of the operation then tells it
// (TailRole::LEFT_OUT of crucible/ScalarTail.h).
// =====================================================================

// The kinds of an opaque argument.  The value is the first byte of its fold.
enum class OpaqueKind : uint8_t {
    // A text of more than kMaxSlotText bytes.
    text = 1,
    // A complex number, as the sixteen bytes of its two doubles.
    complex_number = 2,
    // A symbolic number, whose value the record path cannot read.
    symbolic_number = 3,
    // An unsigned integer past the range of int64_t, as its value and a zero.
    unsigned_number = 4,
    generator = 5,
    storage = 6,
    stream = 7,
    // A value of each other kind, which only the boxed path can meet.
    other = 8,
};

// The element of an argument that is no list, for absent_slot.
inline constexpr uint32_t kNoElement = UINT32_MAX;

// The value of the slot of an absent argument: the position of the argument in
// the schema in the low 32 bits, and in the bits above them the index of the
// element plus one, or 0 for an argument that is no list.  The value is never
// negative, because an index below kNoElement keeps the top bit clear for each
// list that a call can hold.
[[nodiscard]] constexpr int64_t absent_slot(uint32_t position, uint32_t element = kNoElement) noexcept {
    const uint64_t place = element == kNoElement ? 0 : (uint64_t{element} + 1) & 0x7fffffffU;
    return ::fixy::bit_cast<int64_t>((place << 32) | uint64_t{position});
}

// True for the value of the slot of an absent element of a list, among the
// values of the tag NONE.
[[nodiscard]] constexpr bool is_element_slot(int64_t value) noexcept { return value >= (int64_t{1} << 32); }

// The bit that marks an opaque slot.
inline constexpr uint64_t kOpaqueMark = uint64_t{1} << 63;

// The largest unsigned integer that a slot of the tag INT holds.
inline constexpr uint64_t kMaxSignedInteger = kOpaqueMark - 1;

// The value of the slot of an opaque argument, from the fold of the bytes that
// the path can read (fnv1a_text or fnv1a_step), whose seed is opaque_seed of
// the kind.
[[nodiscard]] constexpr uint64_t opaque_seed(OpaqueKind kind) noexcept {
    return fnv1a_step(kFnvOffset, ::fixy::bit_cast<uint8_t>(kind));
}
[[nodiscard]] constexpr int64_t opaque_slot(uint64_t fold) noexcept {
    return ::fixy::bit_cast<int64_t>(fold | kOpaqueMark);
}

// True for the value of an opaque slot, among the values of the tag NONE.
[[nodiscard]] constexpr bool is_opaque_slot(int64_t value) noexcept { return value < 0; }

// True for a kind of an opaque argument that can hold a tensor of the program.
// The kind other holds each value that no other kind names: a list of lists, a
// dict, a tuple, an object of a class, and each value of a later PyTorch.
[[nodiscard]] constexpr bool can_hide_tensor(OpaqueKind kind) noexcept {
    switch (kind) {
        case OpaqueKind::storage:
        case OpaqueKind::other:
            return true;
        case OpaqueKind::text:
        case OpaqueKind::complex_number:
        case OpaqueKind::symbolic_number:
        case OpaqueKind::unsigned_number:
        case OpaqueKind::generator:
        case OpaqueKind::stream:
            return false;
        default:
            ::fixy::unreachable();
    }
}

// True for the value of the slot of an opaque argument that can hold a tensor,
// among the values of the tag NONE.  A slot of these kinds folds the kind
// alone, so each kind has one value on each of the recording paths.  A test
// compares it with can_hide_tensor for each kind.
[[nodiscard]] constexpr bool is_hiding_slot(int64_t value) noexcept {
    return value == opaque_slot(opaque_seed(OpaqueKind::storage))
        || value == opaque_slot(opaque_seed(OpaqueKind::other));
}

// The most bytes of a text that a slot holds.
inline constexpr std::size_t kMaxSlotText = 7;

// The value of the slot of a text of at most kMaxSlotText bytes: the bytes from
// the low end on, and the length in the top byte.  So each such text has a
// value of its own.  Linear in the characters.
[[nodiscard]] constexpr int64_t text_slot(::fixy::TextView text) noexcept {
    CRUCIBLE_PRE(text.size() <= kMaxSlotText);
    uint64_t word = uint64_t{text.size()} << 56;
    uint32_t shift = 0;
    for (const char character : text) {
        word |= uint64_t{::fixy::bit_cast<uint8_t>(character)} << shift;
        shift += 8;
    }
    return ::fixy::bit_cast<int64_t>(word);
}

// The text that text_slot put into a slot.  Linear in the characters.
[[nodiscard]] constexpr ::fixy::FixedText<kMaxSlotText> text_of_slot(int64_t slot) noexcept {
    const uint64_t word = ::fixy::bit_cast<uint64_t>(slot);
    const uint64_t length = word >> 56;
    CRUCIBLE_PRE(length <= kMaxSlotText);
    ::fixy::FixedText<kMaxSlotText> text{};
    for (uint64_t position = 0; position < length; ++position)
        text.append(::fixy::bit_cast<char>(::fixy::wrapping_narrow<uint8_t>(word >> (8 * position))))
            .expect("the text fits");
    return text;
}

// The value of the slot of a device: the ordinal of its type in the bits from
// 8 on, and its index as one byte below them, which is 255 for a device with no
// index.
[[nodiscard]] constexpr int64_t device_slot(int8_t type, int8_t index) noexcept {
    return (int64_t{type} << 8) | int64_t{::fixy::bit_cast<uint8_t>(index)};
}

// The ordinal of the type and the index of the device that device_slot put into
// a slot.
[[nodiscard]] constexpr int8_t device_type_of_slot(int64_t slot) noexcept {
    return ::fixy::wrapping_narrow<int8_t>(slot >> 8);
}
[[nodiscard]] constexpr int8_t device_index_of_slot(int64_t slot) noexcept {
    return ::fixy::wrapping_narrow<int8_t>(slot);
}

// Pushes the slot of an absent argument.
template <class Scalars>
constexpr void push_absent(Scalars& scalars, uint32_t position, uint32_t element = kNoElement) noexcept {
    scalars.push(absent_slot(position, element), crucible::ScalarType2::NONE, crucible::ScalarRole::STRUCTURAL);
}

// Pushes the slot of an opaque argument from its fold.  Such an argument is
// rare, and a cold function leaves the one copy of the push in line in the
// branch of a plain number.
template <class Scalars>
CRUCIBLE_COLD constexpr void push_opaque(Scalars& scalars, uint64_t fold) noexcept {
    scalars.push(opaque_slot(fold), crucible::ScalarType2::NONE, crucible::ScalarRole::STRUCTURAL);
}

// Pushes the slot of an opaque argument that a path reads as two words, such
// as the two doubles of a complex number.
template <class Scalars>
constexpr void push_opaque_pair(Scalars& scalars, OpaqueKind kind, uint64_t first, uint64_t second) noexcept {
    uint64_t fold = opaque_seed(kind);
    for (const uint64_t word : ::fixy::FixedArray<uint64_t, 2>{first, second}) {
        for (uint32_t shift = 0; shift < 64; shift += 8)
            fold = fnv1a_step(fold, ::fixy::wrapping_narrow<uint8_t>(word >> shift));
    }
    push_opaque(scalars, fold);
}

// What a path reads of one number.
enum class NumberKind : uint8_t {
    floating,
    boolean,
    // An integer, as the bits of an int64_t.
    integer,
    // An integer that is not negative, as a uint64_t.
    unsigned_integer,
    // The two doubles of a complex number.
    complex,
    // A symbolic number, whose value no path can read.
    symbolic,
};

// One number as a path reads it: its kind and its bits.  `second` holds the
// imaginary part of a complex number, and zero for each other kind.
struct Number {
    NumberKind kind = NumberKind::symbolic;
    uint64_t first = 0;
    uint64_t second = 0;
};

// Pushes the slot of a number, with the tag of its boxed value.  A number that
// no slot holds gives an opaque slot.  A reader knows the kind at each of its
// calls, so the switch folds in line.
template <class Scalars>
CRUCIBLE_INLINE constexpr void push_number(Scalars& scalars, Number number, crucible::ScalarRole role) noexcept {
    switch (number.kind) {
        case NumberKind::floating:
            return scalars.push(::fixy::bit_cast<int64_t>(number.first), crucible::ScalarType2::FLOAT, role);
        case NumberKind::boolean:
            return scalars.push(::fixy::bit_cast<int64_t>(number.first), crucible::ScalarType2::BOOL, role);
        case NumberKind::unsigned_integer:
            if (number.first > kMaxSignedInteger) [[unlikely]]
                return push_opaque_pair(scalars, OpaqueKind::unsigned_number, number.first, 0);
            [[fallthrough]];
        case NumberKind::integer:
            return scalars.push(::fixy::bit_cast<int64_t>(number.first), crucible::ScalarType2::INT, role);
        case NumberKind::complex:
            return push_opaque_pair(scalars, OpaqueKind::complex_number, number.first, number.second);
        case NumberKind::symbolic:
            return push_opaque(scalars, opaque_seed(OpaqueKind::symbolic_number));
        default:
            ::fixy::unreachable();
    }
}

// The element type of the record of a result that is one number, or none for a
// symbolic number, which gives no record.
[[nodiscard]] constexpr ::fixy::Option<crucible::ScalarType> result_type_of(NumberKind kind) noexcept {
    switch (kind) {
        case NumberKind::floating:
            return ::fixy::some(crucible::ScalarType::Double);
        case NumberKind::boolean:
            return ::fixy::some(crucible::ScalarType::Bool);
        case NumberKind::integer:
        case NumberKind::unsigned_integer:
            return ::fixy::some(crucible::ScalarType::Long);
        case NumberKind::complex:
            return ::fixy::some(crucible::ScalarType::ComplexDouble);
        case NumberKind::symbolic:
            return ::fixy::none;
        default:
            ::fixy::unreachable();
    }
}

// Gives each element of a list argument and its index to body, and folds the
// length of the list into the guard word (ListShape).  An element of a list of
// PyTorch can be a proxy, so the walk takes each element as the list gives it.
// Linear in the elements.
template <class Scalars, class List, class Body>
CRUCIBLE_INLINE constexpr void push_list(Scalars& scalars, List&& list, Body&& body) {
    uint32_t length = 0;
    for (auto&& element : list) {
        body(element, length);
        ++length;
    }
    scalars.lists.fold(length);
}

// Pushes the slot of a text.  Linear in the characters.
template <class Scalars>
constexpr void push_text(Scalars& scalars, ::fixy::TextView text) noexcept {
    if (text.size() > kMaxSlotText) {
        push_opaque(scalars, fnv1a_text(text, opaque_seed(OpaqueKind::text)));
        return;
    }
    scalars.push(text_slot(text), crucible::ScalarType2::INT, crucible::ScalarRole::STRUCTURAL);
}

// The seed of the fold of the list lengths: "listlens" in ASCII.
inline constexpr uint64_t kListSeed = 0x6c6973746c656e73ULL;

// The lengths of the list arguments of an operation, in the order of its
// arguments.  The slots of the record flatten each list with no length, so
// two calls that split the same slots another way, such as [2, 3] and [3, 1]
// against [2] and [3, 3, 1], give the same slots.  The guard word folds each
// length as a full 64-bit value, so the two calls give two words
// (compute_shape_hash).  The word takes one step of the fold for each list,
// so a different count of lists gives a different chain of steps, and the
// word needs no step for the count.  The length of a list is the count of its
// elements as the caller gave the list, also of an element that gives no
// slot, such as a symbolic integer.  A list of tensors, of optional tensors,
// of integers, of floats and of numbers each counts.  An absent optional list
// counts no list: it is one NONE slot.  `count` counts the lists.  O(1) for
// each list.
//
// The shape also keeps the first kMaxTailLists lengths while each is at most
// kMaxTailLength (crucible/ScalarTail.h), for the tail of an op with two or
// more lists (append_list_lengths).  `held` counts the kept lengths, so a
// shape with held below count has a list that the tail cannot hold.
struct ListShape {
    uint64_t word = kListSeed;
    uint32_t count = 0;
    uint32_t held = 0;
    ::fixy::FixedArray<uint8_t, crucible::kMaxTailLists> lengths{};

    void fold(uint64_t length) noexcept {
        word = ::foundation::reflect::combine_ids(word, length);
        if (held == count && length <= crucible::kMaxTailLength) {
            for (const ::fixy::Index<crucible::kMaxTailLists> index :
                 ::fixy::Index<crucible::kMaxTailLists>::check(held)) {
                lengths.set(index, ::fixy::narrow<uint8_t>(length).expect("the test keeps the length in 8 bits"));
                ++held;
            }
        }
        count = ::fixy::saturating_add(count, uint32_t{1});
    }

    // True when the tail of the op holds the length of each list.
    [[nodiscard]] bool holds_each_length() const noexcept { return held == count; }
};

template <bool MayOverflow>
struct ScalarArgs;

// The first kInlineScalars scalars of an operation, as the entry slots take
// them.  `stored` counts the values, and the slots past it hold zero with the
// tag INT.  `tags` holds the tag of each stored slot, two bits for each slot,
// slot 0 in the low bits, and `data` holds the data slots.  The copy into an
// entry is then one copy of the kInlineScalars slots and one write of the
// tags and of the data slots.
struct StoredScalars {
    ::fixy::FixedArray<int64_t, kInlineScalars> values{};
    uint16_t stored = 0;
    uint16_t tags = 0;
    crucible::DataSlots data{};

    // The check of the slot reads an Option of the Index, whose niche keeps
    // the record of each scalar at one compare.  The role goes on after it.
    void push(int64_t value, crucible::ScalarType2 tag, crucible::ScalarRole role) noexcept {
        for (const ::fixy::Index<crucible::kScalarSlots> index : ::fixy::Index<crucible::kScalarSlots>::check(stored)) {
            const ScalarSlot slot{index};
            values.set(index, value);
            tags = static_cast<uint16_t>(tags | (static_cast<uint32_t>(tag) << (crucible::kScalarTypeBits * stored)));
            data = data.with(slot, role);
            ++stored;
        }
    }
};

// The scalars of an operation whose scalar count has a compile-time bound at
// or below the inline slots.
//
// The width is taken from the entry field it is copied into. The unboxed path
// certifies its entries at compile time from this constant, so a count that
// can exceed the field has to fail the build rather than the entry.
template <>
struct ScalarArgs<false> {
    static constexpr uint16_t kCapacity = kInlineScalars;

    StoredScalars inline_scalars{};
    // The lengths of the list arguments.  An operation of this bound has no
    // list, because a list has no bound, so this one stays empty.
    ListShape lists{};

    void push(int64_t value, crucible::ScalarType2 tag, crucible::ScalarRole role) noexcept {
        inline_scalars.push(value, tag, role);
    }
};

// The scalars of an operation that can carry more than the inline slots.
// The first kCapacity stay inline, `count` counts each scalar, and `digest`
// folds each scalar and its tag.  The digest folds no value of a data scalar
// in the first kCapacity - 1 slots, because those slots stay inline in each
// entry and the replay binds them.  An entry that overflows puts its digest
// in the last slot or before it, so a data scalar at or past the last slot
// can go into the digest.  Such a scalar goes into the tail of the operation
// (crucible/ScalarTail.h), and the digest folds its tag and no value.  The
// replay binds the value from the tail.  A structural scalar at the same
// positions goes into the tail too, with the role STRUCTURAL, and the digest
// still folds its value.  The tail keeps it for a reader that rebuilds the
// arguments of the op, such as the replay of crucible_fallback.cpp.  O(1)
// for each push.
//
// The limit of the rule: the tail holds kTailValueCapacity value scalars,
// each at a position below 256, and keeps one slot for the saturated mark of
// the lengths of the lists (append_list_lengths).  A structural scalar past
// that limit stays out of the tail, and its value folds as before.  A data
// scalar past that limit has no place for its
// value, so its value folds, and in the entry it is structural
// (write_scalar_slots).  A changed value is then a divergence, after which the
// operation records again.  A fold of the tag alone would replay a changed
// value as a match with no value to bind.  `folded_data` counts such scalars,
// and the Vigil counts them in scalar_tail_overflows.  A wrapped number is a
// data scalar too, so the same rule holds for it (push_wrapped_number of
// record_kernel.h).
template <>
struct ScalarArgs<true> {
    static constexpr uint16_t kCapacity = kInlineScalars;
    // The largest position of a scalar of the tail.
    static constexpr uint32_t kMaxTailPosition = 255;
    // The odd multiplier of the step word of push.
    static constexpr uint64_t kStepMix = 0xbf58476d1ce4e5b9ULL;

    StoredScalars inline_scalars{};
    uint32_t count = 0;
    crucible::ScalarTail tail{};
    uint32_t folded_data = 0;
    // The arguments that can hold a tensor with no record (is_hiding_slot).
    uint32_t hidden_tensors = 0;
    // The lengths of the list arguments (ListShape), which the guard word
    // folds.
    ListShape lists{};

    // Pushes one scalar.  A scalar below the last inline slot only takes its
    // slot, and this arm is inline in each unit, because the recording path
    // pushes each scalar of an op.  Each other scalar, and an opaque one, goes
    // to push_past_.  An absent argument has the tag of an opaque one and a
    // value that is not negative, so it stays on the inline arm.
    CRUCIBLE_INLINE void push(int64_t value, crucible::ScalarType2 tag, crucible::ScalarRole role) noexcept {
        const bool is_opaque = tag == crucible::ScalarType2::NONE && is_opaque_slot(value);
        if (count >= kDigestStart || is_opaque) [[unlikely]] {
            push_past_(value, tag, role);
            return;
        }
        inline_scalars.push(value, tag, role);
        ++count;
    }

    // The digest of the scalars.  Only an entry that overflows reads it
    // (write_scalar_slots).  Linear in the inline slots.
    [[nodiscard]] uint64_t digest() const noexcept { return count > kDigestStart ? digest_ : fold_inline_(); }

private:
    // The position from which on a scalar can go into the digest slot.  Below
    // it, each scalar stays inline in each entry.  So the digest folds these
    // scalars from their slots, when a scalar past them comes or when an entry
    // overflows by its tensors alone.
    static constexpr uint32_t kDigestStart = uint32_t{kCapacity} - 1;

    // The digest after the fold of one scalar: one combine over two words.  The
    // step word holds the position in its high 32 bits and the tag in its low 8
    // bits.  The value word is the 64 bits of the value, or 0 for a bound value.
    // No bit of the step word shares a bit of the value word, so the pair of
    // words is injective over (position, tag, value): two scalars that differ
    // only in the tag give two step words.  The odd multiply is a bijection of
    // the step word.
    [[nodiscard]] static uint64_t fold_(uint64_t digest, uint32_t position, crucible::ScalarType2 tag, int64_t value,
                                        bool is_value_bound) noexcept {
        const uint64_t step = (uint64_t{position} << 32) | uint64_t{::fixy::bit_cast<uint8_t>(tag)};
        const uint64_t value_word = is_value_bound ? 0 : ::fixy::bit_cast<uint64_t>(value);
        return ::foundation::reflect::combine_ids(digest ^ (step * kStepMix), value_word);
    }

    // The digest of the inline scalars below kDigestStart.  A data scalar folds
    // no value, because the replay binds it from its slot.
    [[nodiscard, gnu::noinline, gnu::noclone]] uint64_t fold_inline_() const noexcept {
        uint64_t digest = kOverflowSeed;
        for (const ::fixy::Index<crucible::kScalarSlots> index : ::fixy::IndexRange<crucible::kScalarSlots>{}) {
            const uint32_t position = ::fixy::narrow<uint32_t>(index.raw()).expect("an inline slot is below five");
            if (position >= count || position >= kDigestStart) break;
            const crucible::ScalarType2 tag = ::fixy::enum_from_field<crucible::ScalarType2, crucible::kScalarTypeBits>(
                inline_scalars.tags >> (crucible::kScalarTypeBits * position));
            const bool is_data = inline_scalars.data.role(ScalarSlot{index}) == crucible::ScalarRole::DATA;
            digest = fold_(digest, position, tag, inline_scalars.values.at(index), is_data);
        }
        return digest;
    }

    // Pushes an opaque scalar, or a scalar at kDigestStart or past it, which
    // goes into the tail and into the digest.  One shared function, and no copy
    // in each kernel.  It is not cold: a convolution pushes seven scalars.
    [[gnu::noinline, gnu::noclone]] void push_past_(int64_t value, crucible::ScalarType2 tag,
                                                    crucible::ScalarRole role) noexcept {
        if (tag == crucible::ScalarType2::NONE && is_hiding_slot(value))
            hidden_tensors = ::fixy::saturating_add(hidden_tensors, uint32_t{1});
        if (count >= kDigestStart) {
            if (count == kDigestStart) digest_ = fold_inline_();
            const bool is_value_bound = push_tail_(value, tag, role);
            digest_ = fold_(digest_, count, tag, value, is_value_bound);
        }
        inline_scalars.push(value, tag, role);
        count = ::fixy::saturating_add(count, uint32_t{1});
    }

    // The digest of each scalar, for more than kDigestStart scalars.
    uint64_t digest_ = kOverflowSeed;

    // Puts a scalar at the position count into the tail, with the role of a
    // data scalar or of a structural scalar.  Gives true when the tail took
    // the value of a data scalar, so the digest folds no value of it.  A data
    // scalar that finds the tail full or its position past kMaxTailPosition
    // counts in folded_data.  A structural scalar gives false in each case,
    // because the digest folds its value.
    [[nodiscard]] bool push_tail_(int64_t value, crucible::ScalarType2 tag, crucible::ScalarRole role) noexcept {
        const bool is_data = role == crucible::ScalarRole::DATA;
        if (count > kMaxTailPosition) {
            if (is_data) folded_data = ::fixy::saturating_add(folded_data, uint32_t{1});
            return false;
        }
        const uint8_t position = ::fixy::narrow<uint8_t>(count).expect("the test keeps the position in 8 bits");
        if (!is_data) {
            static_cast<void>(tail.try_append_structural(value, position, tag));
            return false;
        }
        if (tail.try_append(value, position, tag)) return true;
        folded_data = ::fixy::saturating_add(folded_data, uint32_t{1});
        return false;
    }
};

// The tensors of an operation past the ports of an op (kMaxOpInputs and
// kMaxOpOutputs of crucible/OpRecords.h), which have no record.
// Each input folds the fields that the content hash reads of a recorded input:
// the rank, each extent, each stride, the element type, the device, the layout,
// the negative and conjugate bits and the storage offset.  O(ndim) for each
// fold.  A result follows from the operation and its inputs, so it only counts.
// The tail of the operation holds the count of the two (append_left_out).
//
// Only RecordSeats counts a tensor here (leave_out).
template <uint32_t Capacity, bool MayOverflow>
class RecordSeats;

class TensorOverflow {
public:
    constexpr TensorOverflow() noexcept = default;

    [[nodiscard]] constexpr uint32_t inputs() const noexcept { return inputs_; }
    [[nodiscard]] constexpr uint32_t results() const noexcept { return results_; }
    // The digest of the inputs with no record.
    [[nodiscard]] constexpr uint64_t digest() const noexcept { return digest_; }

    // The count of the tensors with no record.
    [[nodiscard]] uint32_t left_out() const noexcept { return ::fixy::saturating_add(inputs_, results_); }

private:
    template <uint32_t Capacity, bool MayOverflow>
    friend class RecordSeats;

    void count_result_() noexcept { results_ = ::fixy::saturating_add(results_, uint32_t{1}); }

    void fold_input_(crucible::TensorMeta const& meta) noexcept {
        uint64_t digest = ::foundation::reflect::combine_ids(digest_, meta.ndim);
        for (uint8_t d = 0; d < meta.ndim; d++) {
            digest = ::foundation::reflect::combine_ids(digest,
                                                        static_cast<uint64_t>(crucible::raw_tensor_dim(meta.sizes[d])));
            digest = ::foundation::reflect::combine_ids(
                digest, static_cast<uint64_t>(crucible::raw_tensor_dim(meta.strides[d])));
        }
        // The placement word is the word of the fields of a tensor with the
        // rank field zero (placement_fields_of), because the digest folds the
        // rank above.  The device comes through device_of, as in the content
        // hash.  The layout, the negative and conjugate bits and the storage
        // offset fold as in the word of a tensor (pack_tensor_word), so an
        // input past the limit keeps each fact that changes the elements that
        // the op reads.
        const uint64_t placement = crucible::placement_fields_of(meta).bits();
        const uint64_t offset_word = static_cast<uint64_t>(meta.storage_offset) * crucible::detail::kStorageOffsetMix;
        digest_ = ::foundation::reflect::combine_ids(digest, placement ^ offset_word);
        inputs_ = ::fixy::saturating_add(inputs_, uint32_t{1});
    }

    uint32_t inputs_ = 0;
    uint32_t results_ = 0;
    uint64_t digest_ = kOverflowSeed;
};

// The tensor overflow of an operation that cannot overflow: no state.
struct NoTensorOverflow {};

template <bool MayOverflow>
struct tensor_overflow_of {
    using type = TensorOverflow;
};

template <>
struct tensor_overflow_of<false> {
    using type = NoTensorOverflow;
};

// The seats of the tensors of one operation among the Capacity slots of its
// frame: the inputs first, then the outputs.  A recording path asks here for
// the seat of each tensor, and nothing else writes the counts.  When no seat is
// free, the path keeps the record in the run of a wide op (keep_wide_record of
// record_kernel.h).  A tensor past the ports of an op gets no record at all.
// leave_out counts it in the overflow of the operation, and the tail of the
// operation then tells it (append_left_out).  So no recording path drops a
// tensor with no sign.
//
// An operation that cannot overflow has a seat for each tensor of its
// signature (family_of_row of record_kernel.h), so it has no overflow.
template <uint32_t Capacity, bool MayOverflow>
class RecordSeats {
public:
    // Gives the position of the record of the next input to on_seat, or runs
    // on_full when no seat is free.  O(1), and the cost of the body that runs.
    template <class OnSeat, class OnFull>
    CRUCIBLE_INLINE void seat_input(OnSeat&& on_seat, OnFull&& on_full) noexcept {
        if (counts_.inputs < Capacity) {
            on_seat(uint32_t{counts_.inputs});
            ++counts_.inputs;
        } else if constexpr (MayOverflow) {
            on_full();
        }
    }

    // Gives the position of the record of the next result to on_seat, or runs
    // on_full when no seat is free.  O(1), and the cost of the body that runs.
    template <class OnSeat, class OnFull>
    CRUCIBLE_INLINE void seat_result(OnSeat&& on_seat, OnFull&& on_full) noexcept {
        if (counts_.total() < Capacity) {
            on_seat(counts_.total());
            ++counts_.outputs;
        } else if constexpr (MayOverflow) {
            on_full();
        }
    }

    // Counts a result with no free seat, for a loop over results that makes no
    // call.  The path takes the count back after the last result
    // (take_unseated_results), so it never reaches the overflow.  O(1).
    CRUCIBLE_INLINE void count_unseated_result() noexcept
        requires MayOverflow
    {
        overflow_.count_result_();
    }

    // The results that count_unseated_result counted, and then none.  O(1).
    [[nodiscard]] uint32_t take_unseated_results() noexcept
        requires MayOverflow
    {
        const uint32_t unseated = overflow_.results_;
        overflow_.results_ = 0;
        return unseated;
    }

    // Counts a tensor that gets no record.  The overflow digest folds the meta
    // of an input.  O(ndim).
    void leave_out(crucible::RecordSide side, crucible::TensorMeta const& meta) noexcept
        requires MayOverflow
    {
        if (side == crucible::RecordSide::input)
            overflow_.fold_input_(meta);
        else
            overflow_.count_result_();
    }

    // The counts of the records, at most Capacity in all.
    [[nodiscard]] CRUCIBLE_INLINE crucible::OpRecordCounts counts() const noexcept {
        const crucible::OpRecordCounts held = counts_;
        [[assume(held.total() <= Capacity)]];
        return held;
    }

    // The tensors with no record.
    [[nodiscard]] CRUCIBLE_INLINE TensorOverflow const& overflow() const& noexcept
        requires MayOverflow
    {
        return overflow_;
    }
    void overflow() const&& = delete("the overflow is a part of the seats, and temporary seats end first");

private:
    crucible::OpRecordCounts counts_{};
    [[no_unique_address]] typename tensor_overflow_of<MayOverflow>::type overflow_{};
};

// The meta of a result that is one scalar, such as the value of
// _local_scalar_dense.  The value lives on the host and has no storage, so
// the meta has rank zero and no data address.  The background pipeline gives
// an output with no data address no slot, and the operation keeps the output
// that drives the control flow of the caller.
[[nodiscard]] inline crucible::TensorMeta scalar_result_meta(crucible::ScalarType dtype) noexcept {
    crucible::TensorMeta meta{};
    meta.dtype = dtype;
    meta.device_type = crucible::DeviceType::CPU;
    return meta;
}

// Copies the stored scalars and their tags into the slots of an entry.  The
// slots past the count hold zero with the tag INT in scalars, so the entry
// holds them there too.  The two Views have one fixed extent, so the copy of
// the kInlineScalars slots has no check and no count.  The tag of slot 4 is in
// op_flags, and the other fields of op_flags stay.  O(kInlineScalars).
inline void copy_stored_scalars(crucible::TraceRing::Entry& entry, StoredScalars const& scalars) noexcept {
    entry.num_scalar_args = static_cast<uint8_t>(scalars.stored);
    entry.set_data_slots(scalars.data);
    entry.scalar_values.copy_from(scalars.values.view());
    entry.set_packed_scalar_types(scalars.tags);
}

// Writes the scalar slots of an entry for an operation that cannot
// overflow.  O(kInlineScalars).
inline void write_scalar_slots(crucible::TraceRing::Entry& entry, ScalarArgs<false> const& scalars) noexcept {
    copy_stored_scalars(entry, scalars.inline_scalars);
}

// True when the entry of the operation holds the overflow digest
// (write_scalar_slots).  Only then do the scalars of the tail stay out of the
// inline slots.
[[nodiscard]] inline bool overflows_slots(ScalarArgs<true> const& scalars, TensorOverflow const& tensors) noexcept {
    return scalars.count > kInlineScalars || tensors.inputs() != 0;
}

// Writes the scalar slots of an entry for an operation that can overflow.
// With no overflow, the slots hold the scalars as they are.  With one, the
// first scalars stay, and the slot after them holds the overflow digest.
// O(kInlineScalars).
inline void write_scalar_slots(crucible::TraceRing::Entry& entry, ScalarArgs<true> const& scalars,
                               TensorOverflow const& tensors) noexcept {
    copy_stored_scalars(entry, scalars.inline_scalars);
    const uint16_t stored = scalars.inline_scalars.stored;
    const bool overflows = overflows_slots(scalars, tensors);
    if (overflows) [[unlikely]] {
        const uint16_t digest_slot = ::fixy::min(stored, static_cast<uint16_t>(kInlineScalars - 1));
        uint64_t digest = ::foundation::reflect::combine_ids(scalars.digest(), scalars.count);
        digest = ::foundation::reflect::combine_ids(digest, tensors.digest());
        digest = ::foundation::reflect::combine_ids(digest, tensors.inputs());
        entry.scalar_values.set(
            crucible::scalar_slot_at(digest_slot).expect("the digest slot is the last slot or before it").take(),
            static_cast<int64_t>(digest));
        entry.num_scalar_args = static_cast<uint8_t>(digest_slot + 1);
        // The digest slot holds an integer, so its tag is INT, and it is
        // structural.  The bits of a slot past it are zero.
        const uint32_t kept_bits = crucible::kScalarTypeBits * digest_slot;
        entry.set_packed_scalar_types(
            static_cast<uint16_t>(scalars.inline_scalars.tags & ((uint32_t{1} << kept_bits) - 1)));
        entry.set_data_slots(scalars.inline_scalars.data.first(
            crucible::ScalarCount::check(digest_slot).expect("the digest slot is a count of the slots")));
    }
}

// True when the operation gives a tail (tail_of_scalars): its entry overflows,
// it has two or more lists, or a tensor of it has no record.  An op with one
// list has no LENGTH scalar, because the count of its slots gives the length of
// its list.  Three compares.
[[nodiscard]] inline bool gives_tail(ScalarArgs<true> const& scalars, TensorOverflow const& tensors) noexcept {
    return overflows_slots(scalars, tensors) || scalars.lists.count >= 2
        || (tensors.results() | scalars.hidden_tensors) != 0;
}

// Appends the lengths of the lists of an op with two or more lists to its
// tail: the length of list i at the position i, or the saturated mark when
// a list is past kMaxTailLists or kMaxTailLength, or when the lengths do not
// fit the tail (crucible/ScalarTail.h).  The value scalars take at most
// kTailValueCapacity slots, so the mark always fits.  O(lists).
inline void append_list_lengths(crucible::ScalarTail& tail, ListShape const& lists) noexcept {
    if (lists.count < 2) return;
    const bool has_room = lists.holds_each_length() && tail.size() + lists.count <= crucible::kTailListCapacity;
    if (!has_room) {
        const bool is_marked = tail.try_append_slot(
            crucible::ScalarTailSlot{.position = crucible::kSaturatedLengths, .role = crucible::TailRole::LENGTH});
        CRUCIBLE_FATAL_INVARIANT(is_marked);
        return;
    }
    for (const ::fixy::Index<crucible::kMaxTailLists> list : ::fixy::IndexRange<crucible::kMaxTailLists>{}) {
        if (list.raw() >= lists.held) break;
        const bool is_appended = tail.try_append_slot(
            crucible::ScalarTailSlot{.value = int64_t{lists.lengths.at(list)},
                                     .position = ::fixy::narrow<uint8_t>(list.raw()).expect("a list below 8"),
                                     .role = crucible::TailRole::LENGTH});
        CRUCIBLE_FATAL_INVARIANT(is_appended);
    }
}

// Appends the count of the tensors with no record to the tail of an op that has
// such a tensor: the tensors with no free seat, and each argument that can hold
// one.  The scalars before it take at most kTailListCapacity slots, so it
// always fits.
inline void append_left_out(crucible::ScalarTail& tail, ScalarArgs<true> const& scalars,
                            TensorOverflow const& tensors) noexcept {
    const uint32_t left_out = ::fixy::saturating_add(tensors.left_out(), scalars.hidden_tensors);
    if (left_out == 0) return;
    const bool is_appended = tail.try_append_slot(
        crucible::ScalarTailSlot{.value = int64_t{left_out}, .role = crucible::TailRole::LEFT_OUT});
    CRUCIBLE_FATAL_INVARIANT(is_appended);
}

// The tail of an operation that gives one (gives_tail): the value scalars
// past the inline slots of an entry that overflows, then the lengths of its
// lists, then the count of its tensors with no record.  An entry with no
// overflow keeps each of its scalars inline, and a scalar of its tail is then
// also in its last slot, so its tail holds no value scalar.  O(lists).
CRUCIBLE_INLINE void write_scalar_tail(crucible::ScalarTail& tail, ScalarArgs<true> const& scalars,
                                       TensorOverflow const& tensors) noexcept {
    // Two assignments and no conditional expression, which copies over a temporary.
    if (overflows_slots(scalars, tensors))
        tail = scalars.tail;
    else
        tail = crucible::ScalarTail{};
    append_list_lengths(tail, scalars.lists);
    append_left_out(tail, scalars, tensors);
}
[[nodiscard]] inline crucible::ScalarTail tail_of_scalars(ScalarArgs<true> const& scalars,
                                                          TensorOverflow const& tensors) noexcept {
    crucible::ScalarTail tail{};
    write_scalar_tail(tail, scalars, tensors);
    return tail;
}

// Gives the tail of an operation (write_scalar_tail) to the record stack of the
// Vigil, just before the dispatch of the operation, and counts each data
// scalar past the tail (OpRecordStack::note_folded_data_scalars).  The give
// writes the tail into the slot of the stack, with no copy beside it.  The caller
// gives no other op to the Vigil between this call and that dispatch, so the
// dispatch takes the tail.  Each recording path calls it only for an operation that
// gives a tail.  A convolution gives one, so the function is out of line and not
// cold.  O(lists).
CRUCIBLE_NOINLINE inline void give_scalar_tail(crucible::OpRecordStack& stack, ScalarArgs<true> const& scalars,
                                               TensorOverflow const& tensors) noexcept {
    stack.note_folded_data_scalars(scalars.folded_data);
    stack.build_live_tail(
        [&scalars, &tensors](crucible::ScalarTail& tail) noexcept { write_scalar_tail(tail, scalars, tensors); });
}

// =====================================================================
// The guard word of an operation
//
// The replay compares two words of each live op with the op of the region:
// the schema hash and this word (ReplayEngine::advance).  The alignment, the
// search for an alternate region and the iteration detector compare the same
// pair.  So the word holds each field that the content hash of a region folds
// for the op and that the op shows before it runs, apart from the wiring:
//
//   - The depth of the op, the count of its inputs, the count of its scalars,
//     the tag of each stored scalar and the data slots
//   - For each input, the word of the content hash (pack_tensor_word: the
//     extents, the strides, the element type, the device, the rank, the
//     layout, the negative and conjugate bits and the storage offset)
//   - The value of each structural slot, with the overflow digest of an op
//     that has more scalars or more inputs than the slots.  A data slot
//     folds zero, and its role bit tells it from a structural zero.
//   - The length of each list argument (ListShape), for an op with a
//     list.  The slots flatten each list, so
//     the lengths tell two splits of the same slots apart.
//
// A changed stride, element type, storage offset, structural scalar or tag
// thus gives a different word, and the replay diverges.  The word reads no
// data address, no version counter and no autograd field, because these
// change at each iteration or in each process.  A view at another offset of
// one storage reads other elements, so a loop whose view moves at each
// iteration gets no period.
//
// A data scalar is an input of the region, as an external tensor is (the
// role of crucible/Types.h).  A loop whose step size or learning rate changes
// at each iteration thus keeps one word for each op, the detector finds its
// period, and the replay binds the new value at each iteration.  An op with
// no data slot gives the word of a fold that reads no role.
//
// The three recording paths call this function after they write the scalar
// slots of the entry, so their words agree.  O(inputs + kInlineScalars).
// =====================================================================

// The seed of the guard word: "guardwrd" in ASCII.
inline constexpr uint64_t kGuardSeed = 0x6775617264777264ULL;

namespace side {

// The fields of the header of the guard word (GuardHeader).
struct GuardInputCountField final {};
struct GuardScalarCountField final {};
struct GuardTagsField final {};
struct GuardDataSlotsField final {};
struct GuardEntryMarksField final {};
struct GuardDepthField final {};

}  // namespace side

// The bits of the tags, of the data slots, of the marks and of the depth in
// the header of the guard word.
inline constexpr uint32_t kGuardTagBits = crucible::kScalarTypeBits * crucible::kScalarSlots;
inline constexpr uint32_t kGuardDataBits = crucible::kScalarSlots;
inline constexpr uint32_t kGuardMarkBits = 2;
inline constexpr uint32_t kGuardDepthBits = 32 - kGuardTagBits - kGuardDataBits - kGuardMarkBits;

// The largest depth that the header holds.  A deeper op folds this depth.
// Each level of a nest is a call of the dispatcher on the stack of one
// thread, so no nest gets near it.
inline constexpr uint16_t kGuardDepthMax = (uint16_t{1} << kGuardDepthBits) - 1;

// The header of the guard word: the input count in bits 0 to 15, the scalar
// count in bits 16 to 31, the tags of the stored slots in bits 32 to 41, the
// data slots in bits 42 to 46, the marks of the front end in bits 47 and 48
// (EntryMarks of crucible/Types.h: bit 47 for the entry of a forward, bit 48
// for the first op after the step of an optimizer), and the depth in bits 49
// to 63.  The tags and the data slots have the layout of the word of
// ScalarSlotKinds.  No reader takes the header back out of the word: the
// replay, the alignment, the detector, the region store and the Cipher
// compare the whole word.
using GuardHeader = ::fixy::PackedWord<
    uint64_t, ::fixy::BitField<side::GuardInputCountField, 16>, ::fixy::BitField<side::GuardScalarCountField, 16>,
    ::fixy::BitField<side::GuardTagsField, kGuardTagBits>, ::fixy::BitField<side::GuardDataSlotsField, kGuardDataBits>,
    ::fixy::BitField<side::GuardEntryMarksField, kGuardMarkBits>,
    ::fixy::BitField<side::GuardDepthField, kGuardDepthBits>>;

// The header of the guard word of an op.  The depth saturates at
// kGuardDepthMax, so a deeper op keeps its marks.
//
// The slots past the count hold zero, and their tags and data bits are zero.
// The masks keep each bit of a slot past the count out of the word all the
// same.  Each mask has the width of the stored slots, which is known only at
// run time, so the masks stay in front of the fields.  The data slots come
// from the entry and not through its DataSlots, because the entry of a C
// caller is not yet checked here.
[[nodiscard]] inline GuardHeader guard_header_of(crucible::TraceRing::Entry const& entry, crucible::OpDepth depth,
                                                 crucible::EntryMarks marks) noexcept {
    const uint32_t stored = ::fixy::min(uint32_t{entry.num_scalar_args}, uint32_t{kInlineScalars});
    const uint32_t tags =
        uint32_t{entry.packed_scalar_types()} & ((uint32_t{1} << (crucible::kScalarTypeBits * stored)) - 1);
    const uint32_t data_bits = uint32_t{entry.data_slot_bits} & ((uint32_t{1} << stored) - 1);
    // At most five slots are stored, so each mask keeps at most the width of
    // its field, and the low bits of the field are each bit of the value.
    // The clamp keeps the depth at most kGuardDepthMax, so its low bits are
    // each bit of it too.
    return GuardHeader{}
        .with_fitting<side::GuardInputCountField>(entry.num_inputs)
        .with_fitting<side::GuardScalarCountField>(entry.num_scalar_args)
        .with_low_bits<side::GuardDepthField>(::fixy::min(depth.raw(), kGuardDepthMax))
        .with_low_bits<side::GuardTagsField>(tags)
        .with_low_bits<side::GuardDataSlotsField>(data_bits)
        .with_low_bits<side::GuardEntryMarksField>(::fixy::bit_cast<uint8_t>(marks));
}

// The marks of the front end set bits 47 and 48 of the header.  The first op
// after the entry of a forward of a wrapped module, or after the step of an
// optimizer, thus has a guard word of its own, so the window of the detector
// at that op is unique, and the foreground aligns a region that starts there
// at one place.  The two marks are two bits, so under gradient accumulation
// the first op of the iteration differs from the first op of each later
// forward of the iteration.
//
// The store and a trace file hold this word.  A change of it needs a new
// GUARD_WORD_VERSION (crucible/GuardWordVersion.h), and
// test_guard_word_version is red until then.
//
// Always inline: a file with a rare caller beside the usual one, such as the one of a
// wide op, would else get one copy out of line, and each usual op would pay the call.
[[nodiscard, gnu::always_inline]] inline crucible::ShapeHash
compute_shape_hash(::fixy::View<const crucible::TensorMeta> inputs, crucible::TraceRing::Entry const& entry,
                   crucible::OpDepth depth, crucible::EntryMarks marks, ListShape const& lists) noexcept {
    const uint32_t stored = ::fixy::min(uint32_t{entry.num_scalar_args}, uint32_t{kInlineScalars});
    const uint32_t data_bits = uint32_t{entry.data_slot_bits} & ((uint32_t{1} << stored) - 1);
    const uint64_t header = guard_header_of(entry, depth, marks).bits();

    uint64_t word = ::foundation::reflect::combine_ids(kGuardSeed, header);
    for (crucible::TensorMeta const& input : inputs)
        word = ::foundation::reflect::combine_ids(
            word, crucible::pack_tensor_word(input, crucible::detail::dim_hash_scalar_det(input)));
    // A data slot folds zero, as in the content hash (ContentHashFold of
    // crucible/MerkleDag.h).  The mask of a slot is each bit for a
    // structural slot and no bit for a data slot, so the fold has no branch.
    const ::fixy::View<int64_t const> scalars =
        entry.scalar_values.view().window(0, stored).expect("the count of the stored scalars fits the slots");
    uint32_t data_left = data_bits;
    for (const int64_t scalar : scalars) {
        const uint64_t structural_mask = uint64_t{data_left & 1u} - 1;
        word = ::foundation::reflect::combine_ids(word, static_cast<uint64_t>(scalar) & structural_mask);
        data_left >>= 1;
    }
    // An op with no list folds no list word, so its guard word reads no
    // field of the lists.  The word of the lists folds one step for each
    // list, so it holds the count of the lists too.
    if (lists.count != 0) word = ::foundation::reflect::combine_ids(word, lists.word);
    return crucible::ShapeHash{word};
}

}  // namespace crucible::vessel

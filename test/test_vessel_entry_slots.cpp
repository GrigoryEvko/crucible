// The scalar slots of a trace entry and the overflow digest of the vessel.
//
// The content hash of a region folds the scalar slots, their tags and the
// input metadata of each entry.  An operation with more scalars than the
// inline slots, or more input tensors than the metadata limit, must still
// give two different entries when only a value or a tag past a limit
// differs.  An operation that fits the limits must give the entry that a path
// with no digest gives.  The integer 1 and the double 4.9e-324 have one bit
// pattern, and their tags tell them apart.  The content hash and the digest
// read the device of a tensor through device_of, so the two names of the host
// give one digest.
//
// The guard word of an entry (compute_shape_hash) must change with each field
// that changes the computation of the op: a stride, an element type, a device,
// a rank, a layout, the negative and conjugate bits, a storage offset, a
// structural scalar, a tag, a role, a count and the depth.  It must not change
// with a data address, a version counter, an autograd field or the value of a
// data scalar, which change at each iteration.  The content hash of a region
// changes with the rank, the layout, the two bits and the storage offset of a
// tensor too, and not with the value of a data scalar.

#include "../vessel/torch/entry_slots.h"

#include <crucible/MerkleDag.h>
#include <crucible/SchemaTable.h>
#include <crucible/TensorFields.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <fixy/Core.h>

#include <cstdint>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Fixture.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using crucible::ScalarRole;
using crucible::ScalarType2;
using crucible::TraceRing;
using crucible::vessel::compute_shape_hash;
using crucible::vessel::TensorOverflow;
using crucible::vessel::kInlineScalars;
using crucible::vessel::push_absent;
using crucible::vessel::ScalarArgs;
using crucible::vessel::write_scalar_slots;

constexpr ScalarRole kStructural = ScalarRole::STRUCTURAL;
constexpr ScalarRole kData = ScalarRole::DATA;

// The role of the inline slot Slot of an entry.
template <std::size_t Slot>
[[nodiscard]] ScalarRole role_of(TraceRing::Entry const& entry) {
    return entry.data_slots()
        .expect("a written entry holds only inline data slots")
        .role(crucible::ScalarSlot{::fixy::index<Slot>()});
}

// The entry of an operation whose scalars are the integers 1, 2, ... count,
// with the last scalar replaced by last of the tag last_tag and the role
// last_role.  O(count).
[[nodiscard]] TraceRing::Entry entry_of(uint32_t count, int64_t last, TensorOverflow const& inputs,
                                        ScalarType2 last_tag = ScalarType2::INT, ScalarRole last_role = kStructural) {
    ScalarArgs<true> scalars{};
    for (uint32_t index = 1; index < count; index++)
        scalars.push(static_cast<int64_t>(index), ScalarType2::INT, kStructural);
    if (count != 0) scalars.push(last, last_tag, last_role);
    TraceRing::Entry entry{};
    write_scalar_slots(entry, scalars, inputs);
    return entry;
}

[[nodiscard]] bool same_slots(TraceRing::Entry const& left, TraceRing::Entry const& right) {
    if (left.num_scalar_args != right.num_scalar_args) return false;
    if (left.packed_scalar_types() != right.packed_scalar_types()) return false;
    if (!(left.data_slots() == right.data_slots())) return false;
    return left.scalar_values == right.scalar_values;
}

// The input tensor of rank one with the given extent.
[[nodiscard]] crucible::TensorMeta vector_meta(int64_t extent) {
    const ::fixy::FixedArray<crucible::TensorDim, 1> dims{crucible::tensor_dim(extent)};
    crucible::TensorMeta meta{};
    meta.set_shape(
        crucible::contiguous_tensor_shape(crucible::TensorSizes{dims.view()}).expect("a contiguous shape of rank 1"));
    meta.dtype = crucible::ScalarType::Float;
    return meta;
}

// The overflow of an operation whose tensors all get no record: each of the
// inputs, and results results.
template <std::same_as<crucible::TensorMeta>... Metas>
[[nodiscard]] TensorOverflow overflow_of(uint32_t results, Metas const&... inputs) {
    crucible::vessel::RecordSeats<0, true> seats{};
    (seats.leave_out(crucible::RecordSide::input, inputs), ...);
    for (uint32_t result = 0; result < results; ++result)
        seats.leave_out(crucible::RecordSide::output, crucible::TensorMeta{});
    return seats.overflow();
}

// The tensor of rank 2 whose first lane is the one lane of a vector, and whose
// second lane holds zero in its extent and its stride.
[[nodiscard]] crucible::TensorMeta with_empty_rows(crucible::TensorMeta const& vector) {
    const crucible::TensorDim zero = crucible::tensor_dim(0);
    const ::fixy::FixedArray<crucible::TensorDim, 2> sizes{static_cast<crucible::TensorDim>(vector.sizes[0]), zero};
    const ::fixy::FixedArray<crucible::TensorDim, 2> strides{static_cast<crucible::TensorDim>(vector.strides[0]), zero};
    crucible::TensorMeta meta = vector;
    meta.set_shape(
        crucible::mint_tensor_shape(crucible::TensorSizes{sizes.view()}, crucible::TensorStrides{strides.view()})
            .expect("a shape of rank 2"));
    return meta;
}

void test_fitting_operation_keeps_its_scalars() {
    ScalarArgs<false> bounded{};
    for (int64_t value = 1; value <= kInlineScalars + 1; value++)
        bounded.push(value, ScalarType2::INT, kStructural);
    TraceRing::Entry plain{};
    write_scalar_slots(plain, bounded);
    CRUCIBLE_TEST_ASSERT(kTest, plain.num_scalar_args == kInlineScalars);

    TraceRing::Entry const digested = entry_of(kInlineScalars, kInlineScalars, TensorOverflow{});
    CRUCIBLE_TEST_ASSERT(kTest, same_slots(plain, digested));
    CRUCIBLE_TEST_ASSERT(kTest, digested.num_scalar_args == kInlineScalars);
    CRUCIBLE_TEST_ASSERT(kTest, digested.scalar_values.at(::fixy::index<kInlineScalars - 1>()) == kInlineScalars);
}

void test_scalar_past_the_slots_reaches_the_digest() {
    constexpr uint32_t kStepSizes = 136;
    TraceRing::Entry const first = entry_of(kStepSizes, 7, TensorOverflow{});
    TraceRing::Entry const second = entry_of(kStepSizes, 8, TensorOverflow{});
    TraceRing::Entry const again = entry_of(kStepSizes, 7, TensorOverflow{});
    CRUCIBLE_TEST_ASSERT(kTest, first.num_scalar_args == kInlineScalars);
    CRUCIBLE_TEST_ASSERT(kTest, !same_slots(first, second));
    CRUCIBLE_TEST_ASSERT(kTest, same_slots(first, again));
    for (uint16_t slot = 0; slot + 1 < kInlineScalars; slot++)
        CRUCIBLE_TEST_ASSERT(
            kTest, *first.scalar_values.get(slot).expect("a test reads an element at or past the count of its array")
                       == static_cast<int64_t>(slot) + 1);
}

void test_scalar_count_reaches_the_digest() {
    TraceRing::Entry const shorter = entry_of(6, 6, TensorOverflow{});
    TraceRing::Entry const longer = entry_of(7, 6, TensorOverflow{});
    CRUCIBLE_TEST_ASSERT(kTest, !same_slots(shorter, longer));
}

// The integer 1 and the smallest positive double have one bit pattern.  The
// slot keeps the bits, and the tag tells the two apart, inline and past the
// slots.  The tag of slot 4 goes into op_flags, and the other fields of
// op_flags stay.
void test_tag_tells_an_integer_from_a_double() {
    constexpr int64_t kOneBits = 1;
    constexpr crucible::OpFlags kOtherFlags = crucible::OpFlags{}.with_grad_enabled().with_mutable();
    TraceRing::Entry integer{};
    integer.op_flags = kOtherFlags;
    TraceRing::Entry floating{};
    floating.op_flags = kOtherFlags;
    ScalarArgs<false> integer_scalars{};
    ScalarArgs<false> floating_scalars{};
    for (uint16_t slot = 0; slot < kInlineScalars; slot++) {
        integer_scalars.push(kOneBits, ScalarType2::INT, kStructural);
        floating_scalars.push(kOneBits, slot + 1 == kInlineScalars ? ScalarType2::FLOAT : ScalarType2::INT,
                              kStructural);
    }
    write_scalar_slots(integer, integer_scalars);
    write_scalar_slots(floating, floating_scalars);
    CRUCIBLE_TEST_ASSERT(kTest, integer.scalar_values == floating.scalar_values);
    CRUCIBLE_TEST_ASSERT(kTest, !same_slots(integer, floating) && "the tag of slot 4 tells the two entries apart");
    CRUCIBLE_TEST_ASSERT(kTest, floating.get_scalar_type(kInlineScalars - 1) == ScalarType2::FLOAT);
    CRUCIBLE_TEST_ASSERT(kTest, integer.get_scalar_type(kInlineScalars - 1) == ScalarType2::INT);
    CRUCIBLE_TEST_ASSERT(kTest, floating.op_flags == kOtherFlags.with_fifth_tag(ScalarType2::FLOAT));

    constexpr uint32_t kStepSizes = 40;
    TraceRing::Entry const past_integer = entry_of(kStepSizes, kOneBits, TensorOverflow{}, ScalarType2::INT);
    TraceRing::Entry const past_floating = entry_of(kStepSizes, kOneBits, TensorOverflow{}, ScalarType2::FLOAT);
    CRUCIBLE_TEST_ASSERT(kTest, !same_slots(past_integer, past_floating) && "the digest folds the tag of each scalar");
    CRUCIBLE_TEST_ASSERT(kTest, past_integer.get_scalar_type(kInlineScalars - 1) == ScalarType2::INT
                                    && "the digest slot is an integer");
}

// An argument that boxes into None takes one slot with its place and the tag
// NONE, so an absent first optional and an absent second optional give two
// entries.
void test_absent_optional_takes_a_slot() {
    ScalarArgs<false> min_only{};
    min_only.push(::fixy::bit_cast<int64_t>(1.0), ScalarType2::FLOAT, kData);
    push_absent(min_only, 2);
    ScalarArgs<false> max_only{};
    push_absent(max_only, 0);
    max_only.push(::fixy::bit_cast<int64_t>(1.0), ScalarType2::FLOAT, kData);
    TraceRing::Entry first{};
    TraceRing::Entry second{};
    write_scalar_slots(first, min_only);
    write_scalar_slots(second, max_only);
    CRUCIBLE_TEST_ASSERT(kTest, first.num_scalar_args == 2 && second.num_scalar_args == 2);
    CRUCIBLE_TEST_ASSERT(kTest, second.scalar_values.at(::fixy::index<0>()) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, second.get_scalar_type(0) == ScalarType2::NONE);
    CRUCIBLE_TEST_ASSERT(kTest, role_of<0>(second) == kStructural && "an absent optional is structural");
    CRUCIBLE_TEST_ASSERT(kTest, role_of<1>(second) == kData);
    CRUCIBLE_TEST_ASSERT(kTest, !same_slots(first, second));
}

// The slots of one argument: its value and its tag.
struct Slot {
    int64_t value = 0;
    ScalarType2 tag = ScalarType2::INT;

    [[nodiscard]] bool operator==(Slot const&) const = default;
};

// The slot that push gives to an operation with no other argument.  Each such
// slot is structural.
template <class Push>
[[nodiscard]] Slot slot_of(Push&& push) {
    ScalarArgs<false> scalars{};
    push(scalars);
    TraceRing::Entry entry{};
    write_scalar_slots(entry, scalars);
    CRUCIBLE_TEST_ASSERT(kTest, entry.num_scalar_args == 1 && role_of<0>(entry) == kStructural);
    return Slot{.value = entry.scalar_values.at(::fixy::index<0>()), .tag = entry.get_scalar_type(0)};
}

[[nodiscard]] Slot text_slot_of(::fixy::TextView text) {
    return slot_of([text](ScalarArgs<false>& scalars) { crucible::vessel::push_text(scalars, text); });
}

[[nodiscard]] Slot absent_slot_of(uint32_t position, uint32_t element) {
    return slot_of([=](ScalarArgs<false>& scalars) { push_absent(scalars, position, element); });
}

// The values of a list differ from each other.  Quadratic in the values.
template <std::size_t Count>
[[nodiscard]] bool are_distinct(::fixy::FixedArray<Slot, Count> const& slots) {
    for (std::size_t position = 0; position < Count; ++position) {
        for (std::size_t earlier = 0; earlier < position; ++earlier) {
            if (*slots.view().get(position).expect("below the count")
                == *slots.view().get(earlier).expect("below the count"))
                return false;
        }
    }
    return true;
}

// The place of an absent argument is its position and, in a list, the index of
// its element.  Element 0 of a list is another place than an argument that is
// no list.  An absent slot is never an opaque one.
void test_absent_slot_holds_the_place() {
    using crucible::vessel::kNoElement;
    const ::fixy::FixedArray<Slot, 6> places{absent_slot_of(0, kNoElement), absent_slot_of(1, kNoElement),
                                             absent_slot_of(0, 0),          absent_slot_of(0, 1),
                                             absent_slot_of(1, 0),          absent_slot_of(31, kNoElement - 1)};
    CRUCIBLE_TEST_ASSERT(kTest, are_distinct(places));
    for (Slot const& place : places) {
        CRUCIBLE_TEST_ASSERT(kTest, place.tag == ScalarType2::NONE);
        CRUCIBLE_TEST_ASSERT(kTest, !crucible::vessel::is_opaque_slot(place.value));
    }
}

// A text of at most seven bytes is its own slot, with its length, so a text
// with a zero byte at its end is another one.  A longer text gives an opaque
// slot over each of its bytes.
void test_text_slot_holds_the_text() {
    const ::fixy::FixedArray<Slot, 8> texts{
        text_slot_of(::fixy::TextView{""}),          text_slot_of(::fixy::TextView{"none"}),
        text_slot_of(::fixy::TextView{"tanh"}),      text_slot_of(::fixy::TextView{"sevenab"}),
        text_slot_of(::fixy::TextView{"eightabc"}),  text_slot_of(::fixy::TextView{"eightabd"}),
        text_slot_of(::fixy::TextView{"eightabcd"}), text_slot_of(::fixy::TextView{"enon"})};
    CRUCIBLE_TEST_ASSERT(kTest, are_distinct(texts));
    CRUCIBLE_TEST_ASSERT(kTest, text_slot_of(::fixy::TextView{"none"})
                                    == (Slot{.value = 0x04000000656e6f6e, .tag = ScalarType2::INT}));
    CRUCIBLE_TEST_ASSERT(kTest, text_slot_of(::fixy::TextView{"sevenab"}).tag == ScalarType2::INT);
    const Slot longer = text_slot_of(::fixy::TextView{"eightabc"});
    CRUCIBLE_TEST_ASSERT(kTest, longer.tag == ScalarType2::NONE && crucible::vessel::is_opaque_slot(longer.value));
}

// A device is its type and its index, and a device with no index is another
// one than the device of index 0.
void test_device_slot_holds_the_type_and_the_index() {
    using crucible::vessel::device_slot;
    CRUCIBLE_TEST_ASSERT(kTest, device_slot(0, -1) == 0xff);
    CRUCIBLE_TEST_ASSERT(kTest, device_slot(0, 0) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, device_slot(1, 0) == 0x100 && device_slot(1, 1) == 0x101);
    CRUCIBLE_TEST_ASSERT(kTest, device_slot(14, -1) == 0xeff);
}

// An opaque slot tells the kind of the argument and each word that a path can
// read of it.
void test_opaque_slot_folds_the_kind_and_the_words() {
    using crucible::vessel::OpaqueKind;
    const auto pair_slot = [](OpaqueKind kind, uint64_t first, uint64_t second) {
        return slot_of(
            [=](ScalarArgs<false>& scalars) { crucible::vessel::push_opaque_pair(scalars, kind, first, second); });
    };
    const auto kind_slot = [](OpaqueKind kind) {
        return slot_of([=](ScalarArgs<false>& scalars) {
            crucible::vessel::push_opaque(scalars, crucible::vessel::opaque_seed(kind));
        });
    };
    const ::fixy::FixedArray<Slot, 7> values{pair_slot(OpaqueKind::complex_number, 1, 2),
                                             pair_slot(OpaqueKind::complex_number, 2, 1),
                                             pair_slot(OpaqueKind::complex_number, 1, uint64_t{1} << 63),
                                             pair_slot(OpaqueKind::unsigned_number, 1, 2),
                                             kind_slot(OpaqueKind::generator),
                                             kind_slot(OpaqueKind::storage),
                                             kind_slot(OpaqueKind::stream)};
    CRUCIBLE_TEST_ASSERT(kTest, are_distinct(values));
    for (Slot const& slot : values)
        CRUCIBLE_TEST_ASSERT(kTest, slot.tag == ScalarType2::NONE && crucible::vessel::is_opaque_slot(slot.value));
}

// A number gives the slot of its boxed value.  The largest int64_t is the last
// unsigned integer with a slot of its own.  A number that no slot holds gives an
// opaque slot.
void test_number_gives_the_slot_of_its_boxed_value() {
    using crucible::vessel::kMaxSignedInteger;
    using crucible::vessel::Number;
    using crucible::vessel::NumberKind;
    const auto number_slot = [](NumberKind kind, uint64_t first, uint64_t second) {
        return slot_of([=](ScalarArgs<false>& scalars) {
            crucible::vessel::push_number(scalars, Number{.kind = kind, .first = first, .second = second},
                                          crucible::ScalarRole::STRUCTURAL);
        });
    };
    CRUCIBLE_TEST_ASSERT(kTest, number_slot(NumberKind::floating, ::fixy::bit_cast<uint64_t>(2.5), 0)
                                    == (Slot{.value = ::fixy::bit_cast<int64_t>(2.5), .tag = ScalarType2::FLOAT}));
    CRUCIBLE_TEST_ASSERT(kTest, number_slot(NumberKind::boolean, 1, 0) == (Slot{.value = 1, .tag = ScalarType2::BOOL}));
    CRUCIBLE_TEST_ASSERT(kTest, number_slot(NumberKind::integer, ::fixy::bit_cast<uint64_t>(int64_t{-3}), 0)
                                    == (Slot{.value = -3, .tag = ScalarType2::INT}));
    CRUCIBLE_TEST_ASSERT(kTest, number_slot(NumberKind::unsigned_integer, kMaxSignedInteger, 0)
                                    == (Slot{.value = INT64_MAX, .tag = ScalarType2::INT}));

    const ::fixy::FixedArray<Slot, 3> opaque{number_slot(NumberKind::unsigned_integer, kMaxSignedInteger + 1, 0),
                                             number_slot(NumberKind::complex, 1, 2),
                                             number_slot(NumberKind::symbolic, 0, 0)};
    CRUCIBLE_TEST_ASSERT(kTest, are_distinct(opaque));
    for (Slot const& slot : opaque)
        CRUCIBLE_TEST_ASSERT(kTest, slot.tag == ScalarType2::NONE && crucible::vessel::is_opaque_slot(slot.value));
}

// The record of a result that is a number has the element type of its kind, and
// a symbolic number gives no record.
void test_result_type_follows_the_kind_of_the_number() {
    using crucible::vessel::NumberKind;
    const auto gives = [](NumberKind kind, crucible::ScalarType expected) {
        return crucible::vessel::result_type_of(kind).match(
            [expected](crucible::ScalarType dtype) { return dtype == expected; }, [] { return false; });
    };
    CRUCIBLE_TEST_ASSERT(kTest, gives(NumberKind::floating, crucible::ScalarType::Double));
    CRUCIBLE_TEST_ASSERT(kTest, gives(NumberKind::boolean, crucible::ScalarType::Bool));
    CRUCIBLE_TEST_ASSERT(kTest, gives(NumberKind::integer, crucible::ScalarType::Long));
    CRUCIBLE_TEST_ASSERT(kTest, gives(NumberKind::unsigned_integer, crucible::ScalarType::Long));
    CRUCIBLE_TEST_ASSERT(kTest, gives(NumberKind::complex, crucible::ScalarType::ComplexDouble));
    CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::result_type_of(NumberKind::symbolic).is_none());
}

// The walk of a list gives each element with its index, and folds the count of
// the elements as the length of one list.
void test_list_walk_folds_the_count_of_its_elements() {
    ScalarArgs<true> walked{};
    int64_t seen = 0;
    crucible::vessel::push_list(walked, ::fixy::FixedArray<int64_t, 3>{7, 8, 9},
                                [&seen](int64_t element, uint32_t index) {
                                    CRUCIBLE_TEST_ASSERT(kTest, element == 7 + seen && int64_t{index} == seen);
                                    ++seen;
                                });
    ScalarArgs<true> expected{};
    expected.lists.fold(3);
    CRUCIBLE_TEST_ASSERT(kTest, seen == 3 && walked.lists.count == 1 && walked.lists.word == expected.lists.word);
}

void test_input_past_the_limit_reaches_the_digest() {
    TensorOverflow const narrow = overflow_of(0, vector_meta(3));
    TensorOverflow const wide = overflow_of(0, vector_meta(5));

    TraceRing::Entry const first = entry_of(2, 2, narrow);
    TraceRing::Entry const second = entry_of(2, 2, wide);
    CRUCIBLE_TEST_ASSERT(kTest, first.num_scalar_args == 3);
    CRUCIBLE_TEST_ASSERT(kTest, first.scalar_values.at(::fixy::index<0>()) == 1
                                    && first.scalar_values.at(::fixy::index<1>()) == 2);
    CRUCIBLE_TEST_ASSERT(kTest, !same_slots(first, second));

    TraceRing::Entry const no_scalars = entry_of(0, 0, narrow);
    CRUCIBLE_TEST_ASSERT(kTest, no_scalars.num_scalar_args == 1);
}

// The input tensor of rank one with extent 4 on the device of the type and
// the index.
[[nodiscard]] crucible::TensorMeta meta_on(crucible::DeviceType type, int8_t index) {
    crucible::TensorMeta meta = vector_meta(4);
    meta.device_type = type;
    meta.device_idx = index;
    return meta;
}

// The content hash of a region of one op whose one input is meta.
[[nodiscard]] crucible::ContentHash content_hash_of(crucible::TensorMeta const& meta) {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<crucible::DagArena> arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{4096});
    // One frame on the arena builds the op and its arrays.
    return ::foundation::core::with_arena_frame(arena, [alloc = test.alloc, &meta](auto& frame) noexcept {
        auto ops_run = crucible::make_op_run(alloc, frame, 1);
        const auto op = crucible::hold_op(ops_run, 0);
        op->schema_hash = crucible::SchemaHash{42};
        crucible::TraceEntry::set_inputs(frame, op, ::fixy::check::run_of(kTest, alloc, frame, meta),
                                         ::fixy::check::run_of(kTest, alloc, frame, crucible::StorageSource{}),
                                         ::fixy::check::run_of(kTest, alloc, frame, crucible::SlotId{}));
        return crucible::compute_content_hash(ops_run.view());
    });
}

// The content hash of a region of one op with the one scalar of the bits and
// the word of the tags and the data slots of the scalars.
[[nodiscard]] crucible::ContentHash content_hash_of_scalar(uint16_t scalar_kinds, int64_t bits = 1) {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<crucible::DagArena> arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{4096});
    const crucible::ScalarSlotKinds kinds =
        crucible::ScalarSlotKinds::from_bits(scalar_kinds).expect("the test gives a word of the kinds");
    // One frame on the arena builds the op and its scalars.
    return ::foundation::core::with_arena_frame(arena, [alloc = test.alloc, bits, kinds](auto& frame) noexcept {
        auto ops_run = crucible::make_op_run(alloc, frame, 1);
        const auto op = crucible::hold_op(ops_run, 0);
        op->schema_hash = crucible::SchemaHash{42};
        crucible::TraceEntry::set_scalar_args(frame, op, ::fixy::check::run_of(kTest, alloc, frame, bits));
        op->scalar_kinds = kinds;
        return crucible::compute_content_hash(ops_run.view());
    });
}

// alpha=1 and alpha=4.9e-324 have one bit pattern, and their regions hash
// apart.  A tag bit of a slot past the count moves no hash.
void test_content_hash_folds_the_tags() {
    const auto integer = static_cast<uint16_t>(ScalarType2::INT);
    const auto floating = static_cast<uint16_t>(ScalarType2::FLOAT);
    CRUCIBLE_FATAL_INVARIANT(!(content_hash_of_scalar(integer) == content_hash_of_scalar(floating)));
    const auto past_the_count = static_cast<uint16_t>(static_cast<uint16_t>(ScalarType2::NONE) << 2);
    CRUCIBLE_FATAL_INVARIANT(content_hash_of_scalar(integer) == content_hash_of_scalar(integer | past_the_count));
}

// The word of the one slot of an op: the tag, and the bit of the data slot.
[[nodiscard]] uint16_t kinds_of_slot(ScalarType2 tag, ScalarRole role) {
    return crucible::ScalarSlotKinds::of(static_cast<uint16_t>(tag),
                                         crucible::DataSlots{}.with(crucible::ScalarSlot{::fixy::index<0>()}, role))
        .bits();
}

// The content hash of a region reads the tag and the role of a data slot but
// not its value, so a loop whose step size changes keeps one region.  The value
// of a structural slot moves the hash.  The old hash folded each value, so the
// first check gave two hashes.
void test_content_hash_reads_no_data_value() {
    const uint16_t data = kinds_of_slot(ScalarType2::FLOAT, kData);
    const uint16_t structural = kinds_of_slot(ScalarType2::FLOAT, kStructural);
    const int64_t first_lr = ::fixy::bit_cast<int64_t>(1e-3);
    const int64_t second_lr = ::fixy::bit_cast<int64_t>(2e-3);
    CRUCIBLE_FATAL_INVARIANT(content_hash_of_scalar(data, first_lr) == content_hash_of_scalar(data, second_lr)
                             && "the value of a data slot moves no content hash");
    CRUCIBLE_FATAL_INVARIANT(
        !(content_hash_of_scalar(structural, first_lr) == content_hash_of_scalar(structural, second_lr))
        && "the value of a structural slot moves the content hash");
    CRUCIBLE_FATAL_INVARIANT(!(content_hash_of_scalar(data, first_lr) == content_hash_of_scalar(structural, first_lr))
                             && "the role moves the content hash");
    CRUCIBLE_FATAL_INVARIANT(!(content_hash_of_scalar(data, first_lr)
                               == content_hash_of_scalar(kinds_of_slot(ScalarType2::INT, kData), first_lr))
                             && "the tag of a data slot moves the content hash");
    // A structural zero and a data slot fold one value, and the role tells
    // them apart.
    CRUCIBLE_FATAL_INVARIANT(!(content_hash_of_scalar(data, 0) == content_hash_of_scalar(structural, 0)));
}

// The overflow digest of the vessel after the fold of meta.
[[nodiscard]] uint64_t overflow_digest_of(crucible::TensorMeta const& meta) { return overflow_of(0, meta).digest(); }

// The fields of a C record of a tensor of rank one on the device.
[[nodiscard]] crucible::UncheckedTensorMeta fields_on(crucible::DeviceType type, int8_t index) {
    crucible::UncheckedTensorMeta fields{};
    fields.ndim = 1;
    fields.sizes.set(::fixy::index<0>(), 4);
    fields.strides.set(::fixy::index<0>(), 1);
    fields.dtype = static_cast<int8_t>(crucible::ScalarType::Float);
    fields.device_type = static_cast<int8_t>(type);
    fields.device_idx = index;
    return fields;
}

// The host has one device, and PyTorch names it with the index -1 or 0.  The
// equality of a device, the content hash of a region and the overflow digest
// of the vessel give one answer for the two names.  A device of a different
// type keeps its index, so two such devices stay two devices.
template <class Arena>
void check_host_index_is_one_device(Arena& arena) {
    auto test = ::foundation::effects::testing::test();
    crucible::TensorMeta const host = meta_on(crucible::DeviceType::CPU, -1);
    crucible::TensorMeta const host_zero = meta_on(crucible::DeviceType::CPU, 0);
    crucible::TensorMeta const cuda_zero = meta_on(crucible::DeviceType::CUDA, 0);
    crucible::TensorMeta const cuda_one = meta_on(crucible::DeviceType::CUDA, 1);

    CRUCIBLE_FATAL_INVARIANT(crucible::device_of(host) == crucible::device_of(host_zero));
    CRUCIBLE_FATAL_INVARIANT(crucible::device_of(host_zero) == crucible::kHostDevice);
    CRUCIBLE_FATAL_INVARIANT(!(crucible::device_of(cuda_zero) == crucible::device_of(cuda_one)));
    CRUCIBLE_FATAL_INVARIANT(crucible::device_of(cuda_zero).index() == 0);

    // Two data addresses of one run on the two names of the host are equal.
    auto bytes_run = arena.array(test.alloc, 8, uint8_t{0});
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<uint8_t> const bytes = bytes_run.view();
    ::fixy::RunAddress const address = ::fixy::mint_run_address(bytes, 0).expect("the run holds a byte");
    crucible::TensorData const on_host(address, crucible::device_of(host));
    crucible::TensorData const on_host_zero(address, crucible::device_of(host_zero));
    crucible::TensorData const on_cuda_zero(address, crucible::device_of(cuda_zero));
    crucible::TensorData const on_cuda_one(address, crucible::device_of(cuda_one));
    CRUCIBLE_FATAL_INVARIANT(on_host == on_host_zero);
    CRUCIBLE_FATAL_INVARIANT(!(on_cuda_zero == on_cuda_one));

    CRUCIBLE_FATAL_INVARIANT(content_hash_of(host) == content_hash_of(host_zero));
    CRUCIBLE_FATAL_INVARIANT(!(content_hash_of(host) == content_hash_of(cuda_zero)));
    CRUCIBLE_FATAL_INVARIANT(!(content_hash_of(cuda_zero) == content_hash_of(cuda_one)));

    CRUCIBLE_FATAL_INVARIANT(overflow_digest_of(host) == overflow_digest_of(host_zero));
    CRUCIBLE_FATAL_INVARIANT(overflow_digest_of(host) != overflow_digest_of(cuda_zero));
    CRUCIBLE_FATAL_INVARIANT(overflow_digest_of(cuda_zero) != overflow_digest_of(cuda_one));

    // The decode door of a C record stores -1 for each index of the host, and
    // it keeps the index of a different device.
    crucible::TensorMeta const decoded_host =
        crucible::decode_tensor_meta(fields_on(crucible::DeviceType::CPU, 0),
                                     ::fixy::Option<crucible::TensorDataKey>{::fixy::none})
            .expect("the fields of a host tensor decode");
    crucible::TensorMeta const decoded_cuda =
        crucible::decode_tensor_meta(fields_on(crucible::DeviceType::CUDA, 1),
                                     ::fixy::Option<crucible::TensorDataKey>{::fixy::none})
            .expect("the fields of a CUDA tensor decode");
    CRUCIBLE_FATAL_INVARIANT(decoded_host.device_idx == -1);
    CRUCIBLE_FATAL_INVARIANT(decoded_cuda.device_idx == 1);
}

// The two names of the host, with the bytes of the data addresses in an
// arena of the scope of the test.
void test_host_index_is_one_device() {
    ::fixy::with_bump_arena(::foundation::effects::testing::test().alloc,
                            ::fixy::Quantity<::fixy::unit::Byte, size_t>{4096},
                            [](auto& arena) noexcept { check_host_index_is_one_device(arena); });
}

// A device that a caller builds from its two parts has one index for the
// host, the index that device_of gives.  A device of a different type keeps
// its index.  A copy into a device of a different type keeps the one index.
void test_built_device_has_one_host_index() {
    crucible::TensorDevice const host_zero{crucible::DeviceType::CPU, 0};
    crucible::TensorDevice const cuda_zero{crucible::DeviceType::CUDA, 0};
    CRUCIBLE_FATAL_INVARIANT(host_zero == crucible::kHostDevice);
    CRUCIBLE_FATAL_INVARIANT(host_zero == crucible::device_of(meta_on(crucible::DeviceType::CPU, 0)));
    CRUCIBLE_FATAL_INVARIANT(cuda_zero == crucible::device_of(meta_on(crucible::DeviceType::CUDA, 0)));
    CRUCIBLE_FATAL_INVARIANT(!(cuda_zero == crucible::kHostDevice));
    crucible::TensorDevice held = cuda_zero;
    held = host_zero;
    CRUCIBLE_FATAL_INVARIANT(held == crucible::kHostDevice);
}

// A matrix of 3 by 4 with the strides of its rows.
[[nodiscard]] crucible::TensorMeta matrix_meta() {
    const ::fixy::FixedArray<crucible::TensorDim, 2> dims{crucible::tensor_dim(3), crucible::tensor_dim(4)};
    crucible::TensorMeta meta{};
    meta.set_shape(
        crucible::contiguous_tensor_shape(crucible::TensorSizes{dims.view()}).expect("a contiguous shape of rank 2"));
    meta.dtype = crucible::ScalarType::Float;
    return meta;
}

// The scalars of an op whose one scalar has the bits, the tag and the role.
[[nodiscard]] ScalarArgs<false> one_scalar(int64_t bits, ScalarType2 tag, ScalarRole role = kStructural) {
    ScalarArgs<false> scalars{};
    scalars.push(bits, tag, role);
    return scalars;
}

// The guard word of an op with the inputs, the scalars, the depth and the
// marks of the front end.
[[nodiscard]] crucible::ShapeHash guard_word_of(::fixy::View<const crucible::TensorMeta> inputs,
                                                ScalarArgs<false> const& scalars, uint16_t depth = 0,
                                                crucible::EntryMarks marks = crucible::EntryMarks::none) {
    TraceRing::Entry entry{};
    entry.num_inputs = ::fixy::narrow<uint16_t>(inputs.size()).expect("a test op has few inputs");
    write_scalar_slots(entry, scalars);
    return compute_shape_hash(inputs, entry, crucible::OpDepth{depth}, marks, scalars.lists);
}

// The guard word of an op with the two inputs, the scalars, the depth and the
// marks of the front end.
[[nodiscard]] crucible::ShapeHash guard_word_of(crucible::TensorMeta const& first, crucible::TensorMeta const& second,
                                                ScalarArgs<false> const& scalars, uint16_t depth = 0,
                                                crucible::EntryMarks marks = crucible::EntryMarks::none) {
    const ::fixy::FixedArray<crucible::TensorMeta, 2> inputs{first, second};
    return guard_word_of(inputs.view(), scalars, depth, marks);
}

// The guard word of an op with no input and the scalar slots of entry.
[[nodiscard]] crucible::ShapeHash guard_word_of(TraceRing::Entry const& entry) {
    return compute_shape_hash(::fixy::View<const crucible::TensorMeta>{}, entry, crucible::OpDepth{},
                              crucible::EntryMarks::none, crucible::vessel::ListShape{});
}

// Each field that changes the computation of the op changes its guard word.
// The old word folded only the rank and the extents, so each check below of a
// stride, an element type, a device, a layout, a bit, a scalar, a tag or the
// depth gave one word for two different computations.
void test_guard_word_reads_each_field_of_the_computation() {
    const crucible::TensorMeta vector = vector_meta(4);
    const crucible::TensorMeta matrix = matrix_meta();
    const ScalarArgs<false> alpha_one = one_scalar(1, ScalarType2::INT);
    const crucible::ShapeHash base = guard_word_of(vector, matrix, alpha_one);
    CRUCIBLE_FATAL_INVARIANT(base == guard_word_of(vector, matrix, alpha_one));

    // The transposed matrix of 4 by 3 has the extents of no other input here,
    // so the strides are the only difference of this matrix of 3 by 4.
    const ::fixy::FixedArray<crucible::TensorDim, 2> column_sizes{crucible::tensor_dim(3), crucible::tensor_dim(4)};
    const ::fixy::FixedArray<crucible::TensorDim, 2> column_strides{crucible::tensor_dim(1), crucible::tensor_dim(3)};
    crucible::TensorMeta columns = matrix;
    columns.set_shape(crucible::mint_tensor_shape(crucible::TensorSizes{column_sizes.view()},
                                                  crucible::TensorStrides{column_strides.view()})
                          .expect("a shape of rank 2"));
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, columns, alpha_one) == base) && "a stride moves the word");

    crucible::TensorMeta doubles = matrix;
    doubles.dtype = crucible::ScalarType::Double;
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, doubles, alpha_one) == base) && "an element type moves the word");

    crucible::TensorMeta on_cuda = matrix;
    on_cuda.device_type = crucible::DeviceType::CUDA;
    on_cuda.device_idx = 0;
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, on_cuda, alpha_one) == base) && "a device moves the word");

    crucible::TensorMeta sparse = matrix;
    sparse.layout = crucible::Layout::Sparse;
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, sparse, alpha_one) == base) && "a layout moves the word");

    crucible::TensorMeta conjugate = matrix;
    conjugate.set_flags(crucible::meta_flags::IS_CONJ);
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, conjugate, alpha_one) == base) && "the conjugate bit moves it");

    crucible::TensorMeta negative = matrix;
    negative.set_flags(crucible::meta_flags::IS_NEG);
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, negative, alpha_one) == base) && "the negative bit moves it");

    // A lane of extent zero and stride zero adds nothing to the XOR fold of
    // the content hash, so only the rank tells [4, 0] from [4].
    const crucible::TensorMeta empty_rows = with_empty_rows(vector);
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(empty_rows, matrix, alpha_one) == base) && "the rank moves the word");

    // A view at another offset of one storage reads other elements.
    crucible::TensorMeta shifted = matrix;
    shifted.storage_offset = 4;
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, shifted, alpha_one) == base) && "the storage offset moves it");

    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(matrix, vector, alpha_one) == base) && "the order of the inputs moves it");
    const ::fixy::FixedArray<crucible::TensorMeta, 1> only_vector{vector};
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(only_vector.view(), alpha_one) == base) && "the input count moves it");

    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, matrix, one_scalar(2, ScalarType2::INT)) == base)
                             && "a structural scalar moves the word");
    // alpha=1 and alpha=4.9e-324 have one bit pattern, and the tag tells them
    // apart.
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, matrix, one_scalar(1, ScalarType2::FLOAT)) == base)
                             && "the tag moves the word");
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, matrix, alpha_one, 1) == base) && "the depth moves the word");
    // The first op after a mark has a word of its own, at each depth, so a
    // window of the detector at it is unique.  The two marks give two words,
    // so the first op of an iteration differs from the first op of a later
    // forward of the same iteration.
    const crucible::ShapeHash forward = guard_word_of(vector, matrix, alpha_one, 0, crucible::EntryMarks::forward);
    const crucible::ShapeHash iteration = guard_word_of(vector, matrix, alpha_one, 0, crucible::EntryMarks::iteration);
    const crucible::ShapeHash both =
        guard_word_of(vector, matrix, alpha_one, 0, crucible::EntryMarks::forward_and_iteration);
    CRUCIBLE_FATAL_INVARIANT(!(forward == base) && "the mark of the entry of a forward moves the word");
    CRUCIBLE_FATAL_INVARIANT(!(iteration == base) && !(iteration == forward) && "the step mark moves the word");
    CRUCIBLE_FATAL_INVARIANT(!(both == forward) && !(both == iteration) && "two marks give a word of their own");
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, matrix, alpha_one, 1, crucible::EntryMarks::forward)
                               == guard_word_of(vector, matrix, alpha_one, 1))
                             && "the mark moves the word of a nested op");

    // An absent optional is the value zero with the tag NONE, and the integer
    // zero has the tag INT.  An op with no scalar has one slot less.
    const crucible::ShapeHash absent = guard_word_of(vector, matrix, one_scalar(0, ScalarType2::NONE));
    const crucible::ShapeHash zero = guard_word_of(vector, matrix, one_scalar(0, ScalarType2::INT));
    const crucible::ShapeHash none = guard_word_of(vector, matrix, ScalarArgs<false>{});
    CRUCIBLE_FATAL_INVARIANT(!(absent == zero) && !(absent == none) && !(zero == none));
}

// A scalar or an input past the slots reaches the guard word through the
// overflow digest of the last slot.
void test_guard_word_reads_the_overflow_digest() {
    constexpr uint32_t kStepSizes = 136;
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(entry_of(kStepSizes, 7, TensorOverflow{}))
                               == guard_word_of(entry_of(kStepSizes, 8, TensorOverflow{}))));
    TensorOverflow const narrow = overflow_of(0, vector_meta(3));
    TensorOverflow const wide = overflow_of(0, vector_meta(5));
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(entry_of(2, 2, narrow)) == guard_word_of(entry_of(2, 2, wide))));
}

// The guard word of an op of two integer lists with the slots 2, 3, 3, 1,
// split at split: the first list holds the first split slots.
[[nodiscard]] crucible::ShapeHash split_lists_word(uint64_t split) {
    ScalarArgs<true> scalars{};
    const ::fixy::FixedArray<int64_t, 4> slots{2, 3, 3, 1};
    for (const int64_t value : slots.view())
        scalars.push(value, crucible::ScalarType2::INT, crucible::ScalarRole::STRUCTURAL);
    scalars.lists.fold(split);
    scalars.lists.fold(4 - split);
    TraceRing::Entry entry{};
    write_scalar_slots(entry, scalars, TensorOverflow{});
    return compute_shape_hash(::fixy::View<const crucible::TensorMeta>{}, entry, crucible::OpDepth{},
                              crucible::EntryMarks::none, scalars.lists);
}

// The slots flatten each list with no length, so two splits of one set of
// slots give one entry.  The guard word folds the length of each list, so the
// two splits give two words.  An op with no list folds no list word, and an
// empty list is a list: its length folds.
void test_guard_word_reads_the_list_lengths() {
    CRUCIBLE_FATAL_INVARIANT(split_lists_word(2) == split_lists_word(2));
    CRUCIBLE_FATAL_INVARIANT(!(split_lists_word(2) == split_lists_word(1)));
    CRUCIBLE_FATAL_INVARIANT(!(split_lists_word(2) == split_lists_word(3)));
    CRUCIBLE_FATAL_INVARIANT(!(split_lists_word(0) == split_lists_word(4)));

    const TraceRing::Entry entry{};
    const auto word_of = [&entry](crucible::vessel::ListShape const& lists) {
        return compute_shape_hash(::fixy::View<const crucible::TensorMeta>{}, entry, crucible::OpDepth{},
                                  crucible::EntryMarks::none, lists);
    };
    crucible::vessel::ListShape one_empty{};
    one_empty.fold(0);
    crucible::vessel::ListShape two_empty = one_empty;
    two_empty.fold(0);
    CRUCIBLE_FATAL_INVARIANT(word_of(crucible::vessel::ListShape{}) == guard_word_of(entry));
    CRUCIBLE_FATAL_INVARIANT(!(word_of(one_empty) == guard_word_of(entry)));
    CRUCIBLE_FATAL_INVARIANT(!(word_of(one_empty) == word_of(two_empty)));
    CRUCIBLE_FATAL_INVARIANT(two_empty.count == 2);
}

// The fields that change at each iteration or in each process leave the
// guard word as it is, or no region could replay twice.  The two names of the
// host give one word, and a tag bit past the count moves no word.
void test_guard_word_ignores_what_changes_at_each_iteration() {
    const crucible::TensorMeta vector = vector_meta(4);
    const crucible::TensorMeta matrix = matrix_meta();
    const ScalarArgs<false> alpha_one = one_scalar(1, ScalarType2::INT);
    const crucible::ShapeHash base = guard_word_of(vector, matrix, alpha_one);

    crucible::TensorMeta live = matrix;
    live.data_ptr = crucible::external_data_ptr(&live);
    live.version = 7;
    live.requires_grad = true;
    live.set_flags(static_cast<uint8_t>(crucible::meta_flags::IS_LEAF | crucible::meta_flags::HAS_GRAD_FN
                                        | crucible::meta_flags::IS_VIEW | crucible::meta_flags::IS_CONTIGUOUS));
    live.grad_fn_hash = crucible::grad_fn_hash(0x51DE);
    live.output_nr = 1;
    live.storage_nbytes = 4096;
    CRUCIBLE_FATAL_INVARIANT(guard_word_of(vector, live, alpha_one) == base);

    crucible::TensorMeta host_zero = matrix;
    host_zero.device_idx = 0;
    crucible::TensorMeta host_none = matrix;
    host_none.device_idx = -1;
    CRUCIBLE_FATAL_INVARIANT(guard_word_of(vector, host_zero, alpha_one)
                             == guard_word_of(vector, host_none, alpha_one));

    TraceRing::Entry tagged{};
    write_scalar_slots(tagged, alpha_one);
    TraceRing::Entry stray = tagged;
    stray.set_packed_scalar_types(
        static_cast<uint16_t>(tagged.packed_scalar_types() | (static_cast<uint16_t>(ScalarType2::NONE) << 2)));
    CRUCIBLE_FATAL_INVARIANT(guard_word_of(tagged) == guard_word_of(stray));
}

// The guard word reads the tag and the role of a data slot, but not its value.
// A loop whose alpha or step size changes at each iteration thus keeps one
// word for each op, and the detector finds its period.  The old word folded
// each value, so the first two checks gave two words.
void test_guard_word_reads_no_data_value() {
    const crucible::TensorMeta vector = vector_meta(4);
    const crucible::TensorMeta matrix = matrix_meta();
    const crucible::ShapeHash alpha_one = guard_word_of(vector, matrix, one_scalar(1, ScalarType2::INT, kData));
    CRUCIBLE_FATAL_INVARIANT(guard_word_of(vector, matrix, one_scalar(2, ScalarType2::INT, kData)) == alpha_one
                             && "the value of a data slot moves no word");
    const int64_t first_lr = ::fixy::bit_cast<int64_t>(1e-3);
    const int64_t second_lr = ::fixy::bit_cast<int64_t>(2e-3);
    CRUCIBLE_FATAL_INVARIANT(guard_word_of(vector, matrix, one_scalar(first_lr, ScalarType2::FLOAT, kData))
                             == guard_word_of(vector, matrix, one_scalar(second_lr, ScalarType2::FLOAT, kData)));
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, matrix, one_scalar(1, ScalarType2::FLOAT, kData)) == alpha_one)
                             && "the tag of a data slot moves the word");
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, matrix, one_scalar(1, ScalarType2::INT)) == alpha_one)
                             && "the role moves the word");
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(vector, matrix, one_scalar(0, ScalarType2::INT, kData))
                               == guard_word_of(vector, matrix, one_scalar(0, ScalarType2::INT)))
                             && "a data slot and a structural zero give two words");
}

// The entry of an op with count scalars: slot 0 is a data scalar of the
// value, and the others are the structural values 1 to count - 1.
// O(count).
[[nodiscard]] TraceRing::Entry entry_with_data_first(uint32_t count, int64_t value) {
    ScalarArgs<true> scalars{};
    scalars.push(value, ScalarType2::FLOAT, kData);
    for (uint32_t index = 1; index < count; index++)
        scalars.push(index, ScalarType2::FLOAT, kStructural);
    TraceRing::Entry entry{};
    write_scalar_slots(entry, scalars, TensorOverflow{});
    return entry;
}

// An op with more scalars than the slots keeps a data scalar of the first four
// slots inline, and the digest folds no value of it.  A data scalar that can go
// into the digest slot goes into the tail of the op, and the digest folds its
// tag and no value.  Only a data scalar past the tail folds its value, and it
// is structural in an entry that overflows.  The overflow digest of the old
// code folded each value, so the first check gave two words.  The digest
// before the tail folded the value of each data scalar from the fifth on, so
// the check of the tail gave two words.
void test_overflow_keeps_the_first_data_slots() {
    constexpr uint32_t kCount = 7;
    const TraceRing::Entry first = entry_with_data_first(kCount, 100);
    const TraceRing::Entry second = entry_with_data_first(kCount, 200);
    CRUCIBLE_FATAL_INVARIANT(first.num_scalar_args == kInlineScalars);
    CRUCIBLE_FATAL_INVARIANT(role_of<0>(first) == kData);
    CRUCIBLE_FATAL_INVARIANT(role_of<4>(first) == kStructural && "the digest is structural");
    CRUCIBLE_FATAL_INVARIANT(first.scalar_values.at(::fixy::index<4>()) == second.scalar_values.at(::fixy::index<4>())
                             && "the digest folds no value of the first data slots");
    CRUCIBLE_FATAL_INVARIANT(guard_word_of(first) == guard_word_of(second)
                             && "a data value of an inline slot moves no word of an op that overflows");

    // A data scalar at the last slot or past it goes into the tail.  Its value
    // moves no word, and the tail holds it at its position.
    ScalarArgs<true> late{};
    ScalarArgs<true> late_moved{};
    for (uint32_t index = 0; index < kCount; index++) {
        late.push(index, ScalarType2::FLOAT, index == 5 ? kData : kStructural);
        late_moved.push(index == 5 ? 99 : index, ScalarType2::FLOAT, index == 5 ? kData : kStructural);
    }
    TraceRing::Entry late_entry{};
    TraceRing::Entry late_moved_entry{};
    write_scalar_slots(late_entry, late, TensorOverflow{});
    write_scalar_slots(late_moved_entry, late_moved, TensorOverflow{});
    CRUCIBLE_FATAL_INVARIANT(guard_word_of(late_entry) == guard_word_of(late_moved_entry)
                             && "a data value of the tail moves no word");
    CRUCIBLE_FATAL_INVARIANT(crucible::vessel::overflows_slots(late_moved, TensorOverflow{})
                             && "an entry that overflows gives its tail");
    // The tail holds each scalar from the position 4 on: the structural
    // scalars at 4 and 6, whose values the digest folds too, and the data
    // scalar at 5.
    crucible::ScalarTail const& moved_tail = late_moved.tail;
    CRUCIBLE_FATAL_INVARIANT(moved_tail.size() == 3 && moved_tail.data_count() == 1);
    CRUCIBLE_FATAL_INVARIANT(moved_tail.slot(::fixy::index<0>()).role == crucible::TailRole::STRUCTURAL
                             && moved_tail.slot(::fixy::index<0>()).position == 4
                             && moved_tail.value(::fixy::index<0>()) == 4);
    CRUCIBLE_FATAL_INVARIANT(moved_tail.slot(::fixy::index<1>()).role == crucible::TailRole::DATA
                             && moved_tail.slot(::fixy::index<1>()).position == 5
                             && moved_tail.value(::fixy::index<1>()) == 99);
    CRUCIBLE_FATAL_INVARIANT(moved_tail.slot(::fixy::index<2>()).role == crucible::TailRole::STRUCTURAL
                             && moved_tail.slot(::fixy::index<2>()).position == 6 && moved_tail.is_well_formed());
    // A structural value of the tail still moves the word, through the
    // digest.
    ScalarArgs<true> late_structural{};
    for (uint32_t index = 0; index < kCount; index++)
        late_structural.push(index == 6 ? 77 : index, ScalarType2::FLOAT, index == 5 ? kData : kStructural);
    TraceRing::Entry late_structural_entry{};
    write_scalar_slots(late_structural_entry, late_structural, TensorOverflow{});
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(late_entry) == guard_word_of(late_structural_entry))
                             && "a structural value of the tail moves the word");
    // The tag of a data scalar of the tail moves the word.
    ScalarArgs<true> late_integer{};
    for (uint32_t index = 0; index < kCount; index++)
        late_integer.push(index, index == 5 ? ScalarType2::INT : ScalarType2::FLOAT, index == 5 ? kData : kStructural);
    TraceRing::Entry late_integer_entry{};
    write_scalar_slots(late_integer_entry, late_integer, TensorOverflow{});
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(late_entry) == guard_word_of(late_integer_entry))
                             && "the tag of a data scalar of the tail moves the word");

    // A data scalar past the fifteen value scalars of the tail folds its
    // value into the digest.  The last slot of the tail stays for the mark of
    // the lengths of the lists.
    constexpr uint32_t kPastTail = 4 + crucible::kTailValueCapacity + 1;
    ScalarArgs<true> past{};
    ScalarArgs<true> past_moved{};
    for (uint32_t index = 0; index < kPastTail; index++) {
        past.push(index, ScalarType2::FLOAT, kData);
        past_moved.push(index + 1 == kPastTail ? 99 : index, ScalarType2::FLOAT, kData);
    }
    CRUCIBLE_FATAL_INVARIANT(past.tail.size() == crucible::kTailValueCapacity && past.folded_data == 1);
    TraceRing::Entry past_entry{};
    TraceRing::Entry past_moved_entry{};
    write_scalar_slots(past_entry, past, TensorOverflow{});
    write_scalar_slots(past_moved_entry, past_moved, TensorOverflow{});
    CRUCIBLE_FATAL_INVARIANT(!(guard_word_of(past_entry) == guard_word_of(past_moved_entry))
                             && "a data value past the tail moves the word");

    // With no overflow, a data scalar of the last slot stays a data slot, and
    // the two scalar sets give one entry.
    ScalarArgs<true> fits{};
    ScalarArgs<false> bounded{};
    for (uint32_t index = 0; index < kInlineScalars; index++) {
        const ScalarRole role = index + 1 == kInlineScalars ? kData : kStructural;
        fits.push(index, ScalarType2::FLOAT, role);
        bounded.push(index, ScalarType2::FLOAT, role);
    }
    TraceRing::Entry fits_entry{};
    TraceRing::Entry bounded_entry{};
    write_scalar_slots(fits_entry, fits, TensorOverflow{});
    write_scalar_slots(bounded_entry, bounded);
    CRUCIBLE_FATAL_INVARIANT(same_slots(fits_entry, bounded_entry));
    CRUCIBLE_FATAL_INVARIANT(role_of<4>(fits_entry) == kData);
}

// The scalars of an op with data_scalars data scalars past the four inline
// slots, then a list of each length of lengths.  O(data_scalars + lists).
[[nodiscard]] ScalarArgs<true> scalars_with_lists(uint32_t data_scalars, ::fixy::View<const uint64_t> lengths) {
    ScalarArgs<true> scalars{};
    for (uint32_t index = 0; index < 4 + data_scalars; index++)
        scalars.push(index, ScalarType2::FLOAT, index < 4 ? kStructural : kData);
    for (const uint64_t length : lengths)
        scalars.lists.fold(length);
    return scalars;
}

// True when the tail is the saturated mark after data_scalars data scalars.
[[nodiscard]] bool is_marked_after(crucible::ScalarTail const& tail, uint32_t data_scalars) {
    const uint32_t last = data_scalars;
    if (tail.size() != data_scalars + 1 || tail.data_count() != data_scalars || !tail.is_well_formed()) return false;
    const crucible::ScalarTailSlot mark = tail.slot(crucible::TailIndex::check(last).expect("the mark is in the tail"));
    return mark.role == crucible::TailRole::LENGTH && mark.position == crucible::kSaturatedLengths && mark.value == 0;
}

// An op with two or more lists gives a tail with the length of each list,
// also with no overflow.  An op with one list gives none.  The tail of an op
// that overflows holds its data scalars and then the lengths.  Each of the
// three limits gives the saturated mark in place of the lengths: more than
// kMaxTailLists lists, a length past kMaxTailLength, and lengths that do not
// fit after the data scalars.  The old code gave an op with no overflow no
// tail, so no reader could split its slots.
void test_tail_holds_the_list_lengths() {
    using crucible::vessel::gives_tail;
    using crucible::vessel::tail_of_scalars;
    const ::fixy::FixedArray<uint64_t, 1> one{3};
    const ::fixy::FixedArray<uint64_t, 2> two{3, 255};
    CRUCIBLE_FATAL_INVARIANT(!gives_tail(scalars_with_lists(0, one.view()), TensorOverflow{}));

    const ScalarArgs<true> fitting = scalars_with_lists(0, two.view());
    CRUCIBLE_FATAL_INVARIANT(gives_tail(fitting, TensorOverflow{}));
    const crucible::ScalarTail lengths = tail_of_scalars(fitting, TensorOverflow{});
    CRUCIBLE_FATAL_INVARIANT(lengths.size() == 2 && lengths.data_count() == 0 && lengths.is_well_formed());
    const crucible::ScalarTailSlot second = lengths.slot(::fixy::index<1>());
    CRUCIBLE_FATAL_INVARIANT(second.role == crucible::TailRole::LENGTH && second.position == 1 && second.value == 255);

    // A data scalar at position 4 of an op with no overflow stays inline, so
    // the tail holds only the lengths.
    const crucible::ScalarTail inline_data = tail_of_scalars(scalars_with_lists(1, two.view()), TensorOverflow{});
    CRUCIBLE_FATAL_INVARIANT(inline_data.size() == 2 && inline_data.data_count() == 0);

    const crucible::ScalarTail after_data = tail_of_scalars(scalars_with_lists(3, two.view()), TensorOverflow{});
    CRUCIBLE_FATAL_INVARIANT(after_data.size() == 5 && after_data.data_count() == 3 && after_data.is_well_formed());
    CRUCIBLE_FATAL_INVARIANT(after_data.slot(::fixy::index<3>()).position == 0
                             && after_data.slot(::fixy::index<3>()).value == 3);

    ::fixy::FixedArray<uint64_t, crucible::kMaxTailLists + 1> many{};
    for (const ::fixy::Index<crucible::kMaxTailLists + 1> list : ::fixy::IndexRange<crucible::kMaxTailLists + 1>{})
        many.set(list, 2);
    CRUCIBLE_FATAL_INVARIANT(is_marked_after(tail_of_scalars(scalars_with_lists(0, many.view()), TensorOverflow{}), 0)
                             && "more than eight lists give the mark");
    const ::fixy::FixedArray<uint64_t, 2> long_list{3, crucible::kMaxTailLength + 1};
    CRUCIBLE_FATAL_INVARIANT(
        is_marked_after(tail_of_scalars(scalars_with_lists(0, long_list.view()), TensorOverflow{}), 0)
        && "a length past 255 gives the mark");
    constexpr uint32_t kBeforeTwo = crucible::kTailListCapacity - 2;
    const crucible::ScalarTail exact = tail_of_scalars(scalars_with_lists(kBeforeTwo, two.view()), TensorOverflow{});
    CRUCIBLE_FATAL_INVARIANT(exact.size() == crucible::kTailListCapacity && exact.is_well_formed()
                             && "two lengths fill the last two slots of the lists");
    const ::fixy::FixedArray<uint64_t, 3> three{1, 2, 3};
    const crucible::ScalarTail full = tail_of_scalars(scalars_with_lists(kBeforeTwo, three.view()), TensorOverflow{});
    CRUCIBLE_FATAL_INVARIANT(is_marked_after(full, kBeforeTwo) && "lengths past the slots of the lists give the mark");
    const crucible::ScalarTail value_full =
        tail_of_scalars(scalars_with_lists(crucible::kTailValueCapacity + 3, two.view()), TensorOverflow{});
    CRUCIBLE_FATAL_INVARIANT(is_marked_after(value_full, crucible::kTailValueCapacity)
                             && "the mark fits after the most data scalars");

    // The guard word still folds each length of a marked op.
    const ::fixy::FixedArray<uint64_t, 2> other_long{3, crucible::kMaxTailLength + 2};
    const ScalarArgs<true> marked = scalars_with_lists(0, long_list.view());
    const ScalarArgs<true> other_marked = scalars_with_lists(0, other_long.view());
    CRUCIBLE_FATAL_INVARIANT(!(marked.lists.word == other_marked.lists.word));
}

// The tail of an op with a tensor that has no record ends with the count of such
// tensors, the inputs and the results together.  A result alone gives a tail and
// changes no slot of the entry.  The count fits after the most value scalars and
// the mark of the lengths.  Without the count, no reader could tell a record
// that holds each tensor of its op from one that misses some.
void test_tail_counts_the_tensors_with_no_record() {
    using crucible::vessel::gives_tail;
    using crucible::vessel::tail_of_scalars;
    const auto left_out_of = [](crucible::ScalarTail const& tail) {
        CRUCIBLE_FATAL_INVARIANT(!tail.empty() && tail.is_well_formed());
        const crucible::ScalarTailSlot last =
            tail.slot(crucible::TailIndex::check(tail.size() - 1).expect("the last slot of a tail"));
        return last.role == crucible::TailRole::LEFT_OUT ? last.value : int64_t{0};
    };
    const ScalarArgs<true> plain = scalars_with_lists(0, {});
    TensorOverflow const results = overflow_of(9);
    CRUCIBLE_FATAL_INVARIANT(!gives_tail(plain, TensorOverflow{}) && gives_tail(plain, results));
    CRUCIBLE_FATAL_INVARIANT(!crucible::vessel::overflows_slots(plain, results));
    const crucible::ScalarTail alone = tail_of_scalars(plain, results);
    CRUCIBLE_FATAL_INVARIANT(alone.size() == 1 && left_out_of(alone) == 9);

    TensorOverflow const each = overflow_of(1, vector_meta(1), vector_meta(2));
    CRUCIBLE_FATAL_INVARIANT(left_out_of(tail_of_scalars(plain, each)) == 3);

    const ::fixy::FixedArray<uint64_t, 2> two{3, crucible::kMaxTailLength + 1};
    const crucible::ScalarTail full =
        tail_of_scalars(scalars_with_lists(crucible::kTailValueCapacity, two.view()), results);
    CRUCIBLE_FATAL_INVARIANT(full.size() == crucible::kScalarTailCapacity && left_out_of(full) == 9);
}

// The seats of a frame of three records: two inputs and three results take the
// three seats in order, and the path gets the two results past them.  Each
// tensor that the path leaves out counts on its side of the overflow.
void test_seats_give_each_tensor_with_no_seat_to_the_path() {
    crucible::vessel::RecordSeats<3, true> seats{};
    uint32_t next = 0;
    uint32_t without_seat = 0;
    const auto take_seat = [&next](uint32_t position) noexcept {
        CRUCIBLE_FATAL_INVARIANT(position == next);
        ++next;
    };
    const auto count_full = [&without_seat] noexcept { ++without_seat; };
    for (uint32_t input = 0; input < 2; ++input)
        seats.seat_input(take_seat, count_full);
    for (uint32_t result = 0; result < 3; ++result)
        seats.seat_result(take_seat, count_full);
    CRUCIBLE_TEST_ASSERT(kTest, next == 3 && seats.counts().inputs == 2 && seats.counts().outputs == 1);
    CRUCIBLE_TEST_ASSERT(kTest, without_seat == 2 && seats.overflow().left_out() == 0);
    seats.leave_out(crucible::RecordSide::input, vector_meta(1));
    seats.leave_out(crucible::RecordSide::output, vector_meta(2));
    seats.leave_out(crucible::RecordSide::output, vector_meta(3));
    CRUCIBLE_TEST_ASSERT(kTest, seats.overflow().inputs() == 1 && seats.overflow().results() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, seats.overflow().left_out() == 3);
}

// An opaque argument of a kind that can hold a tensor gives a tail with the
// count of the tensors with no record, on the path of each recorder, and an
// argument of another kind gives none.  The value of the slot tells the kind,
// so the C entry that takes only values reads the same.
void test_argument_that_hides_a_tensor_reaches_the_tail() {
    using crucible::vessel::OpaqueKind;
    uint32_t hiding = 0;
    for (uint8_t number = 1; number <= ::fixy::bit_cast<uint8_t>(OpaqueKind::other); ++number) {
        const OpaqueKind kind = ::fixy::enum_from<OpaqueKind>(number).expect("the kinds have no gap");
        ScalarArgs<true> scalars{};
        scalars.push(4, ScalarType2::INT, kStructural);
        crucible::vessel::push_opaque(scalars, crucible::vessel::opaque_seed(kind));
        const bool can_hide = crucible::vessel::can_hide_tensor(kind);
        CRUCIBLE_TEST_ASSERT(kTest, scalars.hidden_tensors == (can_hide ? 1u : 0u));
        CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::gives_tail(scalars, TensorOverflow{}) == can_hide);
        CRUCIBLE_TEST_ASSERT(kTest, !crucible::vessel::overflows_slots(scalars, TensorOverflow{}));
        const crucible::ScalarTail tail = crucible::vessel::tail_of_scalars(scalars, TensorOverflow{});
        CRUCIBLE_TEST_ASSERT(kTest, tail.has_left_out_tensor() == can_hide && !tail.has_value_scalar());
        if (can_hide) ++hiding;
    }
    CRUCIBLE_TEST_ASSERT(kTest, hiding == 2 && "a storage and a value of no other kind can hold a tensor");
    // An absent argument is no opaque one.
    ScalarArgs<true> absent{};
    push_absent(absent, 3);
    CRUCIBLE_TEST_ASSERT(kTest, absent.hidden_tensors == 0);
}

// is_structural_scalar finds each row of kStructuralScalars, and no other
// argument of the schemas of the rows.  The vessel test
// test_guard_divergence.py checks each row against the types of the schemas
// of PyTorch.
void test_is_structural_scalar_reads_each_row() {
    for (const crucible::vessel::StructuralScalar& row : crucible::vessel::kStructuralScalars) {
        const crucible::SchemaHash schema_hash = crucible::vessel::schema_hash_of_name(row.schema).value();
        const crucible::vessel::ArgumentPosition position =
            crucible::vessel::argument_position_at(row.position).expect("a row names a position of the schema");
        CRUCIBLE_FATAL_INVARIANT(crucible::vessel::is_structural_scalar(schema_hash, position));
    }

    const crucible::SchemaHash pow = crucible::vessel::schema_hash_of_name("aten::pow.Tensor_Scalar").value();
    const crucible::SchemaHash add = crucible::vessel::schema_hash_of_name("aten::add.Tensor").value();
    CRUCIBLE_FATAL_INVARIANT(
        !crucible::vessel::is_structural_scalar(pow, crucible::vessel::ArgumentPosition{::fixy::index<0>()}));
    CRUCIBLE_FATAL_INVARIANT(
        !crucible::vessel::is_structural_scalar(add, crucible::vessel::ArgumentPosition{::fixy::index<2>()})
        && "the alpha of add is data");
}

// The door of the schema hash maps the fold zero to kZeroFoldSchemaHash and
// keeps each other fold, so the schema hash of a name is never zero, the
// sentinel of no schema.  The fold of "aten::mm" is a witness of the fold of
// the fallback, and the empty text folds to the mapped value.
static_assert(crucible::vessel::schema_hash_of_fold(crucible::SchemaHash{0}).value()
              == crucible::SchemaHash{crucible::vessel::kZeroFoldSchemaHash});
static_assert(crucible::vessel::schema_hash_of_fold(crucible::SchemaHash{1}).value() == crucible::SchemaHash{1});
static_assert(crucible::vessel::schema_hash_of_fold(crucible::SchemaHash{UINT64_MAX}).value()
              == crucible::SchemaHash{UINT64_MAX});
static_assert(crucible::vessel::schema_hash_of_name("aten::mm").value() == crucible::SchemaHash{0x983B9200D566222DULL});
static_assert(crucible::vessel::schema_hash_of_name("").value()
              == crucible::SchemaHash{crucible::vessel::kZeroFoldSchemaHash});

// The context of a Vigil's producer claim, which a registration of a name
// takes.
[[nodiscard]] constexpr crucible::VigilFgCtx grant_foreground() noexcept {
    return ::foundation::effects::testing::foreground<crucible::Vigil>();
}

// A name whose fold is zero registers as an internal name, and the process
// lives.  The test forces the fold zero through the door that the fallback
// and crucible_hash_string take their hash from.  The door gives
// kZeroFoldSchemaHash, so the table checks a hash that is not zero.  The
// fallback once gave the fold itself, and the table ended the process on the
// hash zero of a name of libtorch.
void test_name_of_zero_fold_registers() {
    crucible::SchemaTable table;
    const auto view = table.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    constexpr crucible::SchemaHash hash = crucible::vessel::schema_hash_of_fold(crucible::SchemaHash{0}).value();
    const bool is_registered =
        crucible::register_schema_name_in(table, kTest, view,
                                          crucible::InternalSchemaName{hash, ::fixy::TextView{"aten::zero_fold"}})
            .is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_registered && "the table takes a name whose fold is zero");
    const ::fixy::Option<crucible::InternedSchemaName> stored = table.lookup(hash);
    const bool is_found = stored.match(
        [](crucible::InternedSchemaName const& found) noexcept {
            return found.value().view() == ::fixy::TextView{"aten::zero_fold"};
        },
        [] noexcept { return false; });
    CRUCIBLE_FATAL_INVARIANT(is_found && "the table gives the name of the mapped hash");
}

// Each fact of a tensor that changes the elements that an op reads moves the
// content hash of its region and the overflow digest of an input past the
// limit: the rank, the layout, the negative bit, the conjugate bit and the
// storage offset.  The old content hash folded none of the five, and the old
// digest folded only the rank, so each pair below gave one hash for two
// regions.  A lane of extent zero and stride zero adds nothing to the XOR fold
// of the dims, so only the rank tells [4, 0] from [4] in the content hash.
// The test reports each fact that does not move a hash, and then stops.  The
// flags that no op reads move no hash.
void test_each_fact_of_a_tensor_moves_the_hash_and_the_digest() {
    const crucible::TensorMeta vector = vector_meta(4);
    const crucible::ContentHash base = content_hash_of(vector);
    const uint64_t base_digest = overflow_digest_of(vector);
    uint32_t unmoved = 0;
    const auto expect_moved = [&unmoved, &base, base_digest](::fixy::TextView fact,
                                                             crucible::TensorMeta const& changed) {
        if (content_hash_of(changed) == base) {
            ++unmoved;
            ::fixy::report(::fixy::Sink::Err, "  the {} does not move the content hash\n", fact);
        }
        if (overflow_digest_of(changed) == base_digest) {
            ++unmoved;
            ::fixy::report(::fixy::Sink::Err, "  the {} does not move the digest of an input past the limit\n", fact);
        }
    };

    const crucible::TensorMeta empty_rows = with_empty_rows(vector);
    expect_moved("rank", empty_rows);

    crucible::TensorMeta sparse = vector;
    sparse.layout = crucible::Layout::Sparse;
    expect_moved("layout", sparse);

    crucible::TensorMeta negative = vector;
    negative.set_flags(crucible::meta_flags::IS_NEG);
    expect_moved("negative bit", negative);

    crucible::TensorMeta conjugate = vector;
    conjugate.set_flags(crucible::meta_flags::IS_CONJ);
    expect_moved("conjugate bit", conjugate);

    crucible::TensorMeta shifted = vector;
    shifted.storage_offset = 4;
    expect_moved("storage offset", shifted);

    CRUCIBLE_FATAL_INVARIANT(unmoved == 0 && "each fact of a tensor that an op reads moves the hash and the digest");

    crucible::TensorMeta live = vector;
    live.set_flags(static_cast<uint8_t>(crucible::meta_flags::IS_LEAF | crucible::meta_flags::HAS_GRAD_FN
                                        | crucible::meta_flags::IS_VIEW | crucible::meta_flags::IS_CONTIGUOUS));
    CRUCIBLE_FATAL_INVARIANT(content_hash_of(live) == base && "the flags that no op reads move no hash");
    CRUCIBLE_FATAL_INVARIANT(overflow_digest_of(live) == base_digest && "the flags that no op reads move no digest");
}

// Two scalars that differ only in the tag give two overflow digests, at each
// position.  The value of the second pair is the first value with the bits of
// the tag in its top byte, which a digest that put the tag into the word of
// the value would fold to one word.  The digest keeps the tag in the step
// word with the position, so each pair gives two digests.
void test_digest_tells_two_tags_of_one_value_apart() {
    constexpr uint32_t kCount = kInlineScalars + 3;
    constexpr int64_t kValue = 0x1234;
    constexpr int64_t kTagInTopByte = int64_t{1} << 56;
    for (uint32_t probe = 0; probe < kCount; ++probe) {
        ScalarArgs<true> integer{};
        ScalarArgs<true> floating{};
        ScalarArgs<true> shifted_integer{};
        for (uint32_t index = 0; index < kCount; ++index) {
            const bool is_probe = index == probe;
            integer.push(kValue, ScalarType2::INT, kStructural);
            floating.push(kValue, is_probe ? ScalarType2::FLOAT : ScalarType2::INT, kStructural);
            shifted_integer.push(is_probe ? kValue ^ kTagInTopByte : kValue, ScalarType2::INT, kStructural);
        }
        CRUCIBLE_FATAL_INVARIANT(integer.digest() != floating.digest() && "the tag alone moves the digest");
        CRUCIBLE_FATAL_INVARIANT(floating.digest() != shifted_integer.digest()
                                 && "a tag in the top byte of the value is not the tag");
    }
    ::fixy::check::pass(kTest, "  test_digest_tells_two_tags_of_one_value_apart: PASSED\n");
}

// The digest is the fold of each scalar in order, also when the push of an
// inline scalar folds nothing.  The fold here states the rule on its own: the
// step word of the position and the tag, then the value, or 0 for a data scalar
// whose value the replay binds.  Each data scalar of this test is bound: the
// first four stay inline, and the tail takes each later one.
void test_digest_folds_each_scalar_in_order() {
    constexpr uint32_t kMost = 9;
    for (uint32_t pattern = 0; pattern < (uint32_t{1} << kMost); ++pattern) {
        ScalarArgs<true> scalars{};
        uint64_t expected = crucible::vessel::kOverflowSeed;
        for (uint32_t position = 0; position < kMost; ++position) {
            CRUCIBLE_FATAL_INVARIANT(scalars.digest() == expected && scalars.count == position);
            const bool is_data = ((pattern >> position) & 1U) != 0;
            // The two low bits name each of the four tags in turn.
            const ScalarType2 tag =
                is_data ? ScalarType2::FLOAT
                        : ::fixy::enum_from_field<ScalarType2, crucible::kScalarTypeBits>(pattern + position);
            const int64_t value = int64_t{0x1111} * (position + 1);
            scalars.push(value, tag, is_data ? kData : kStructural);
            const uint64_t step = (uint64_t{position} << 32) | uint64_t{::fixy::bit_cast<uint8_t>(tag)};
            expected = ::foundation::reflect::combine_ids(expected ^ (step * ScalarArgs<true>::kStepMix),
                                                          is_data ? 0 : ::fixy::bit_cast<uint64_t>(value));
        }
        CRUCIBLE_FATAL_INVARIANT(scalars.digest() == expected && scalars.folded_data == 0);
    }
    ::fixy::check::pass(kTest, "  test_digest_folds_each_scalar_in_order: PASSED\n");
}

}  // namespace

int main() {
    test_fitting_operation_keeps_its_scalars();
    test_scalar_past_the_slots_reaches_the_digest();
    test_scalar_count_reaches_the_digest();
    test_tag_tells_an_integer_from_a_double();
    test_digest_tells_two_tags_of_one_value_apart();
    test_digest_folds_each_scalar_in_order();
    test_absent_optional_takes_a_slot();
    test_absent_slot_holds_the_place();
    test_text_slot_holds_the_text();
    test_device_slot_holds_the_type_and_the_index();
    test_opaque_slot_folds_the_kind_and_the_words();
    test_number_gives_the_slot_of_its_boxed_value();
    test_result_type_follows_the_kind_of_the_number();
    test_list_walk_folds_the_count_of_its_elements();
    test_input_past_the_limit_reaches_the_digest();
    test_host_index_is_one_device();
    test_content_hash_folds_the_tags();
    test_content_hash_reads_no_data_value();
    test_each_fact_of_a_tensor_moves_the_hash_and_the_digest();
    test_built_device_has_one_host_index();
    test_guard_word_reads_each_field_of_the_computation();
    test_guard_word_reads_the_overflow_digest();
    test_guard_word_reads_the_list_lengths();
    test_guard_word_ignores_what_changes_at_each_iteration();
    test_guard_word_reads_no_data_value();
    test_overflow_keeps_the_first_data_slots();
    test_tail_holds_the_list_lengths();
    test_tail_counts_the_tensors_with_no_record();
    test_seats_give_each_tensor_with_no_seat_to_the_path();
    test_argument_that_hides_a_tensor_reaches_the_tail();
    test_is_structural_scalar_reads_each_row();
    test_name_of_zero_fold_registers();
    ::fixy::check::pass(kTest, "test_vessel_entry_slots: PASS\n");
    return 0;
}

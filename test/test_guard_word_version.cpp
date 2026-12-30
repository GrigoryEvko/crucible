// The guard words of a fixed list of ops, for the version GUARD_WORD_VERSION.
//
// An image of a region and a trace file hold the guard word of each op, so each kind of file
// needs a new version when the word of an op changes.  The two versions follow from
// GUARD_WORD_VERSION (crucible/GuardWordVersion.h), and this test tells when to raise it.
// Each op of the list shows one fact that the word folds, so a red line names the fact whose
// place in the word moved.
//
// When a line is red and the change of the word is right:
//   1. Raise GUARD_WORD_VERSION, with a line on the change
//   2. Give kVersionOfTheList the same number
//   3. Write the words that the test prints into the list

#include "../vessel/torch/entry_slots.h"

#include <crucible/GuardWordVersion.h>
#include <crucible/MerkleDag.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>

#include <cstdint>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

namespace {

using crucible::ScalarRole;
using crucible::ScalarType2;
using crucible::TensorMeta;
using crucible::vessel::ScalarArgs;
using crucible::vessel::TensorOverflow;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The version whose words the list holds.
constexpr crucible::GuardWordVersion kVersionOfTheList{1};
static_assert(crucible::GUARD_WORD_VERSION == kVersionOfTheList,
              "GUARD_WORD_VERSION changed, so write the words of the list again and give this constant its number");

// One op of the list: the fact that it shows, and its guard word.
struct KnownWord {
    ::fixy::TextView fact;
    uint64_t word = 0;
};
constexpr std::size_t kOps = 27;
constexpr ::fixy::FixedArray<KnownWord, kOps> kList{
    KnownWord{"no input and no scalar", 0x88121eb411283320},
    KnownWord{"one input", 0x4e8c91c40e5fc90c},
    KnownWord{"two inputs", 0xad34aae444499ea4},
    KnownWord{"the rank and the strides", 0x44101ddf4d62f997},
    KnownWord{"other strides", 0xce204022fa091f5b},
    KnownWord{"a rank of zero", 0xcfcde6a869aa7b62},
    KnownWord{"the element type", 0xf199d26d960c314d},
    KnownWord{"the device", 0x0355cb1884450d97},
    KnownWord{"the layout", 0x64c2aa642f3c6a7f},
    KnownWord{"the negative bit", 0x177f31aa54c63469},
    KnownWord{"the conjugate bit", 0x21aa65c08c3400bb},
    KnownWord{"the storage offset", 0x5e8f36a52fb1dbb4},
    KnownWord{"a structural integer", 0x19872a0d6365686d},
    KnownWord{"a structural double", 0xae14b08836ab56ed},
    KnownWord{"a data scalar", 0x9519d94b693f1583},
    KnownWord{"an absent argument", 0xfba5ef0717e68795},
    KnownWord{"a short text", 0x052704c27d44c5c7},
    KnownWord{"a long text", 0x5a04065880f15f60},
    KnownWord{"a device argument", 0x038792f8ba7a6c29},
    KnownWord{"a complex number", 0x637d54c797bc8213},
    KnownWord{"an absent element of a list", 0x448d92fcc58c2ac0},
    KnownWord{"more scalars than the slots", 0x20c368485f3fd8a7},
    KnownWord{"an input with no record", 0x381148794102d716},
    KnownWord{"the lengths of two lists", 0xeab776b574ad7af1},
    KnownWord{"the depth", 0x16c128f87e57320d},
    KnownWord{"the mark of a forward", 0x9838ac3a5250bdcd},
    KnownWord{"the mark of an iteration", 0x717498106d0ecf48},
};

// A tensor of floats on the host with the extents, one element after the other.
template <class... Extents>
[[nodiscard]] TensorMeta tensor_of(Extents... extents) {
    const ::fixy::FixedArray<crucible::TensorDim, sizeof...(Extents)> dims{crucible::tensor_dim(extents)...};
    TensorMeta meta{};
    meta.set_shape(crucible::contiguous_tensor_shape(crucible::TensorSizes{dims.view()}).expect("a contiguous shape"));
    meta.dtype = crucible::ScalarType::Float;
    return meta;
}

// A tensor of floats on the host with no dimension, which holds one element.
[[nodiscard]] TensorMeta scalar_tensor() {
    TensorMeta meta{};
    meta.dtype = crucible::ScalarType::Float;
    return meta;
}

// A tensor of 3 rows and 4 columns whose columns lie one after the other.
[[nodiscard]] TensorMeta transposed_tensor() {
    const ::fixy::FixedArray<crucible::TensorDim, 2> sizes{crucible::tensor_dim(3), crucible::tensor_dim(4)};
    const ::fixy::FixedArray<crucible::TensorDim, 2> strides{crucible::tensor_dim(1), crucible::tensor_dim(3)};
    TensorMeta meta = tensor_of(3, 4);
    meta.set_shape(
        crucible::mint_tensor_shape(crucible::TensorSizes{sizes.view()}, crucible::TensorStrides{strides.view()})
            .expect("a shape of rank 2"));
    return meta;
}

// The vector of 16 floats after change.
template <class Change>
[[nodiscard]] TensorMeta vector_with(Change const& change) {
    TensorMeta meta = tensor_of(16);
    change(meta);
    return meta;
}

// The digest of one input that has no record, as an input past the limit of the records.
[[nodiscard]] TensorOverflow overflow_of(TensorMeta const& input) {
    crucible::vessel::RecordSeats<0, true> seats{};
    seats.seat_input([](uint32_t position) noexcept { CRUCIBLE_FATAL_INVARIANT(position == UINT32_MAX); },
                     [&input] noexcept { return TensorMeta{input}; });
    return seats.overflow();
}

// The guard word of an op with the inputs and the scalars, as the record path makes it.
[[nodiscard]] uint64_t word_of(::fixy::View<const TensorMeta> inputs, ScalarArgs<true> const& scalars = {},
                               uint16_t depth = 0, crucible::EntryMarks marks = crucible::EntryMarks::none,
                               TensorOverflow const& overflow = {}) {
    crucible::TraceRing::Entry entry{};
    entry.num_inputs = ::fixy::narrow<uint16_t>(inputs.size()).expect("an op of the list has few inputs");
    crucible::vessel::write_scalar_slots(entry, scalars, overflow);
    return crucible::vessel::compute_shape_hash(inputs, entry, crucible::OpDepth{depth}, marks, scalars.lists).raw();
}
[[nodiscard]] uint64_t word_of(TensorMeta const& input, uint16_t depth = 0,
                               crucible::EntryMarks marks = crucible::EntryMarks::none) {
    const ::fixy::FixedArray<TensorMeta, 1> inputs{input};
    return word_of(inputs.view(), ScalarArgs<true>{}, depth, marks);
}

// The guard word of an op with no input and the scalars that fill gives.
template <class Fill>
[[nodiscard]] uint64_t word_with(Fill const& fill) {
    ScalarArgs<true> scalars{};
    fill(scalars);
    return word_of(::fixy::View<const TensorMeta>{}, scalars);
}

// The words of the list, in its order.
[[nodiscard]] ::fixy::FixedArray<uint64_t, kOps> build_words() {
    const TensorMeta vector = tensor_of(16);
    const ::fixy::FixedArray<TensorMeta, 2> two{vector, tensor_of(3, 4)};
    return ::fixy::FixedArray<uint64_t, kOps>{
        word_of(::fixy::View<const TensorMeta>{}),
        word_of(vector),
        word_of(two.view()),
        word_of(tensor_of(3, 4)),
        word_of(transposed_tensor()),
        word_of(scalar_tensor()),
        word_of(vector_with([](TensorMeta& meta) noexcept { meta.dtype = crucible::ScalarType::Double; })),
        word_of(vector_with([](TensorMeta& meta) noexcept {
            meta.device_type = crucible::DeviceType::CUDA;
            meta.device_idx = 1;
        })),
        word_of(vector_with([](TensorMeta& meta) noexcept { meta.layout = crucible::Layout::Sparse; })),
        word_of(vector_with([](TensorMeta& meta) noexcept { meta.set_flags(crucible::meta_flags::IS_NEG); })),
        word_of(vector_with([](TensorMeta& meta) noexcept { meta.set_flags(crucible::meta_flags::IS_CONJ); })),
        word_of(vector_with([](TensorMeta& meta) noexcept { meta.storage_offset = 8; })),
        word_with([](auto& scalars) noexcept { scalars.push(7, ScalarType2::INT, ScalarRole::STRUCTURAL); }),
        word_with([](auto& scalars) noexcept {
            scalars.push(::fixy::bit_cast<int64_t>(0.5), ScalarType2::FLOAT, ScalarRole::STRUCTURAL);
        }),
        word_with([](auto& scalars) noexcept {
            scalars.push(::fixy::bit_cast<int64_t>(0.5), ScalarType2::FLOAT, ScalarRole::DATA);
        }),
        word_with([](auto& scalars) noexcept { crucible::vessel::push_absent(scalars, 1); }),
        word_with([](auto& scalars) noexcept { crucible::vessel::push_text(scalars, "mean"); }),
        word_with([](auto& scalars) noexcept { crucible::vessel::push_text(scalars, "bilinear_no_corners"); }),
        word_with([](auto& scalars) noexcept {
            scalars.push(crucible::vessel::device_slot(1, 0), ScalarType2::INT, ScalarRole::STRUCTURAL);
        }),
        word_with([](auto& scalars) noexcept {
            constexpr crucible::vessel::Number kNumber{.kind = crucible::vessel::NumberKind::complex,
                                                       .first = ::fixy::bit_cast<uint64_t>(0.5),
                                                       .second = ::fixy::bit_cast<uint64_t>(2.0)};
            crucible::vessel::push_number(scalars, kNumber, ScalarRole::STRUCTURAL);
        }),
        word_with([](auto& scalars) noexcept { crucible::vessel::push_absent(scalars, 1, 2); }),
        word_with([](auto& scalars) noexcept {
            for (int64_t value = 1; value <= 9; ++value)
                scalars.push(value, ScalarType2::INT, ScalarRole::STRUCTURAL);
        }),
        word_of(::fixy::View<const TensorMeta>{}, {}, 0, crucible::EntryMarks::none, overflow_of(vector)),
        word_with([](auto& scalars) noexcept {
            for (int64_t value = 1; value <= 4; ++value)
                scalars.push(value, ScalarType2::INT, ScalarRole::STRUCTURAL);
            scalars.lists.fold(1);
            scalars.lists.fold(3);
        }),
        word_of(vector, 3),
        word_of(vector, 0, crucible::EntryMarks::forward),
        word_of(vector, 0, crucible::EntryMarks::iteration),
    };
}

// Each op of the list has its word.  The test prints each word that differs, with its fact.
void test_each_op_keeps_its_word() {
    const ::fixy::FixedArray<uint64_t, kOps> words = build_words();
    uint32_t num_changed = 0;
    for (const auto place : ::fixy::IndexRange<kOps>{}) {
        const KnownWord& known = kList.at(place);
        if (words.at(place) == known.word) continue;
        ++num_changed;
        ::fixy::report(::fixy::Sink::Err, "the guard word of the op \"{}\" is 0x{}, and the list holds 0x{}\n",
                       known.fact, ::fixy::Hex<16>{words.at(place)}, ::fixy::Hex<16>{known.word});
    }
    if (num_changed != 0)
        ::fixy::report(::fixy::Sink::Err,
                       "{} guard words changed.  A file on disk holds the old ones, so raise GUARD_WORD_VERSION of "
                       "crucible/GuardWordVersion.h and write the words above into the list\n",
                       num_changed);
    CRUCIBLE_TEST_ASSERT(kTest, num_changed == 0);
    ::fixy::check::pass(kTest, "  test_each_op_keeps_its_word: PASSED ({} ops)\n", kOps);
}

// The ops of the list differ in one fact each, so no two of them have one word.  A fact that
// left the word would give its op the word of another one.
void test_each_fact_has_a_word_of_its_own() {
    for (const auto left : ::fixy::IndexRange<kOps>{}) {
        for (const auto right : ::fixy::IndexRange<kOps>{})
            CRUCIBLE_TEST_ASSERT(kTest, left.raw() == right.raw() || kList.at(left).word != kList.at(right).word);
    }
    ::fixy::check::pass(kTest, "  test_each_fact_has_a_word_of_its_own: PASSED\n");
}

}  // namespace

int main() {
    test_each_op_keeps_its_word();
    test_each_fact_has_a_word_of_its_own();
    ::fixy::check::pass(kTest, "test_guard_word_version: 2 groups, all passed\n");
    return 0;
}

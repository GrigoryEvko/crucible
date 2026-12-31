// The content hash of a region against the lists of its facts.
//
// crucible/MerkleDag.h names each field of an op, of a tensor and of a scalar of a tail that the
// content hash leaves out (TraceEntry::HashRule, TensorHashRule and TailHashRule).  The check file
// of the header proves that each field has an answer.  This test proves that each answer is true.
// It takes each field by reflection, and it gives the field each value that differs from its own
// one in one bit.  The hash of the region must stay for a field of a list, and it must move for
// each other field.  So a new field that is in no list is red here until the hash folds it.
//
// The hash also folds two words that the vessel makes (vessel/torch/entry_slots.h): the guard word
// of an op, and the digest of the inputs past the limit of the records.  The lists hold for the
// two words too, or a field of a list would reach the hash through them.

#include "../vessel/torch/entry_slots.h"

#include <crucible/MerkleDag.h>
#include <crucible/OpFlags.h>
#include <crucible/ScalarTail.h>
#include <crucible/TensorFields.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <foundation/core/ArenaFrame.h>
#include <foundation/core/FieldPairs.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/ReflectionList.h>

#include <cstdint>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Fixture.h>
#include <foundation/effects/Effect.h>

namespace {

using crucible::OpFlags;
using crucible::ScalarTailSlot;
using crucible::ScalarType2;
using crucible::StorageSource;
using crucible::TensorMeta;
using crucible::TraceEntry;
using crucible::UncheckedTensorMeta;
using ::foundation::core::keeps_field_out;
using ::foundation::core::read_public_field;
using ::foundation::core::write_public_field;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The public data members of a class, in the order of the declarations.
template <class T>
constexpr ::foundation::reflect::ReflectionList kFieldsOf =
    ::foundation::reflect::nonstatic_data_members_list(^^T, std::meta::access_context::unprivileged());

// Calls visit with each public data member of T, as a template argument.
template <class T, class Visit>
void visit_fields(Visit const& visit) {
    template for (constexpr std::meta::info field : kFieldsOf<T>) visit.template operator()<field>();
}

// True when visit_fields gives each field of T: T has no base, and each field that Rule leaves out is
// public, apart from the arrays of an op.  A private field that is in no list stops the build of the
// check file, so the list holds each private field.
template <class T, std::meta::info... Fields>
[[nodiscard]] consteval bool is_walked_whole(::foundation::core::LeftOut<Fields...> /*list*/) {
    return ::foundation::reflect::reflection_list(std::meta::bases_of(^^T, std::meta::access_context::unprivileged()))
               .is_empty()
        && ((std::meta::is_public(Fields) || ::foundation::reflect::has_identifier_named(Fields, "arrays_")) && ...);
}
static_assert(is_walked_whole<TraceEntry>(TraceEntry::HashRule::left_out{}));
static_assert(is_walked_whole<TensorMeta>(crucible::TensorHashRule::left_out{}));
static_assert(is_walked_whole<ScalarTailSlot>(crucible::TailHashRule::left_out{}));

// The field of T that has the name of wanted, or no reflection.
template <class T>
[[nodiscard]] consteval std::meta::info find_field_named(std::meta::info wanted) {
    for (std::size_t place = 0; place < kFieldsOf<T>.size(); ++place) {
        if (::foundation::reflect::has_identifier_named(kFieldsOf<T>[place], std::meta::identifier_of(wanted)))
            return kFieldsOf<T>[place];
    }
    return std::meta::info{};
}

template <std::meta::info Field>
using value_of_t = typename[:std::meta::remove_cv(std::meta::type_of(Field)):];

// The unsigned word that has the size of T.
template <class T>
[[nodiscard]] consteval auto make_word_like() {
    if constexpr (sizeof(T) == 1) {
        return uint8_t{};
    } else if constexpr (sizeof(T) == 2) {
        return uint16_t{};
    } else if constexpr (sizeof(T) == 4) {
        return uint32_t{};
    } else {
        static_assert(sizeof(T) == 8, "a field of a region has the size of a word");
        return uint64_t{};
    }
}

// The value that differs from value in the bit, or no value when no value of the type has these
// bits.
template <class T>
[[nodiscard]] ::fixy::Option<T> flip_bit(T const& value, std::size_t bit) {
    using Word = decltype(make_word_like<T>());
    return ::fixy::some(
        ::fixy::bit_cast<T>(::fixy::wrapping_narrow<Word>(::fixy::bit_cast<Word>(value) ^ (uint64_t{1} << bit))));
}
template <class Element, std::size_t Count>
[[nodiscard]] ::fixy::Option<::fixy::FixedArray<Element, Count>>
flip_bit(::fixy::FixedArray<Element, Count> const& elements, std::size_t bit) {
    constexpr std::size_t kElementBits = 8 * sizeof(Element);
    const ::fixy::Index<Count> place =
        ::fixy::Index<Count>::check(bit / kElementBits).expect("the bit is a bit of an element");
    ::fixy::FixedArray<Element, Count> changed = elements;
    changed.set(place, flip_bit(elements.at(place), bit % kElementBits).expect("an element is a number"));
    return ::fixy::some(changed);
}
template <class E>
    requires std::is_enum_v<E>
[[nodiscard]] ::fixy::Option<E> flip_bit(E const& value, std::size_t bit) {
    return flip_bit(std::to_underlying(value), bit).and_then([](std::underlying_type_t<E> number) noexcept {
        return ::fixy::enum_from<E>(number);
    });
}
[[nodiscard]] ::fixy::Option<bool> flip_bit(bool const& value, std::size_t bit) {
    if (bit != 0) return ::fixy::none;
    return ::fixy::some(!value);
}
[[nodiscard]] ::fixy::Option<crucible::StoredOpFlags> flip_bit(crucible::StoredOpFlags const& value, std::size_t bit) {
    return flip_bit(value.bits(), bit).and_then([](uint8_t byte) noexcept {
        return OpFlags::from_stored_byte(byte).ok().map(
            [](OpFlags flags) noexcept { return crucible::StoredOpFlags::of(flags); });
    });
}
[[nodiscard]] ::fixy::Option<crucible::ScalarSlotKinds> flip_bit(crucible::ScalarSlotKinds const& value,
                                                                 std::size_t bit) {
    return flip_bit(value.bits(), bit).and_then([](uint16_t word) noexcept {
        return crucible::ScalarSlotKinds::from_bits(word);
    });
}
[[nodiscard]] ::fixy::Option<StorageSource> flip_bit(StorageSource const& value, std::size_t bit) {
    return flip_bit(value.bits(), bit).and_then([](uint32_t word) noexcept { return StorageSource::from_bits(word); });
}

// The bits of a field that move no word: each bit of a field that a list leaves out, and no bit
// of another one.  Bit i of the mask is for each bit i of a word of the field.
template <bool IsLeftOut>
constexpr uint64_t kBitsLeftOut = IsLeftOut ? ~uint64_t{0} : uint64_t{0};

// The comparison of one word of a changed op with the same word of the op.  The word is the content
// hash of a region, the guard word of the op, or the digest of its inputs past the limit.
class Comparison {
public:
    Comparison(::fixy::TextView name, uint64_t base) noexcept : name_{name}, base_{base} {}

    // Gives a field each value that differs from value in one bit.  word_after gives the word of
    // the op with the other value, or no value when the op cannot hold it.  The word must stay for
    // a bit of left_out.  A field with no other value is an error.
    template <class T, class WordAfter>
    void compare_each_bit(::fixy::TextView field, T const& value, uint64_t left_out, WordAfter const& word_after) {
        const uint32_t before = num_values_;
        for (std::size_t bit = 0; bit < 8 * sizeof(T); ++bit) {
            const bool must_stay = (left_out >> (bit % 64) & 1) != 0;
            for (T const& other : flip_bit(value, bit)) {
                for (const uint64_t word : word_after(other)) {
                    ++num_values_;
                    if ((word == base_) == must_stay) continue;
                    ++num_wrong_;
                    ::fixy::report(::fixy::Sink::Err, "  bit {} of the field {} {} {}\n", bit, field,
                                   must_stay ? ::fixy::TextView{"is of a list that leaves it out, and it moves"}
                                             : ::fixy::TextView{"is in no list, and it does not move"},
                                   name_);
                }
            }
        }
        CRUCIBLE_TEST_ASSERT(kTest, num_values_ != before);
    }

    [[nodiscard]] uint32_t num_values() const noexcept { return num_values_; }

    // Ends the process when a word was wrong, after each report.
    void finish(::fixy::TextView facts) const {
        CRUCIBLE_TEST_ASSERT(kTest, num_wrong_ == 0);
        ::fixy::check::pass(kTest, "  {} and {}: PASSED ({} values)\n", facts, name_, num_values_);
    }

private:
    ::fixy::TextView name_{};
    uint64_t base_ = 0;
    uint32_t num_values_ = 0;
    uint32_t num_wrong_ = 0;
};

// The source and the slot of the two tensors of an op.
struct OpLinks {
    StorageSource input_source = StorageSource::of_external(crucible::ExternalStorage{0});
    StorageSource output_source = StorageSource::of_external(crucible::ExternalStorage{1});
    crucible::SlotId input_slot{0};
    crucible::SlotId output_slot{1};
};

// A tail of one length.
constexpr ScalarTailSlot kLength{
    .value = 3, .position = 6, .tag = ScalarType2::INT, .role = crucible::TailRole::LENGTH, .pad = {}};

// The fields of a matrix of 3 by 4 floats on the first CUDA device.  Each flip of a bit of the
// device index then names another device or no device.
[[nodiscard]] UncheckedTensorMeta matrix_fields() {
    UncheckedTensorMeta fields{};
    fields.sizes.set(::fixy::index<0>(), 3);
    fields.sizes.set(::fixy::index<1>(), 4);
    fields.strides.set(::fixy::index<0>(), 4);
    fields.strides.set(::fixy::index<1>(), 1);
    fields.ndim = 2;
    fields.dtype = std::to_underlying(crucible::ScalarType::Float);
    fields.device_type = std::to_underlying(crucible::DeviceType::CUDA);
    return fields;
}

// The fields of a tensor of floats of the largest rank, with two elements along each lane.
[[nodiscard]] UncheckedTensorMeta fields_of_each_lane() {
    UncheckedTensorMeta fields = matrix_fields();
    fields.ndim = crucible::kMaxTensorNDim;
    int64_t stride = 1 << crucible::kMaxTensorNDim;
    for (const auto lane : ::fixy::IndexRange<crucible::kMaxTensorNDim>{}) {
        stride /= 2;
        fields.sizes.set(lane, 2);
        fields.strides.set(lane, stride);
    }
    return fields;
}

// The descriptor of the fields, or no value for fields that name no tensor.
[[nodiscard]] ::fixy::Option<TensorMeta> decode_fields(UncheckedTensorMeta const& fields) {
    return crucible::decode_tensor_meta(fields, ::fixy::Option<crucible::TensorDataKey>{::fixy::none});
}
[[nodiscard]] TensorMeta matrix() {
    return decode_fields(matrix_fields()).expect("the fields of the matrix name a tensor");
}

// The content hash of a region of one op with five scalars, the tensors input and output, the links
// and the tail, after change takes the op.
template <class Change>
[[nodiscard]] uint64_t content_hash_with(TensorMeta const& input, TensorMeta const& output, OpLinks const& links,
                                         ScalarTailSlot const& tail, Change const& change) {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<crucible::DagArena> arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{4096});
    return ::foundation::core::with_arena_frame(arena, [&, alloc = test.alloc](auto& frame) noexcept {
        auto ops_run = crucible::make_op_run(alloc, frame, 1);
        const auto op = crucible::hold_op(ops_run, 0);
        TraceEntry::set_inputs(frame, op, ::fixy::check::run_of(kTest, alloc, frame, input),
                               ::fixy::check::run_of(kTest, alloc, frame, links.input_source),
                               ::fixy::check::run_of(kTest, alloc, frame, links.input_slot));
        TraceEntry::set_outputs(frame, op, ::fixy::check::run_of(kTest, alloc, frame, output),
                                ::fixy::check::run_of(kTest, alloc, frame, links.output_source),
                                ::fixy::check::run_of(kTest, alloc, frame, links.output_slot));
        TraceEntry::set_scalar_args(
            frame, op,
            ::fixy::check::run_of(kTest, alloc, frame, int64_t{1}, int64_t{2}, int64_t{3}, int64_t{4}, int64_t{5}));
        TraceEntry::set_scalar_tail(frame, op, ::fixy::check::run_of(kTest, alloc, frame, tail));
        change(op);
        return crucible::compute_content_hash(ops_run.view()).raw();
    });
}
[[nodiscard]] uint64_t content_hash_of(TensorMeta const& input, TensorMeta const& output, OpLinks const& links = {},
                                       ScalarTailSlot const& tail = kLength) {
    return content_hash_with(input, output, links, tail, [](auto const&) noexcept {});
}

// The guard word of an op with one input, no scalar and the flags, as the record path makes it.
[[nodiscard]] uint64_t guard_word_of(TensorMeta const& input, OpFlags flags = {}) {
    const ::fixy::FixedArray<TensorMeta, 1> inputs{input};
    crucible::TraceRing::Entry entry{};
    entry.num_inputs = 1;
    entry.op_flags = flags;
    return crucible::vessel::compute_shape_hash(inputs.view(), entry, crucible::OpDepth{}, crucible::EntryMarks::none,
                                                crucible::vessel::ListShape{})
        .raw();
}

// The digest of one input past the limit of the records.
[[nodiscard]] uint64_t digest_of(TensorMeta const& input) {
    crucible::vessel::RecordSeats<0, true> seats{};
    seats.seat_input([](uint32_t position) noexcept { CRUCIBLE_FATAL_INVARIANT(position == UINT32_MAX); },
                     [&input] noexcept { return TensorMeta{input}; });
    return seats.overflow().digest();
}

// Each public field of an op.  The private field holds the arrays, whose elements the tests below
// change.
void test_each_field_of_an_op() {
    const TensorMeta tensor = matrix();
    Comparison seen{"the content hash", content_hash_of(tensor, tensor)};
    visit_fields<TraceEntry>([&]<std::meta::info Field>() {
        const TraceEntry fresh{};
        const auto word_after = [&tensor](value_of_t<Field> const& other) noexcept {
            return ::fixy::some(
                content_hash_with(tensor, tensor, OpLinks{}, kLength,
                                  [&other](auto const& op) noexcept { write_public_field<Field>(*op, other); }));
        };
        seen.compare_each_bit(::fixy::identifier_text(Field), read_public_field<Field>(fresh),
                              kBitsLeftOut<keeps_field_out<TraceEntry::HashRule>(Field)>, word_after);
    });
    seen.finish("each field of an op");
}

// The modes of an op, which the list leaves out, move no guard word: each value of the stored flags,
// with gradients off and on.
void test_no_mode_moves_the_guard_word() {
    static_assert(keeps_field_out<TraceEntry::HashRule>(^^TraceEntry::flags)
                  && keeps_field_out<TraceEntry::HashRule>(^^TraceEntry::grad_enabled));
    const TensorMeta tensor = matrix();
    const uint64_t base = guard_word_of(tensor);
    uint32_t num_flags = 0;
    for (uint32_t stored = 0; stored < 256; ++stored) {
        const uint8_t byte = ::fixy::narrow<uint8_t>(stored).expect("the loop ends below 256");
        for (OpFlags const& flags : OpFlags::from_stored_byte(byte).ok()) {
            num_flags += 2;
            CRUCIBLE_TEST_ASSERT(kTest, guard_word_of(tensor, flags) == base);
            CRUCIBLE_TEST_ASSERT(kTest, guard_word_of(tensor, flags.with_grad_enabled()) == base);
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, num_flags == 64);
    ::fixy::check::pass(kTest, "  each mode of an op and the guard word: PASSED ({} values)\n", num_flags);
}

// True when the two walks below and the check of the allocation give a value to each public field of a
// tensor.  A descriptor at the border of the process has a field of its name (crucible/TensorFields.h),
// or the field is one of the two facts of an allocation.
[[nodiscard]] consteval bool covers_each_field_of_a_tensor() {
    for (std::size_t place = 0; place < kFieldsOf<TensorMeta>.size(); ++place) {
        const std::meta::info field = kFieldsOf<TensorMeta>[place];
        if (field == ^^TensorMeta::data_ptr || field == ^^TensorMeta::storage_generation) continue;
        if (find_field_named<UncheckedTensorMeta>(field) == std::meta::info{}) return false;
    }
    return true;
}
static_assert(covers_each_field_of_a_tensor());

// The words that fold a tensor of an op.
enum class FoldedWord : uint8_t {
    hash_of_input,
    hash_of_output,
    guard_word,
    digest,
};
[[nodiscard]] ::fixy::TextView name_of(FoldedWord folded) {
    switch (folded) {
        case FoldedWord::hash_of_input:
            return "the content hash of an input";
        case FoldedWord::hash_of_output:
            return "the content hash of an output";
        case FoldedWord::guard_word:
            return "the guard word";
        case FoldedWord::digest:
            return "the digest past the limit";
        default:
            ::fixy::unreachable();
    }
}
[[nodiscard]] uint64_t word_of(FoldedWord folded, TensorMeta const& tensor) {
    switch (folded) {
        case FoldedWord::hash_of_input:
            return content_hash_of(tensor, matrix());
        case FoldedWord::hash_of_output:
            return content_hash_of(matrix(), tensor);
        case FoldedWord::guard_word:
            return guard_word_of(tensor);
        case FoldedWord::digest:
            return digest_of(tensor);
        default:
            ::fixy::unreachable();
    }
}

// Compares the word of each tensor that differs from the tensor of the fields in one bit of the
// field Field.  Own is the field of the descriptor in the process.
template <std::meta::info Field, std::meta::info Own>
void compare_field_of_a_tensor(Comparison& seen, UncheckedTensorMeta const& fields, FoldedWord folded) {
    const auto word_after = [&fields, folded](value_of_t<Field> const& other) noexcept {
        UncheckedTensorMeta changed = fields;
        write_public_field<Field>(changed, other);
        return decode_fields(changed).map([folded](TensorMeta tensor) noexcept { return word_of(folded, tensor); });
    };
    constexpr uint64_t left_out = Own == ^^TensorMeta::flags
                                    ? uint64_t{crucible::kTensorBitsLeftOut}
                                    : kBitsLeftOut<keeps_field_out<crucible::TensorHashRule>(Own)>;
    seen.compare_each_bit(::fixy::identifier_text(Field), read_public_field<Field>(fields), left_out, word_after);
}

// The values of one lane of a tensor that differ from a small one in one bit: the bits below the bound
// of a lane, and the sign bit.
constexpr uint32_t kValuesOfALane = 60;
static_assert(crucible::kMaxTensorDimExtent == (int64_t{1} << (kValuesOfALane - 1)) - 1);

// Each field of a tensor against one word that folds the tensor.
void test_each_field_of_a_tensor(FoldedWord folded) {
    const TensorMeta tensor = matrix();
    const uint64_t base = word_of(folded, tensor);
    Comparison seen{name_of(folded), base};
    visit_fields<UncheckedTensorMeta>([&]<std::meta::info Field>() {
        constexpr std::meta::info own = find_field_named<TensorMeta>(Field);
        if constexpr (own != std::meta::info{}) compare_field_of_a_tensor<Field, own>(seen, matrix_fields(), folded);
    });
    seen.finish("each field of a tensor");

    // A matrix has two lanes, so a tensor of the largest rank gives the values of each lane.
    const UncheckedTensorMeta wide = fields_of_each_lane();
    const TensorMeta wide_tensor = decode_fields(wide).expect("the fields of the wide tensor name a tensor");
    Comparison lanes{name_of(folded), word_of(folded, wide_tensor)};
    compare_field_of_a_tensor<^^UncheckedTensorMeta::sizes, ^^TensorMeta::sizes>(lanes, wide, folded);
    compare_field_of_a_tensor<^^UncheckedTensorMeta::strides, ^^TensorMeta::strides>(lanes, wide, folded);
    CRUCIBLE_TEST_ASSERT(kTest, lanes.num_values() == 2 * crucible::kMaxTensorNDim * kValuesOfALane);
    lanes.finish("each lane of a tensor");

    // The address of the data and the generation of the storage.
    static_assert(keeps_field_out<crucible::TensorHashRule>(^^TensorMeta::data_ptr)
                  && keeps_field_out<crucible::TensorHashRule>(^^TensorMeta::storage_generation));
    TensorMeta allocated = tensor;
    allocated.data_ptr = crucible::external_data_ptr(&allocated);
    CRUCIBLE_TEST_ASSERT(kTest, word_of(folded, allocated) == base);
    allocated.storage_generation = crucible::StorageGeneration::known(crucible::AllocationCount{7});
    CRUCIBLE_TEST_ASSERT(kTest, word_of(folded, allocated) == base);
}

// Each field of a scalar of a tail.  The value of a length folds, and the value of a data scalar
// is an input of the region, so it does not.
void test_each_field_of_a_tail() {
    const TensorMeta tensor = matrix();
    Comparison seen{"the content hash", content_hash_of(tensor, tensor)};
    visit_fields<ScalarTailSlot>([&]<std::meta::info Field>() {
        const auto word_after = [&tensor](value_of_t<Field> const& other) noexcept {
            ScalarTailSlot tail = kLength;
            write_public_field<Field>(tail, other);
            return ::fixy::some(content_hash_of(tensor, tensor, OpLinks{}, tail));
        };
        seen.compare_each_bit(::fixy::identifier_text(Field), read_public_field<Field>(kLength),
                              kBitsLeftOut<keeps_field_out<crucible::TailHashRule>(Field)>, word_after);
    });

    ScalarTailSlot data = kLength;
    data.role = crucible::TailRole::DATA;
    ScalarTailSlot other_data = data;
    other_data.value = 4;
    CRUCIBLE_TEST_ASSERT(kTest,
                         content_hash_of(tensor, tensor, {}, data) == content_hash_of(tensor, tensor, {}, other_data));
    seen.finish("each field of a tail");
}

// The source of each tensor moves the hash, and the number of its slot does not.
void test_sources_fold_and_slots_do_not() {
    const TensorMeta tensor = matrix();
    Comparison seen{"the content hash", content_hash_of(tensor, tensor)};
    visit_fields<OpLinks>([&]<std::meta::info Field>() {
        const auto word_after = [&tensor](value_of_t<Field> const& other) noexcept {
            OpLinks links{};
            write_public_field<Field>(links, other);
            return ::fixy::some(content_hash_of(tensor, tensor, links));
        };
        constexpr bool is_slot = Field == ^^OpLinks::input_slot || Field == ^^OpLinks::output_slot;
        seen.compare_each_bit(::fixy::identifier_text(Field), read_public_field<Field>(OpLinks{}),
                              kBitsLeftOut<is_slot>, word_after);
    });
    seen.finish("each source and slot");
}

}  // namespace

int main() {
    test_each_field_of_an_op();
    test_no_mode_moves_the_guard_word();
    test_each_field_of_a_tensor(FoldedWord::hash_of_input);
    test_each_field_of_a_tensor(FoldedWord::hash_of_output);
    test_each_field_of_a_tensor(FoldedWord::guard_word);
    test_each_field_of_a_tensor(FoldedWord::digest);
    test_each_field_of_a_tail();
    test_sources_fold_and_slots_do_not();
    ::fixy::check::pass(kTest, "test_content_hash_fields: 8 groups, all passed\n");
    return 0;
}

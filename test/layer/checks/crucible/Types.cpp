// The compile-time checks of crucible/Types.h.

#include <crucible/Types.h>
#include <foundation/Lifetime.h>
#include <foundation/reflect/EnumName.h>
#include <foundation/core/Array.h>
#include <foundation/reflect/EnumPins.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <string>
#include <string_view>
#include <type_traits>

namespace crucible {

static_assert(sizeof(ElementBytes) == sizeof(uint8_t), "ElementBytes must be layout-identical to uint8_t");

// Each storage format of the base has the ScalarType of its format, and the
// element of that ScalarType has the size of the storage type.  The ordinals
// of the foreign runtime stay.
static_assert(storage_scalar_type<::fixy::f16> == ScalarType::Half);
static_assert(storage_scalar_type<::fixy::bf16> == ScalarType::BFloat16);
static_assert(storage_scalar_type<::fixy::fp8_e4m3> == ScalarType::Float8_e4m3fn);
static_assert(storage_scalar_type<::fixy::fp8_e5m2> == ScalarType::Float8_e5m2);
static_assert(element_size(storage_scalar_type<::fixy::f16>).raw() == sizeof(::fixy::f16));
static_assert(element_size(storage_scalar_type<::fixy::bf16>).raw() == sizeof(::fixy::bf16));
static_assert(element_size(storage_scalar_type<::fixy::fp8_e4m3>).raw() == sizeof(::fixy::fp8_e4m3));
static_assert(element_size(storage_scalar_type<::fixy::fp8_e5m2>).raw() == sizeof(::fixy::fp8_e5m2));
// Only the undefined type has an element of zero bytes.  The fact holds for
// each enumerator, and each ScalarType of the product comes from an
// enumerator, enum_from or decode, so element_size checks nothing at run time.
[[nodiscard]] consteval bool has_each_defined_type_a_nonzero_size() noexcept {
    bool holds = true;
    ::foundation::reflect::for_each_enumerator_value<ScalarType>([&holds](ScalarType const type) noexcept {
        if ((type == ScalarType::Undefined) != element_size(type).is_zero()) holds = false;
    });
    return holds;
}
static_assert(has_each_defined_type_a_nonzero_size());
static_assert(static_cast<int>(ScalarType::Half) == 5 && static_cast<int>(ScalarType::BFloat16) == 15);
static_assert(static_cast<int>(ScalarType::Float8_e5m2) == 23 && static_cast<int>(ScalarType::Float8_e4m3fn) == 24);

// A device that its constructor builds has one index for the host, and a
// device of a different type keeps its index.
static_assert(TensorDevice{DeviceType::CPU, 0} == kHostDevice && TensorDevice{DeviceType::CPU, 0}.index() == -1);
static_assert(TensorDevice{DeviceType::CPU, 3} == kHostDevice && kHostDevice.type() == DeviceType::CPU);
static_assert(TensorDevice{DeviceType::CUDA, 0}.index() == 0 && TensorDevice{DeviceType::CUDA, -1}.index() == -1);
static_assert(!(TensorDevice{DeviceType::CUDA, 0} == TensorDevice{DeviceType::CUDA, 1}));

// No door of the language and no door of the base skips the constructor.
// The type is no aggregate, and the fixtures
// neg_tensor_device_designated_host_zero and neg_tensor_device_index_write
// show the refusals of an initializer list and of a write of a member.  The
// annotation refuses decode, the bit copy of the base and a lifetime start
// over bytes.  The type stays trivially copyable, because a DataAddress
// asks for that, so std::bit_cast and a byte copy of the C library still
// compile.  The quarantine refuses the two outside the base.
static_assert(!std::is_aggregate_v<TensorDevice>);
static_assert(!::foundation::core::BitValid<TensorDevice>);
static_assert(!::foundation::core::DecodableFrom<TensorDevice, std::uint16_t>);
static_assert(!::foundation::lifetime::ImplicitLifetimeThroughout<TensorDevice>);
static_assert(::foundation::core::DeviceIdentity<TensorDevice> && sizeof(TensorDevice) == 2);

namespace strong_word_walk {

// The public member function of the class with that name, or no reflection.
[[nodiscard]] consteval std::meta::info public_function_(std::meta::info type, std::string_view name) {
    for (const std::meta::info member : std::meta::members_of(type, std::meta::access_context::current())) {
        if (std::meta::is_function(member) && std::meta::has_identifier(member)
            && std::meta::identifier_of(member) == name) {
            return member;
        }
    }
    return {};
}

// A class of crucible/Types.h that CRUCIBLE_STRONG_ID or CRUCIBLE_STRONG_HASH
// writes: it builds from its word with from_raw and gives the word back with
// raw.  The walk reads the source file of each class, so a class that another
// header declares in this namespace does not count.
[[nodiscard]] consteval bool is_strong_word_(std::meta::info member) {
    if (!std::meta::is_type(member) || !std::meta::is_class_type(member) || !std::meta::is_complete_type(member)) {
        return false;
    }
    if (!std::string_view{std::meta::source_location_of(member).file_name()}.ends_with("crucible/Types.h")) {
        return false;
    }
    return public_function_(member, "from_raw") != std::meta::info{}
        && public_function_(member, "raw") != std::meta::info{};
}

// Each identifier and each hash of the header is exactly its word, so a
// stored array of them has no padding, and the Arena can copy one as bytes.
// The fault names the first class that fails, and it is empty when each
// class holds.  A walk that finds no class is a fault, so a change of the
// macros cannot empty the check.
[[nodiscard]] consteval std::string_view strong_word_fault_() {
    std::size_t found = 0;
    for (const std::meta::info member : std::meta::members_of(^^::crucible, std::meta::access_context::current())) {
        if (!is_strong_word_(member)) {
            continue;
        }
        ++found;
        const std::string name{std::meta::display_string_of(member)};
        const std::meta::info word = std::meta::return_type_of(public_function_(member, "raw"));
        if (std::meta::size_of(member) != std::meta::size_of(word)) {
            return std::define_static_string(name + " is not the size of its word.");
        }
        if (!std::meta::is_trivially_copyable_type(member)) {
            return std::define_static_string(name + " must be trivially copyable for Arena memcpy safety.");
        }
    }
    if (found == 0) {
        return "the walk found no class of CRUCIBLE_STRONG_ID or CRUCIBLE_STRONG_HASH in crucible/Types.h.";
    }
    return {};
}

}  // namespace strong_word_walk

static_assert(strong_word_walk::strong_word_fault_().empty(), strong_word_walk::strong_word_fault_());

CRUCIBLE_ASSERT_TRIVIALLY_RELOCATABLE(KernelCacheKey);

// The source of a storage takes the size of an op index.  Each case keeps its
// parts, the three cases differ, and the word of each one reads back.
static_assert(sizeof(StorageSource) == sizeof(OpIndex));
static_assert(StorageSource{}.bits() == 0 && StorageSource{}.output().is_none()
              && StorageSource{}.external().is_none());
static_assert(StorageSource::of_output(OpIndex{7}, 63).output()
              == ::fixy::some(OpOutput{.op = OpIndex{7}, .port = 63, .pad = {}}));
static_assert(StorageSource::of_output(OpIndex{7}, 63).external().is_none());
static_assert(StorageSource::of_external(ExternalStorage{7}).external() == ::fixy::some(ExternalStorage{7}));
static_assert(StorageSource::of_external(ExternalStorage{7}).output().is_none());
static_assert(!(StorageSource::of_output(OpIndex{0}, 0) == StorageSource::of_external(ExternalStorage{0})));
static_assert(!(StorageSource::of_output(OpIndex{0}, 0) == StorageSource{}));
static_assert(!(StorageSource::of_output(OpIndex{0}, 0) == StorageSource::of_output(OpIndex{0}, 1)));
static_assert(StorageSource::from_bits(StorageSource::of_output(OpIndex{7}, 63).bits())
              == ::fixy::some(StorageSource::of_output(OpIndex{7}, 63)));
static_assert(StorageSource::from_bits(StorageSource::of_external(ExternalStorage{7}).bits())
              == ::fixy::some(StorageSource::of_external(ExternalStorage{7})));
static_assert(StorageSource::from_bits(0) == ::fixy::some(StorageSource{}));
// The last op with its last port, and the last external storage.  Each one fills its
// fields, and the word of each one reads back.
inline constexpr OpOutput kLastOutput{
    .op = OpIndex{StorageSource::MOST_OPS - 1}, .port = StorageSource::MOST_PORTS - 1, .pad = {}};
inline constexpr ExternalStorage kLastExternal{StorageSource::MOST_EXTERNALS - 1};
static_assert(StorageSource::of_output(kLastOutput.op, kLastOutput.port).output() == ::fixy::some(kLastOutput));
static_assert(StorageSource::of_output(kLastOutput.op, kLastOutput.port).bits() == 0x7FFFFFFF);
static_assert(StorageSource::from_bits(0x7FFFFFFF)
              == ::fixy::some(StorageSource::of_output(kLastOutput.op, kLastOutput.port)));
static_assert(StorageSource::of_external(kLastExternal).external() == ::fixy::some(kLastExternal));
static_assert(StorageSource::of_external(kLastExternal).bits() == 0x80FFFFFF);
static_assert(StorageSource::from_bits(0x80FFFFFF) == ::fixy::some(StorageSource::of_external(kLastExternal)));
static_assert(StorageSource::MOST_OPS == 262144 && StorageSource::MOST_PORTS == 4096);
// No source has an index with no case, the case 3, or an external storage with
// a bit past its number.
static_assert(StorageSource::from_bits(7).is_none());
static_assert(StorageSource::from_bits(uint32_t{3} << 30).is_none());
static_assert(StorageSource::from_bits((uint32_t{2} << 30) | (uint32_t{1} << 24)).is_none());
static_assert(StorageSource::from_bits((uint32_t{2} << 30) | (uint32_t{1} << 29)).is_none());

// A new hash type with no family specialisation fails to instantiate these,
// and a hash that changes family fails the one that names it.
static_assert(IsFamilyA<SchemaHash>, "SchemaHash must be persistent: an operation's identity is compared "
                                     "across processes.");
static_assert(IsFamilyA<ShapeHash>, "ShapeHash must be persistent: tensor geometry is compared bit for bit "
                                    "across a replay.");
static_assert(IsFamilyA<ScopeHash>, "ScopeHash must be persistent: a module path identity is stored.");
static_assert(IsFamilyA<CallsiteHash>, "CallsiteHash must be persistent: a source-location identity is "
                                       "pinned in stored expectations.");
static_assert(IsFamilyA<ContentHash>, "ContentHash must be persistent: a region's structural identity keys "
                                      "stored objects and compiled kernels.");
static_assert(IsFamilyA<MerkleHash>, "MerkleHash must be persistent: a subtree identity is stored and "
                                     "compared across vendors.");
static_assert(IsFamilyA<RecipeHash>, "RecipeHash must be persistent: a numerical recipe's identity is "
                                     "shared between installations.");
static_assert(IsFamilyA<RowHash>, "RowHash must be persistent: an effect row's identity is half of a "
                                  "compiled-kernel lookup key.");

// The two families are disjoint.
static_assert(!IsFamilyB<ContentHash>, "a persistent hash must not also be process-local: the separation "
                                       "of the two families is what makes either safe.");

static_assert(sizeof(KernelCacheKey) == 16, "KernelCacheKey must be exactly two 64-bit hashes with no padding.");
static_assert(alignof(KernelCacheKey) == 8, "KernelCacheKey must be 8-byte aligned to stay compatible with a "
                                            "paired atomic on the supported architectures.");

// The three cases of a storage generation are three sets of words.  A count of
// zero and a count of 2^31 give a known generation, and the period of an
// unknown generation is part of its word.
static_assert(!StorageGeneration{}.is_known() && !StorageGeneration{}.is_unknown() && StorageGeneration{}.raw() == 0);
static_assert(StorageGeneration::known(AllocationCount{0}).is_known());
static_assert(StorageGeneration::known(AllocationCount{0}) == StorageGeneration::known(AllocationCount{1}));
static_assert(StorageGeneration::known(AllocationCount{uint32_t{1} << 31}).is_known());
static_assert(StorageGeneration::known(AllocationCount{0xFFFFFFFFU}).is_known());
static_assert(StorageGeneration::unknown(AllocatorEpoch{0}).is_unknown());
static_assert(!StorageGeneration::unknown(AllocatorEpoch{7}).is_known());
static_assert(StorageGeneration::unknown(AllocatorEpoch{1}) != StorageGeneration::unknown(AllocatorEpoch{2}));
static_assert(StorageGeneration::unknown(AllocatorEpoch{1}) != StorageGeneration::known(AllocationCount{1}));
static_assert(StorageGeneration::unknown(AllocatorEpoch{0}) != StorageGeneration{});

// The door of the data slots from a word refuses a bit past the five inline
// slots, and the door of the kinds refuses the bit above the data slots.  Each
// other word comes back as it went in.
static_assert(DataSlots::from_bits(uint8_t{0x20}).is_none() && DataSlots::from_bits(uint8_t{0x80}).is_none());
static_assert(DataSlots::from_bits(uint8_t{0x1F}).expect("five bits").bits() == 0x1F);
static_assert(ScalarSlotKinds::from_bits(uint16_t{0x8000}).is_none());
static_assert(ScalarSlotKinds::from_bits(uint16_t{0x7FFF}).expect("fifteen bits").bits() == 0x7FFF);
static_assert(sizeof(ScalarSlotKinds) == 2 && std::is_trivially_copyable_v<ScalarSlotKinds>);
static_assert(ScalarSlotKinds::of(uint16_t{0x3FF}, DataSlots{}).bits() == 0x3FF
              && ScalarSlotKinds::of(uint16_t{0xFFFF}, DataSlots{}).tags() == 0x3FF);

// A slot of an op is an Index<5> in its role, and a slot at a position past
// the inline slots does not exist.
static_assert(scalar_slot_at(4).is_some() && scalar_slot_at(5).is_none());
static_assert(!std::is_convertible_v<::fixy::Index<kScalarSlots>, ScalarSlot>);
static_assert(sizeof(ScalarSlot) == sizeof(::fixy::Index<kScalarSlots>));

// The trace, the CDAG and the content hash hold the values of these enums,
// so each value is a format.  A value pin holds each value and lets a rename
// pass.
namespace types_pins {
namespace fr = ::foundation::reflect;

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<ScalarType>, 21>{
    {ScalarType::Byte, 0},
    {ScalarType::Char, 1},
    {ScalarType::Short, 2},
    {ScalarType::Int, 3},
    {ScalarType::Long, 4},
    {ScalarType::Half, 5},
    {ScalarType::Float, 6},
    {ScalarType::Double, 7},
    {ScalarType::ComplexHalf, 8},
    {ScalarType::ComplexFloat, 9},
    {ScalarType::ComplexDouble, 10},
    {ScalarType::Bool, 11},
    {ScalarType::BFloat16, 15},
    {ScalarType::Float8_e5m2, 23},
    {ScalarType::Float8_e4m3fn, 24},
    {ScalarType::Float8_e5m2fnuz, 25},
    {ScalarType::Float8_e4m3fnuz, 26},
    {ScalarType::Float8_e8m0fnu, 44},
    {ScalarType::Float4_e2m1fn_x2, 45},
    {ScalarType::Float8_e5m3fnu, 47},
    {ScalarType::Undefined, -1},
}));

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<DeviceType>, 8>{
    {DeviceType::CPU, 0},
    {DeviceType::CUDA, 1},
    {DeviceType::MKLDNN, 2},
    {DeviceType::HIP, 6},
    {DeviceType::XLA, 9},
    {DeviceType::MPS, 13},
    {DeviceType::Meta, 14},
    {DeviceType::PrivateUse1, 20},
}));

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<Layout>, 6>{
    {Layout::Strided, 0},
    {Layout::Sparse, 1},
    {Layout::SparseCsr, 2},
    {Layout::SparseCsc, 3},
    {Layout::SparseBsr, 4},
    {Layout::SparseBsc, 5},
}));

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<TrainingPhase>, 4>{
    {TrainingPhase::FORWARD, 0},
    {TrainingPhase::BACKWARD, 1},
    {TrainingPhase::OPTIMIZER, 2},
    {TrainingPhase::OTHER, 3},
}));

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<EntryMarks>, 4>{
    {EntryMarks::none, 0},
    {EntryMarks::forward, 1},
    {EntryMarks::iteration, 2},
    {EntryMarks::forward_and_iteration, 3},
}));

// The marks and the iteration that stays out change apart in the one word, and each of them alone makes the
// word not clear.
consteval bool keeps_marks_and_left_out_apart() {
    PendingEntry entry{};
    const bool starts_clear = entry.is_clear() && !entry.is_left_out() && entry.marks() == EntryMarks::none;
    entry.leave_out();
    const bool is_out = !entry.is_clear() && entry.is_left_out() && entry.marks() == EntryMarks::none;
    entry.add(EntryMarks::iteration);
    entry.add(EntryMarks::forward);
    const bool has_both = entry.is_left_out() && entry.marks() == EntryMarks::forward_and_iteration;
    entry.remove(EntryMarks::forward);
    entry.take_in();
    const bool has_one = !entry.is_clear() && !entry.is_left_out() && entry.marks() == EntryMarks::iteration;
    entry.remove(EntryMarks::iteration);
    return starts_clear && is_out && has_both && has_one && entry.is_clear();
}
static_assert(keeps_marks_and_left_out_apart());
static_assert(sizeof(PendingEntry) == 1);
static_assert(holds_marks(EntryMarks::forward_and_iteration, EntryMarks::iteration)
              && !holds_marks(EntryMarks::forward, EntryMarks::iteration));

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<ScalarType2>, 4>{
    {ScalarType2::INT, 0},
    {ScalarType2::FLOAT, 1},
    {ScalarType2::BOOL, 2},
    {ScalarType2::NONE, 3},
}));

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<ScalarRole>, 2>{
    {ScalarRole::STRUCTURAL, 0},
    {ScalarRole::DATA, 1},
}));

}  // namespace types_pins

}  // namespace crucible

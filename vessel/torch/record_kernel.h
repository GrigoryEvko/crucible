#pragma once

// record_kernel.h — one unboxed recording kernel per ATen operator, plus the
// ATen-to-Crucible metadata bridge both recording paths share.
//
// Why an unboxed kernel
//
// The boxed fallback in crucible_fallback.cpp catches every operator through
// one handler, and pays for the reach: the dispatcher builds an IValue stack,
// the handler walks it asking each element what it is, and the schema hash
// comes from a thread-local cache keyed on the operator handle. A kernel
// registered for one operator receives its arguments in their declared C++
// types. The walk becomes a fold the compiler unrolls, the type questions are
// answered at compile time, and the schema hash is a constant from
// aten_op_table.h.
//
// A per-operator kernel takes precedence over a fallback. Registering one
// moves that operator to this path and changes nothing else, because both
// paths build the same TraceRing::Entry from the bridge functions below.
//
// Where the signature comes from
//
// decltype(Op::call) is the function type of the declared call: the result
// and the parameter types. A partial specialization takes it apart into a
// parameter pack, which is the pack the kernel declares and the pack the
// dispatcher calls it with.
//
// Three agreements
//
//   1. The declared signature equals Op::schema, the typedef PyTorch's own
//      generator writes. Catches a fork whose call and schema drift apart.
//   2. The parameter count equals the table's arity. Catches a table built
//      against a different revision of the fork than this build compiles.
//   3. The tensor and tensor-list masks computed from the C++ parameter types
//      equal the masks the generator computed from the schema string. Two
//      readings of one argument list must name the same positions. Measured
//      over all operators of PyTorch 2.16.0: zero disagreements.
//
// Cost of an include
//
// Each of the 96 shards of register.cpp parses this header and each header
// below it, and the largest shard is close to the limit of a compile
// (vessel/torch/CMakeLists.txt gives the numbers).  So this header includes
// only what a kernel inlines.  A body that a kernel calls goes to
// record_families.cpp, when it needs a family, or to crucible_fallback.cpp.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Tagged.h>
#include <foundation/Quarantine.h>
#include <foundation/core/WindowStack.h>

#include <crucible/CKernel.h>
#include <crucible/SchemaTable.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <crucible/VigilRecorder.h>

#include <c10/core/CrucibleState.h>

#include <ATen/core/Tensor.h>
#include <ATen/core/dispatch/Dispatcher.h>
#include <torch/csrc/autograd/function.h>
#include <torch/csrc/autograd/variable.h>
#include <torch/library.h>

#include "aten_op_table.h"
#include "entry_slots.h"
#include "storage_generation.h"
#include "tensor_kind.h"
#include "vessel_api_typed.h"
#include "vigil_slots.h"

#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace crucible::vessel {

// =====================================================================
// FNV-1a over bytes
//
// The step and the fold over a text are in entry_slots.h, with the list of
// the structural scalars that keys on the schema hash.
// =====================================================================

// The default seed starts a fresh fold. Passing a previous result continues
// one, which is how the shape hash chains across several tensors.
// Complexity: O(n) in the bytes.
[[nodiscard]] inline uint64_t fnv1a_bytes(::fixy::View<std::byte const> bytes,
                                          uint64_t accumulator = kFnvOffset) noexcept {
    for (const std::byte byte : bytes)
        accumulator = fnv1a_step(accumulator, static_cast<uint8_t>(byte));
    return accumulator;
}

// =====================================================================
// What one operation contributes to a trace entry
//
// The metadata limit, the scalar slots and the overflow digest live in
// entry_slots.h, which holds no PyTorch type.  The counts of the records are
// an OpRecordCounts of crucible/ValidatedOp.h.
// =====================================================================

// =====================================================================
// Tensor metadata
//
// Fills all 176 bytes of crucible::TensorMeta from an at::Tensor. Shared with
// the boxed fallback: a trace whose entries were filled by two spellings of
// this would have a content hash that depends on which path recorded it.
//
// The result is false when the meta cannot describe the tensor:
//
//   - the tensor is of a kind that the record path does not read
//     (tensor_kind.h), such as a nested, a symbolic or a functorch tensor.
//     The refusal counts under the kind.  The meta is then the zero meta
//   - a size or a stride is more than kMaxTensorDimExtent.  The meta is then
//     the zero meta
//   - the element type or the device names no crucible enumerator.  Each such
//     field then holds its default.
//
// The caller then records nothing for the operation, and the operation runs
// eagerly.  The rank and the extents come from PyTorch, so this function is
// the boundary check of the record path for them.  It holds the claims of
// decode_tensor_meta of crucible/TensorMeta.h for the rank and the extents.
// Each test is one compare, once for each tensor or each dimension.
//
// The function reads the tensor through SupportedTensor, the proof that each
// read takes the plain path of c10::TensorImpl, so it is in an ABI region.
// =====================================================================

// Whether each meta of a record describes its tensor.
enum class TensorDescription : unsigned char {
    described,
    // fill_meta refused one of the tensors, or the host gave no memory for the
    // records of a wide op.  The operation then stays out of the trace.
    refused,
    // A tensor found no seat in the frame, so the run of the operation holds
    // each of its records (crucible/OpRecords.h).
    wide,
};

// The answer of fill_meta for a tensor that a meta cannot describe: the zero
// meta, and false.
[[nodiscard]] CRUCIBLE_COLD inline bool refuse_tensor_meta(crucible::TensorMeta& meta) noexcept {
    meta = {};
    return false;
}

// The meta of a wrapped number, after fill_zeroed_meta wrote it: no data
// address and no storage generation.  Gives false for a wrapped number of no
// tag of a scalar slot (is_slot_wrapped_number), whose meta it clears.  Out of
// line, so fill_meta of each other tensor keeps one test of a bit.
[[nodiscard]] CRUCIBLE_COLD inline bool describe_wrapped_number(crucible::TensorMeta& meta) noexcept {
    const bool has_slot_tag = meta.dtype == crucible::ScalarType::Double || meta.dtype == crucible::ScalarType::Long
                           || meta.dtype == crucible::ScalarType::Bool;
    if (!has_slot_tag) return refuse_tensor_meta(meta);
    meta.data_ptr = {};
    meta.storage_generation = {};
    return true;
}

// The body of fill_meta, for a meta that holds zero in each byte: it writes
// the fields of a tensor of a supported kind, and gives false for a tensor
// that a meta cannot describe.  It reads the tensor through the functions of
// the region below, so it names no type of PyTorch, and its body follows the
// region.  It runs one time for each tensor of a recorded op, so it is
// flat: each unit puts the same calls inline, and the copy that the link keeps
// does not depend on the other code of its unit.  The proof comes by value, so
// it passes in two registers, and no caller writes it to its frame.  noclone
// keeps GCC from a private clone with other parameters in each unit, so each
// kernel of the library calls one copy.  Linear in the rank.
[[nodiscard, gnu::noclone]] CRUCIBLE_FLATTEN inline bool fill_zeroed_meta(crucible::TensorMeta& meta,
                                                                          SupportedTensor tensor) noexcept;

// =====================================================================
// The classes of the autograd nodes
//
// A tensor with a gradient history gives its meta the hash of the class of its
// node.  Node::name of PyTorch gives a text by value, so a long name takes a
// block of the heap, and the name of a node of a Python function takes the GIL.
// The record does neither.  It asks the C++ class of the node for its name, whose
// characters live as long as the library of the class, and a table of the process
// keeps the hash of each class.  Each node of a Python function has one class.
//
// The address of the class is only the key of the table.  The hash folds the
// characters of the name, so each run gives a class one hash, and two exports of
// one computation give the same bytes (encode_trace_meta of
// crucible/TraceLoader.h).
//
// The address names one class only while the library of the class stays loaded.
// When a program unloads a library with node classes of its own and loads another
// one, a class can stand at the address of an earlier class.  Its nodes then get
// the hash of the earlier class.  No guard, no content hash and no replay reads
// TensorMeta::grad_fn_hash.  A reader of it must first close this case.
//
// Threads
//   Each thread reads and fills the table with no lock.  A slot gets its class one
//   time.  A thread claims an empty slot with an exchange, writes the hash, and
//   then stores the key with release order.  A reader that finds its key with an
//   acquire load reads that hash.  A claimed slot holds the address of the table,
//   which names no class, so a reader passes it.
// =====================================================================

struct NodeClassSlot {
    ::fixy::Atomic<::fixy::AddressKey> key{::fixy::AddressKey::of_null()};
    ::fixy::Atomic<uint64_t> hash{uint64_t{0}};
};

// PyTorch generates about 720 classes of nodes, and a program meets some of them.
inline constexpr std::size_t kNodeClassSlots = 1024;
// The most slots that a lookup reads, from the home slot of a class on.
inline constexpr uint64_t kNodeClassProbes = 8;

// The table of the process: constinit, so no access waits for an initializer.
CRUCIBLE_PROCESS_WIDE inline constinit ::fixy::FixedArray<NodeClassSlot, kNodeClassSlots> node_class_slots{};

// The slot of a probe from the home slot of a class.  The mask keeps it below
// kNodeClassSlots, so the optimizer removes the check.
[[nodiscard]] CRUCIBLE_INLINE ::fixy::Index<kNodeClassSlots> node_class_slot_at(::fixy::AddressKey const& node_class,
                                                                                uint64_t probe) noexcept {
    return ::fixy::Index<kNodeClassSlots>::check((node_class.hash() + probe) & (kNodeClassSlots - 1))
        .expect("a masked probe is below kNodeClassSlots");
}

// The most characters of the name of a class that the record reads.
inline constexpr ::fixy::ElementCount kNodeClassNameBound{4096};

// The hash of the name of a class, never 0, which means no node.  A name past the
// bound has the hash of an empty name.  O(n) in the characters.
[[nodiscard]] inline uint64_t fold_class_name(::fixy::ForeignCText const& read) noexcept {
    const uint64_t fold = read.match(
        [](::fixy::Option<::fixy::ForeignText> const& name) noexcept {
            return name.match([](::fixy::ForeignText const& text) noexcept { return fnv1a_text(text.characters()); },
                              [] noexcept { return kFnvOffset; });
        },
        [](::fixy::ForeignCTextRefusal) noexcept { return kFnvOffset; });
    return fold == 0 ? kFnvOffset : fold;
}

// The hash of a class that its home slot does not hold.  read_name reads the name
// of the class.  The call keeps the hash in the first empty slot of the window, and
// a window with no empty slot keeps nothing.  Cold: a program meets a class for
// the first time one time.  O(kNodeClassProbes), and the fold of the name.
template <class ReadName>
[[nodiscard]] CRUCIBLE_COLD uint64_t find_node_class_hash(::fixy::AddressKey const& node_class,
                                                          ReadName const& read_name) noexcept {
    for (uint64_t probe = 0; probe < kNodeClassProbes; ++probe) {
        const ::fixy::Index<kNodeClassSlots> at = node_class_slot_at(node_class, probe);
        const ::fixy::AddressKey held = node_class_slots.at(at).key.load_acquire();
        if (held == node_class) return node_class_slots.at(at).hash.load_acquire();
        if (held == ::fixy::AddressKey::of_null()) {
            const uint64_t hash = fold_class_name(read_name());
            node_class_slots.with_element(at, [&node_class, hash](NodeClassSlot& slot) noexcept {
                const ::fixy::AddressKey claimed = ::fixy::mint_address_key(&node_class_slots);
                if (slot.key.cas_acq_rel(::fixy::AddressKey::of_null(), claimed).is_err()) return;
                slot.hash.store_release(hash);
                slot.key.store_release(node_class);
            });
            return hash;
        }
    }
    return fold_class_name(read_name());
}

// The hash of a class, whose name read_name reads on the first use of the class.
// The fast path is the hash of the address and the two loads of the home slot.
template <class ReadName>
[[nodiscard]] CRUCIBLE_INLINE uint64_t hash_node_class(::fixy::AddressKey const& node_class,
                                                       ReadName const& read_name) noexcept {
    const NodeClassSlot& home = node_class_slots.at(node_class_slot_at(node_class, 0));
    if (home.key.load_acquire() == node_class) [[likely]]
        return home.hash.load_acquire();
    return find_node_class_hash(node_class, read_name);
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[fill-meta-reads]: fill_meta reads a tensor through the API of PyTorch")
// The reads of fill_zeroed_meta that name a type of PyTorch, each into an
// own value.  Each read goes through SupportedTensor, so no read throws,
// calls Python or changes the tensor.

// The element type of the tensor, or none for an element type that crucible
// does not name, such as a narrow integer width or a newer FP8 variant.
// Undefined is the one deliberate divergence of the element types, and it
// maps by name.
[[nodiscard]] inline ::fixy::Option<crucible::ScalarType> dtype_of(SupportedTensor const& tensor) noexcept {
    // A c10 enumeration enters the meta only through its decoder in
    // vessel_api_typed.h, which takes the c10 ordinal as an int8_t.  The
    // decoder compares the ordinal with the enumerators that crucible names,
    // and gives no value for each other ordinal.  The asserts below make the
    // ordinal exact: each c10 enumeration has the underlying type int8_t, so
    // std::to_underlying narrows nothing.
    //
    // Every mirrored ordinal is checked one by one. A single sampled ordinal
    // witnesses one lane of the invariant, not the invariant, and the per-type
    // message names the type that drifted.
    static_assert(std::is_same_v<std::underlying_type_t<c10::ScalarType>, int8_t>);
    static_assert(std::is_same_v<std::underlying_type_t<c10::DeviceType>, int8_t>);
    static_assert(std::is_same_v<std::underlying_type_t<c10::Layout>, int8_t>);

#define CRUCIBLE_MIRROR_SCALAR(name)                                                                             \
    static_assert(static_cast<int8_t>(c10::ScalarType::name) == static_cast<int8_t>(crucible::ScalarType::name), \
                  "c10::ScalarType::" #name " ordinal drifted from the crucible mirror")
    CRUCIBLE_MIRROR_SCALAR(Byte);
    CRUCIBLE_MIRROR_SCALAR(Char);
    CRUCIBLE_MIRROR_SCALAR(Short);
    CRUCIBLE_MIRROR_SCALAR(Int);
    CRUCIBLE_MIRROR_SCALAR(Long);
    CRUCIBLE_MIRROR_SCALAR(Half);
    CRUCIBLE_MIRROR_SCALAR(Float);
    CRUCIBLE_MIRROR_SCALAR(Double);
    CRUCIBLE_MIRROR_SCALAR(ComplexHalf);
    CRUCIBLE_MIRROR_SCALAR(ComplexFloat);
    CRUCIBLE_MIRROR_SCALAR(ComplexDouble);
    CRUCIBLE_MIRROR_SCALAR(Bool);
    CRUCIBLE_MIRROR_SCALAR(BFloat16);
    CRUCIBLE_MIRROR_SCALAR(Float8_e5m2);
    CRUCIBLE_MIRROR_SCALAR(Float8_e4m3fn);
    CRUCIBLE_MIRROR_SCALAR(Float8_e5m2fnuz);
    CRUCIBLE_MIRROR_SCALAR(Float8_e4m3fnuz);
    CRUCIBLE_MIRROR_SCALAR(Float8_e8m0fnu);
    CRUCIBLE_MIRROR_SCALAR(Float4_e2m1fn_x2);
    CRUCIBLE_MIRROR_SCALAR(Float8_e5m3fnu);
#undef CRUCIBLE_MIRROR_SCALAR

    // c10 appends Undefined after the last scalar type, at a large positive
    // ordinal; Crucible uses -1 so that "no dtype" sorts outside the value
    // range. The asserts below pin the divergence and the property that makes
    // the explicit map total: every c10 ordinal is non-negative, so -1 cannot
    // collide with one.
    static_assert(static_cast<int8_t>(crucible::ScalarType::Undefined) < 0,
                  "the crucible Undefined sentinel must stay negative so it cannot alias a c10 ordinal");
    static_assert(static_cast<int16_t>(c10::ScalarType::Undefined) >= 0,
                  "c10 scalar ordinals must stay non-negative for the sentinel to be disjoint");
    static_assert(static_cast<int16_t>(c10::ScalarType::Undefined)
                      != static_cast<int16_t>(crucible::ScalarType::Undefined),
                  "if c10 ever adopts -1 for Undefined, drop the explicit map below");

#define CRUCIBLE_MIRROR_DEVICE(name)                                                                             \
    static_assert(static_cast<int8_t>(c10::DeviceType::name) == static_cast<int8_t>(crucible::DeviceType::name), \
                  "c10::DeviceType::" #name " ordinal drifted from the crucible mirror")
    CRUCIBLE_MIRROR_DEVICE(CPU);
    CRUCIBLE_MIRROR_DEVICE(CUDA);
    CRUCIBLE_MIRROR_DEVICE(MKLDNN);
    CRUCIBLE_MIRROR_DEVICE(HIP);
    CRUCIBLE_MIRROR_DEVICE(XLA);
    CRUCIBLE_MIRROR_DEVICE(MPS);
    CRUCIBLE_MIRROR_DEVICE(Meta);
    CRUCIBLE_MIRROR_DEVICE(PrivateUse1);
#undef CRUCIBLE_MIRROR_DEVICE

    // crucible::Layout does not mirror c10 from SparseCsc on.  C10Layout holds
    // the c10 ordinals, and decode_c10_layout maps them by name.
#define CRUCIBLE_MIRROR_LAYOUT(name)                                                              \
    static_assert(static_cast<int8_t>(c10::Layout::name) == static_cast<int8_t>(C10Layout::name), \
                  "c10::Layout::" #name " ordinal drifted from C10Layout")
    CRUCIBLE_MIRROR_LAYOUT(Strided);
    CRUCIBLE_MIRROR_LAYOUT(Sparse);
    CRUCIBLE_MIRROR_LAYOUT(SparseCsr);
    CRUCIBLE_MIRROR_LAYOUT(Mkldnn);
    CRUCIBLE_MIRROR_LAYOUT(SparseCsc);
    CRUCIBLE_MIRROR_LAYOUT(SparseBsr);
    CRUCIBLE_MIRROR_LAYOUT(SparseBsc);
    CRUCIBLE_MIRROR_LAYOUT(Jagged);
#undef CRUCIBLE_MIRROR_LAYOUT

    return tensor.scalar_type() == c10::ScalarType::Undefined
             ? ::fixy::Option<crucible::ScalarType>::some(crucible::ScalarType::Undefined)
             : decode_c10_scalar_type(std::to_underlying(tensor.scalar_type()));
}

// The device type of the tensor, or none for a device that crucible does not
// name.
[[nodiscard]] inline ::fixy::Option<crucible::DeviceType> device_type_of(SupportedTensor const& tensor) noexcept {
    return decode_c10_device_type(std::to_underlying(tensor.device().type()));
}

// The index of the device of the tensor, or -1 for a device with no index.
// c10::DeviceIndex is already int8_t (c10/core/Device.h).
[[nodiscard]] inline int8_t device_index_of(SupportedTensor const& tensor) noexcept {
    return tensor.device().has_index() ? tensor.device().index() : int8_t{-1};
}

// The storage address of the tensor.  It crosses the ATen boundary here, so
// it enters as source::External: hashed and compared as an opaque cookie,
// never dereferenced, until some later validator retags it.  The read never
// materializes the storage.
[[nodiscard]] inline auto data_ptr_of(SupportedTensor const& tensor) noexcept {
    return ::crucible::external_data_ptr(tensor.data_address());
}

// True when the data of the tensor starts past the base of its storage: a
// view with no autograd metadata.  A supported tensor has a storage.
[[nodiscard]] inline bool is_past_storage_base(SupportedTensor const& tensor) noexcept {
    return tensor.storage_base() != nullptr && tensor.data_address() != tensor.storage_base();
}

// The generation of the data block of the storage of the tensor
// (storage_generation.h), on each device and from each allocator.
[[nodiscard]] inline crucible::StorageGeneration storage_generation_of(SupportedTensor const& tensor) noexcept {
    return generation_of(tensor.storage_impl());
}

// The version counter of the tensor.  c10's version counter is already
// uint32_t (TensorImpl.h), so a mask-and-narrow would be a useless cast.  The
// assert pins the width: a future c10 that widens it fails the build rather
// than truncating a version into a false match.
[[nodiscard]] inline uint32_t version_of(SupportedTensor const& tensor) noexcept {
    static_assert(std::is_same_v<decltype(std::declval<c10::VariableVersion const&>().current_version()), uint32_t>,
                  "c10 version counter width drifted — re-check the TensorMeta.version narrowing");
    return tensor.version();
}

// What the autograd metadata of a tensor tells its meta.
struct AutogradFacts {
    // The tensor has autograd metadata, so the three fields below hold.
    bool has_autograd = false;
    bool has_grad_fn = false;
    bool is_view = false;
    uint8_t output_nr = 0;
    crucible::GradFnHash grad_fn_hash{};
};

// The hash of the C++ class of a node (the classes of the autograd nodes).
[[nodiscard]] CRUCIBLE_INLINE crucible::GradFnHash node_class_hash_of(torch::autograd::Node const& node) noexcept {
    std::type_info const& type = typeid(node);
    return ::crucible::grad_fn_hash(hash_node_class(::fixy::mint_address_key(&type), [&type]() noexcept {
        return ::fixy::mint_foreign_c_text(type.name(), kNodeClassNameBound);
    }));
}

// The autograd facts of the tensor.  The hash of the class of the autograd
// node belongs to one build of PyTorch, so it carries hash_family::FamilyB and
// must never key anything that outlives the run.  The autograd is_view_ flag
// catches expand, as_strided and narrow, which share a storage base at
// offset zero.
[[nodiscard]] inline AutogradFacts autograd_facts_of(SupportedTensor const& tensor) noexcept {
    torch::autograd::AutogradMeta const* const autograd = tensor.autograd_meta();
    if (autograd == nullptr) return AutogradFacts{};
    torch::autograd::Node* const node = tensor.grad_fn();
    if (node == nullptr)
        return AutogradFacts{.has_autograd = true,
                             .has_grad_fn = false,
                             .is_view = autograd->is_view_,
                             .output_nr = static_cast<uint8_t>(autograd->output_nr_ & 0xFF),
                             .grad_fn_hash = {}};
    return AutogradFacts{.has_autograd = true,
                         .has_grad_fn = true,
                         .is_view = autograd->is_view_,
                         .output_nr = static_cast<uint8_t>(autograd->output_nr_ & 0xFF),
                         .grad_fn_hash = node_class_hash_of(*node)};
}

// True for a wrapped number of a tag of the scalar slots: a Python number
// that PyTorch wraps into a CPU tensor of rank zero, of the element type
// double, long or bool.  PyTorch gives a complex number the element type
// complex double, which no tag of a scalar slot holds.
[[nodiscard]] inline bool is_slot_wrapped_number(SupportedTensor const& tensor) noexcept {
    const c10::ScalarType type = tensor.scalar_type();
    return type == c10::ScalarType::Double || type == c10::ScalarType::Long || type == c10::ScalarType::Bool;
}

// The answer of fill_meta for a tensor of a kind that the record path does
// not read: one count under the kind, then the zero meta and false.
[[nodiscard]] CRUCIBLE_COLD inline bool refuse_tensor_kind(crucible::TensorMeta& meta, TensorKind kind) noexcept {
    count_tensor_refusal(kind);
    return refuse_tensor_meta(meta);
}

// Writes the meta of the tensor into meta, each byte of it, and gives false
// for a tensor that a meta cannot describe.  The proof of the tensor comes
// first: a tensor of a kind that the record path does not read gives false,
// and its refusal counts under its kind (tensor_kind.h).
//
// A wrapped number is a value and no memory (ScalarRole of crucible/Types.h).
// Its meta keeps the rank zero and the element type, with no data address and
// no storage generation, so the memory plan gives it no slot, and the
// extraction records its value as a data scalar (push_wrapped_number).
// CrucibleMode writes the same meta (_fill_number_meta of crucible_mode.py).
// A wrapped number of another element type has no tag of a scalar slot, so
// fill_meta refuses it: a replay of its op would have no value to bind.  Each
// call site keeps the zero fill and the test of the kind in line.
[[nodiscard]] CRUCIBLE_INLINE bool fill_meta(crucible::TensorMeta& meta, const at::Tensor& tensor) noexcept {
    meta = {};  // zero-init (InitSafe -- NSDMI defaults)
    return mint_supported_tensor(tensor).match(
        [&meta](SupportedTensor supported) noexcept {
            const bool is_wrapped_number = supported.is_wrapped_number();
            const bool is_described = fill_zeroed_meta(meta, std::move(supported));
            if (is_wrapped_number) [[unlikely]]
                return describe_wrapped_number(meta) && is_described;
            return is_described;
        },
        [&meta](TensorKind kind) noexcept { return refuse_tensor_kind(meta, kind); });
}

// Pushes the value of a wrapped number as a data scalar, at the position of
// its argument in the schema, as CrucibleMode pushes the Python number.  An
// operator whose scalars cannot overflow keeps only the inline slots, so a
// value past them refuses the operation, and no value is lost.  An operator
// that can overflow puts a value past the inline slots into its tail, or
// folds it into its digest past the tail (ScalarArgs<true> of entry_slots.h).
// fill_meta refused each wrapped number of another element type, so the push
// gives it no slot.  A tensor that the mint refuses gives no slot either, and
// fill_meta counted its refusal.  The tensor is on the host, so the read of
// its one element is a load.
template <bool MayOverflow>
CRUCIBLE_COLD void push_wrapped_number(ScalarArgs<MayOverflow>& scalars, TensorDescription& description,
                                       const at::Tensor& tensor) noexcept {
    mint_supported_tensor(tensor).match(
        [&scalars, &description](SupportedTensor supported) noexcept {
            if (!supported.is_wrapped_number() || !is_slot_wrapped_number(supported)) [[unlikely]] {
                description = TensorDescription::refused;
                return;
            }
            if constexpr (!MayOverflow) {
                if (scalars.inline_scalars.stored == ScalarArgs<false>::kCapacity) [[unlikely]] {
                    description = TensorDescription::refused;
                    return;
                }
            }
            const c10::ScalarType type = supported.scalar_type();
            if (type == c10::ScalarType::Double) {
                scalars.push(::fixy::bit_cast<int64_t>(supported.wrapped_value<double>()), crucible::ScalarType2::FLOAT,
                             crucible::ScalarRole::DATA);
            } else if (type == c10::ScalarType::Long) {
                scalars.push(supported.wrapped_value<int64_t>(), crucible::ScalarType2::INT,
                             crucible::ScalarRole::DATA);
            } else {
                scalars.push(supported.wrapped_value<bool>() ? 1 : 0, crucible::ScalarType2::BOOL,
                             crucible::ScalarRole::DATA);
            }
        },
        [&description](TensorKind) noexcept { description = TensorDescription::refused; });
}

// The meta of the tensor as a value.  For a tensor that a meta cannot
// describe, the function sets description to refused, and it leaves
// description as it is for each other tensor.  A tensor of a kind that the
// record path does not read counts its refusal under its kind.  The value
// door of a slot (build_at of FixedArray) builds the slot from this result in
// its place, so the call writes the meta straight into the slot.  The
// function stays out of line, so the zero fill of the meta stays in it and
// out of each kernel that records an operation.
[[nodiscard, gnu::noinline]] inline crucible::TensorMeta make_described_meta(const at::Tensor& tensor,
                                                                             TensorDescription& description) noexcept {
    crucible::TensorMeta meta{};
    const bool is_described = mint_supported_tensor(tensor).match(
        [&meta](SupportedTensor supported) noexcept { return fill_zeroed_meta(meta, std::move(supported)); },
        [&meta](TensorKind kind) noexcept { return refuse_tensor_kind(meta, kind); });
    if (!is_described) description = TensorDescription::refused;
    return meta;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

[[nodiscard]] inline bool fill_zeroed_meta(crucible::TensorMeta& meta, SupportedTensor tensor) noexcept {
    if (!tensor.is_defined()) return true;

    // -- Core fields --------------------------------------------------

    // The bound is the lane count of the array being written, named rather than
    // spelled 8, because every other reader of that array derives its bound
    // from the same constant and a literal here could drift from it. The
    // unboxed path does not check ndim at run time, so the assert below makes
    // the rank check of the trust ladder accept each rank that this function
    // keeps.  TensorRank holds no rank above the bound, so no meta holds the
    // first rank that this function refuses.
    constexpr uint8_t kNDimCeiling = ::crucible::kMaxTensorNDim;
    static_assert(
        [] {
            const ::fixy::FixedArray<crucible::TensorDim, kNDimCeiling> lanes = crucible::zero_tensor_dims();
            crucible::TensorMeta ceiling{};
            ceiling.set_shape(
                crucible::mint_tensor_shape(crucible::TensorSizes{lanes.view()}, crucible::TensorStrides{lanes.view()})
                    .expect("two counts of the rank bound make a shape"));
            const ::fixy::FixedArray<crucible::TensorMeta, 1> ceiling_records{ceiling};
            return crucible::vessel::metas_are_well_formed(ceiling_records.view());
        }(),
        "the trust ladder takes each rank that fill_meta keeps, and the unboxed path relies on it");
    // A supported tensor is strided, so each dimension has a size and a stride.
    // The lanes go straight into the zero meta.
    if (!meta.fill_shape(::crucible::UncheckedSizes{tensor.sizes()}, ::crucible::UncheckedStrides{tensor.strides()}))
        [[unlikely]]
        return refuse_tensor_meta(meta);
    meta.data_ptr = data_ptr_of(tensor);

    // A dtype c10 names and Crucible does not, such as a narrow integer width
    // or a newer FP8 variant, gives no value, and so does a device that
    // crucible does not name.  Widening a mirror is a Types.h change.  A
    // supported tensor is strided, so its layout is Strided.
    ::fixy::Option<crucible::ScalarType> dtype = dtype_of(tensor);
    ::fixy::Option<crucible::DeviceType> device_type = device_type_of(tensor);
    const bool is_each_enumeration_named = dtype.is_some() && device_type.is_some();
    meta.dtype = std::move(dtype).value_or(crucible::ScalarType::Undefined);
    meta.device_type = std::move(device_type).value_or(crucible::DeviceType::CPU);
    // The record keeps one index for the host, so each stored device is the
    // device that device_of gives.
    meta.device_idx = crucible::normalize_device_index(meta.device_type, device_index_of(tensor));
    meta.layout = crucible::Layout::Strided;

    // -- Extended fields (autograd + storage) --------------------------

    meta.requires_grad = tensor.requires_grad();

    uint8_t flags = 0;
    if (tensor.is_leaf()) flags |= crucible::meta_flags::IS_LEAF;
    if (tensor.is_contiguous()) flags |= crucible::meta_flags::IS_CONTIGUOUS;
    if (tensor.is_neg()) flags |= crucible::meta_flags::IS_NEG;
    if (tensor.is_conj()) flags |= crucible::meta_flags::IS_CONJ;

    const AutogradFacts autograd = autograd_facts_of(tensor);
    if (autograd.has_grad_fn) {
        flags |= crucible::meta_flags::HAS_GRAD_FN;
        meta.grad_fn_hash = autograd.grad_fn_hash;
    }
    if (autograd.has_autograd) meta.output_nr = autograd.output_nr;
    if (autograd.is_view) flags |= crucible::meta_flags::IS_VIEW;

    // The two checks that follow catch a view with no autograd metadata.
    if (is_past_storage_base(tensor)) flags |= crucible::meta_flags::IS_VIEW;
    meta.storage_nbytes = tensor.storage_nbytes();
    meta.storage_generation = storage_generation_of(tensor);
    if (tensor.storage_offset() != 0) {
        flags |= crucible::meta_flags::IS_VIEW;
        meta.storage_offset = tensor.storage_offset();
    }

    meta.set_flags(flags);

    // A tensor with no version counter, such as an inference tensor
    // (torch.inference_mode), gives the version zero.  No guard, hash or replay
    // reads the version (TensorMeta::version): a replay reads the live bytes of
    // each storage, so it sees a write with no version.
    meta.version = version_of(tensor);
    return is_each_enumeration_named;
}

// =====================================================================
// The backward pass
//
// True when the autograd engine runs a graph task on the calling thread: a
// node of the backward graph, the sum of its gradients into an input buffer,
// or a final callback of the task.  The engine sets the graph task of each
// thread that runs a node, the thread that called backward() and each device
// thread, so the answer holds for each thread and for each entry of the
// engine: Tensor.backward, torch.autograd.backward and torch.autograd.grad.
// The gradient that the caller makes before the engine starts, such as the
// ones_like of loss.backward(), is no node of the engine, so it reads false.
//
// The one source of the backward phase, for the native paths and for the
// C entry of CrucibleMode (crucible_dispatch_mode_op).  The body is in
// crucible_fallback.cpp, the one unit that includes the header of the graph
// task of the engine, so each unit of the dispatch library parses no such
// header.
// =====================================================================

[[nodiscard]] bool is_in_backward_pass() noexcept;

// =====================================================================
// Training phase
//
// Derived from what the runtime is doing when the operation arrives, and
// packed into bits 2 and 3 of op_flags.
//
// The backward pass is asked first. It is the most specific of the three
// signals, and an operation that the engine runs belongs to the backward pass
// whatever else is true of it.
//
// The optimizer is read off two facts together. A `_foreach_` operator is one
// of the fused multi-tensor kernels the optimizers of this runtime are built
// on, and gradients are off across an optimizer step. Either fact alone is
// weaker: a model can call a `_foreach_` operator in its own forward pass
// under grad, and grad is off across an inference forward pass too.
//
// That conjunction is narrow, and what it costs is named here rather than left
// for a reader to find. An optimizer step also emits operations that are not
// `_foreach_`, and a step built on single-tensor kernels emits none at all.
// Those operations derive FORWARD. So OPTIMIZER on an operation is evidence
// and FORWARD on one is the absence of evidence.
//
// Measured over one recorded period of a small transformer under SGD with
// momentum: on cuda:0 the step is three fused calls and all three carry the
// label, and on the host the same step is 87 single-tensor calls and none of
// them does. The runtime picks between the two forms per device inside the
// step, so which one a step takes is not a property this file can read.
//
// Narrow and derived is still the better trade. These bits are a label: the
// content hash folds the schema hash, the tensor metadata and the scalars and
// never reads op_flags, so no phase can move a region's identity, its cache
// key or a replay guard. Only the readers of the trace use them. Serialize.h
// and the trace export of vessel_api.cpp write them to the file. A label is
// worth having only if it says the same thing about the same computation
// every time, and a phase the caller set by hand said whatever that caller
// had remembered to call. Two
// loops over one model labelled one computation two ways, and the label of the
// loop that skipped a call was silently FORWARD throughout.
// =====================================================================

// `grad_enabled` arrives as an argument rather than being read here, because
// the unboxed caller needs the same bit for the GRAD_ENABLED flag. One read
// serves both, and the two cannot report different answers for one operation.
[[nodiscard]] inline crucible::TrainingPhase derive_training_phase(bool is_foreach, bool grad_enabled) noexcept {
    if (is_in_backward_pass()) return crucible::TrainingPhase::BACKWARD;
    if (is_foreach && !grad_enabled) return crucible::TrainingPhase::OPTIMIZER;
    return crucible::TrainingPhase::FORWARD;
}

// True for the fused multi-tensor operators. 452 names in aten_op_table.h carry
// this infix: the `aten::_foreach_*` family, and the two
// `aten::_amp_foreach_non_finite_check_and_unscale` overloads. The second pair
// belongs to the gradient scaler rather than to a fused update, and it runs
// inside an optimizer step with gradients off, so the phase it derives is the
// one it should have.
[[nodiscard]] constexpr bool is_foreach_op_name(::fixy::TextView name) noexcept {
    return ::fixy::find(name, ::fixy::TextView{"_foreach_"}).is_some();
}

// Everything below DispatchKey::Crucible, which is the backend that computes
// the operation. The constructor is constexpr, so this costs no initializer.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[dispatch-keys-pytorch]: the dispatch keys of PyTorch name the backends below the recorder")
inline constexpr c10::DispatchKeySet kAfterCrucibleKeyset =
    c10::DispatchKeySet(c10::DispatchKeySet::FULL_AFTER, c10::DispatchKey::Crucible);
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// =====================================================================
// The name an operator goes into the SchemaTable under
//
// "aten::add" with overload "Tensor" becomes "aten::add.Tensor", which is the
// spelling the boxed path registers and the spelling the schema hash was taken
// over. register.cpp registers an operator under the same name minus the
// namespace, because the name Library::impl takes is relative to the namespace
// of its block, so both come from this one builder.
// =====================================================================

[[nodiscard]] consteval size_t longest_qualified_op_name() {
    size_t longest = 0;
    for_each_aten_op_row([&longest](const OpEntry& row) {
        size_t length = row.name.size();
        if (row.overload.size() != 0) length += 1 + row.overload.size();
        longest = ::fixy::max(longest, length);
    });
    return longest;
}

// One past the longest name the table holds, so the buffer is exact: it never
// truncates and it never allocates.  The last place holds the zero.
inline constexpr size_t kQualifiedOpNameCapacity = longest_qualified_op_name() + 1;

class QualifiedOpName {
public:
    // The qualified name of a row of the table.
    explicit QualifiedOpName(const OpEntry& row) noexcept : QualifiedOpName{row.name, row.overload} {}

    // The name, then a dot and the overload when the overload is named.  The
    // name of a row, or a part of it, fits the capacity.
    QualifiedOpName(::fixy::TextView name, ::fixy::TextView overload) noexcept {
        for (const char character : name)
            text_.append(character).expect("the capacity holds the longest name");
        if (overload.size() != 0) {
            text_.append('.').expect("the capacity holds the longest name");
            for (const char character : overload)
                text_.append(character).expect("the capacity holds the longest name");
        }
        text_.append('\0').expect("the capacity holds the longest name and its zero");
    }

    // The name as a C text.  The constructor puts one zero after the name.
    [[nodiscard]] ::fixy::CText c_text() const& noexcept {
        return ::fixy::mint_c_text(text_.view()).expect("the constructor puts one zero after the name");
    }
    void c_text() const&& = delete(CRUCIBLE_TEMPORARY_LENDER_REFUSAL);

    // The name as the C text that Library::impl of PyTorch takes.
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[library-impl-pytorch]: Library::impl of PyTorch takes the operator name as a C text")
    [[nodiscard]] const char* c_str() const& noexcept { return ::foundation::core::foreign_c_str(c_text()); }
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    void c_str() const&& = delete(CRUCIBLE_TEMPORARY_LENDER_REFUSAL);

private:
    ::fixy::FixedText<kQualifiedOpNameCapacity> text_{};
};

// =====================================================================
// What each argument shape contributes
//
// The boxed fallback asks each value of the IValue stack for its tag.  This
// enum is that decision as a total function of the declared C++ type, so the
// mapping is one table that a reader compares with the fallback, and no
// overload set whose answer comes from partial ordering.
//
// Each kind of an argument contributes to the entry, so no argument of an
// operator leaves the entry with no trace.  A parameter type that no kind names
// stops the build in record_argument.  The kernel of each operator records each
// of its parameters there, so the build proves this over each operator of the
// table.
//
// The boxing rules the table encodes, from ATen/core/ivalue.h:
//   * ScalarType, Layout and MemoryFormat box into the Int tag (:991-1005),
//     so each contributes its ordinal with the tag INT.
//   * A string and a Device carry tags of their own.  Each contributes one slot
//     with the tag INT, and a long string an opaque slot.
//   * Generator, Storage and Stream carry tags of their own, and each
//     contributes an opaque slot of its kind.
//   * A Scalar boxes by its payload: Int, Double or Bool contributes its
//     value, and ComplexDouble an opaque slot over its two doubles.  An
//     ArrayRef<Scalar> boxes into a list of numbers, and each element
//     contributes as a Scalar does.
//   * A bool[n] boxes into a list of bools, and each element contributes one
//     slot with the tag BOOL.
//   * A concrete SymInt boxes into Int and contributes its value.  A symbolic
//     one boxes into the SymInt tag and contributes an opaque slot.
//   * An absent optional boxes into None, whatever its payload, and
//     contributes an absent slot with the position of the argument.  So does a
//     None element of a list, with its index too, and an undefined tensor.
// Each slot has the tag of its boxed value, or the tag NONE when it holds no
// plain value (ScalarType2 of crucible/Types.h).
// =====================================================================

enum class ArgumentKind : uint8_t {
    // A type that no argument has, such as the std::vector of a result.  A
    // result follows from the operation and its arguments, so the entry needs
    // no trace of it.
    Unnamed,
    // One metadata slot per defined tensor, and one absent slot per undefined
    // tensor and per None.
    Tensor,
    TensorList,
    OptionalTensorList,
    // One scalar slot, or one per element for the list kinds.
    Bool,
    Integer,
    Enumerator,
    Double,
    Scalar,
    SymInt,
    BoolList,
    IntegerList,
    DoubleList,
    SymIntList,
    ScalarList,
    // One scalar slot (the slots of an argument with no plain value).
    Text,
    Device,
    // One opaque slot, because the record path cannot read the argument.
    Generator,
    Storage,
    Stream,
    // An optional or an OptionalArrayRef. Contributes what its payload
    // contributes when it holds one.
    Optional,
};

template <class T>
[[nodiscard]] consteval ArgumentKind argument_kind_of() noexcept;

// The kind of a list with elements of a kind.  A list of another kind has no
// name.
[[nodiscard]] consteval ArgumentKind list_kind_of(ArgumentKind element) noexcept {
    if (element == ArgumentKind::Tensor) return ArgumentKind::TensorList;
    if (element == ArgumentKind::Integer) return ArgumentKind::IntegerList;
    if (element == ArgumentKind::Double) return ArgumentKind::DoubleList;
    if (element == ArgumentKind::SymInt) return ArgumentKind::SymIntList;
    if (element == ArgumentKind::Scalar) return ArgumentKind::ScalarList;
    return ArgumentKind::Unnamed;
}

// The payload of an optional argument, with the reference and the const
// stripped, so the classification of the payload is one recursive step.  A type
// that is no optional is its own payload.
template <class T>
struct optional_payload {
    using type = T;
};
template <class T>
using optional_payload_t = std::remove_cvref_t<typename optional_payload<std::remove_cvref_t<T>>::type>;

// The kind of a c10::List of an element type.  The one such parameter of an
// operator holds optional tensors.
template <class Element>
[[nodiscard]] consteval ArgumentKind boxed_list_kind_of() noexcept {
    const bool holds_optional_tensors = argument_kind_of<Element>() == ArgumentKind::Optional
                                     && argument_kind_of<optional_payload_t<Element>>() == ArgumentKind::Tensor;
    return holds_optional_tensors ? ArgumentKind::OptionalTensorList : ArgumentKind::Unnamed;
}

// The kind of a parameter type that PyTorch or the standard library defines.  A
// number, an enumeration and an optional have no kind here (argument_kind_of).
template <class T>
inline constexpr ArgumentKind class_kind_v = ArgumentKind::Unnamed;

// The types below are the types that the operators of PyTorch declare, so the
// classification is in an ABI region, with one specialization for each type.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[classification-names-parameter]: the classification names the parameter types of the operators of PyTorch")
template <class T>
struct optional_payload<std::optional<T>> {
    using type = T;
};
template <class T>
struct optional_payload<c10::OptionalArrayRef<T>> {
    using type = c10::ArrayRef<T>;
};

template <>
inline constexpr ArgumentKind class_kind_v<at::Tensor> = ArgumentKind::Tensor;
template <class Element>
inline constexpr ArgumentKind class_kind_v<c10::ArrayRef<Element>> = list_kind_of(argument_kind_of<Element>());
template <>
inline constexpr ArgumentKind class_kind_v<at::ITensorListRef> = ArgumentKind::TensorList;
template <class Element>
inline constexpr ArgumentKind class_kind_v<c10::List<Element>> = boxed_list_kind_of<Element>();
template <>
inline constexpr ArgumentKind class_kind_v<at::Scalar> = ArgumentKind::Scalar;
template <>
inline constexpr ArgumentKind class_kind_v<c10::SymInt> = ArgumentKind::SymInt;
// The type bool[n] of a schema, such as the output mask of a backward op.
template <std::size_t Count>
inline constexpr ArgumentKind class_kind_v<std::array<bool, Count>> = ArgumentKind::BoolList;
template <>
inline constexpr ArgumentKind class_kind_v<std::string_view> = ArgumentKind::Text;
template <>
inline constexpr ArgumentKind class_kind_v<at::Device> = ArgumentKind::Device;
template <>
inline constexpr ArgumentKind class_kind_v<at::Generator> = ArgumentKind::Generator;
template <>
inline constexpr ArgumentKind class_kind_v<at::Storage> = ArgumentKind::Storage;
template <>
inline constexpr ArgumentKind class_kind_v<at::Stream> = ArgumentKind::Stream;
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

template <class T>
[[nodiscard]] consteval ArgumentKind argument_kind_of() noexcept {
    using Arg = std::remove_cvref_t<T>;
    if constexpr (class_kind_v<Arg> != ArgumentKind::Unnamed)
        return class_kind_v<Arg>;
    else if constexpr (!std::is_same_v<optional_payload_t<Arg>, Arg>)
        return ArgumentKind::Optional;
    else if constexpr (std::is_same_v<Arg, bool>)
        return ArgumentKind::Bool;
    else if constexpr (std::is_same_v<Arg, double>)
        return ArgumentKind::Double;
    else if constexpr (std::is_enum_v<Arg>)
        return ArgumentKind::Enumerator;
    else if constexpr (std::integral<Arg>)
        return ArgumentKind::Integer;
    else
        return ArgumentKind::Unnamed;
}

// The masks these two produce are asserted against the masks the generator
// read out of the schema strings, so a tensor shape this table does not name
// surfaces as a failed assertion on the operator that introduced it rather
// than as a tensor nobody recorded.
template <class T>
inline constexpr bool is_tensor_argument_v = argument_kind_of<T>() == ArgumentKind::Tensor
                                          || (argument_kind_of<T>() == ArgumentKind::Optional
                                              && argument_kind_of<optional_payload_t<T>>() == ArgumentKind::Tensor);

template <class T>
inline constexpr bool is_tensor_list_argument_v =
    argument_kind_of<T>() == ArgumentKind::TensorList || argument_kind_of<T>() == ArgumentKind::OptionalTensorList;

// Bit i is set when argument i is of the named shape. Argument positions are
// parameter positions, which is the correspondence the table's masks were
// computed against.  The fold reads the arguments in order, so an operator
// with no argument gives the empty mask.
template <class... Args>
[[nodiscard]] consteval uint32_t tensor_argument_mask() noexcept {
    uint32_t mask = 0;
    [[maybe_unused]] uint32_t position = 0;
    ((mask |= (is_tensor_argument_v<Args> ? uint32_t{1} << position : 0u), ++position), ...);
    return mask;
}

template <class... Args>
[[nodiscard]] consteval uint32_t tensor_list_argument_mask() noexcept {
    uint32_t mask = 0;
    [[maybe_unused]] uint32_t position = 0;
    ((mask |= (is_tensor_list_argument_v<Args> ? uint32_t{1} << position : 0u), ++position), ...);
    return mask;
}

// The count that stands for more scalars than the inline slots hold.
inline constexpr uint32_t kMoreThanInlineScalars = uint32_t{kInlineScalars} + 1;

// True for a type that fills one scalar slot as an argument: a bool, an
// integer, an enumerator, a double, a Scalar or a SymInt.  As a result, such
// a type boxes into one scalar of the stack.
template <class T>
inline constexpr bool is_scalar_kind_v =
    argument_kind_of<T>() == ArgumentKind::Bool || argument_kind_of<T>() == ArgumentKind::Integer
    || argument_kind_of<T>() == ArgumentKind::Enumerator || argument_kind_of<T>() == ArgumentKind::Double
    || argument_kind_of<T>() == ArgumentKind::Scalar || argument_kind_of<T>() == ArgumentKind::SymInt;

// True for a type that fills one scalar slot and that no result has: a text, a
// device, a generator, a storage or a stream.
template <class T>
inline constexpr bool is_one_slot_kind_v =
    argument_kind_of<T>() == ArgumentKind::Text || argument_kind_of<T>() == ArgumentKind::Device
    || argument_kind_of<T>() == ArgumentKind::Generator || argument_kind_of<T>() == ArgumentKind::Storage
    || argument_kind_of<T>() == ArgumentKind::Stream;

// The scalar slots one argument can fill, with kMoreThanInlineScalars for a
// list, whose length has no compile-time bound.  An absent optional fills
// one slot, so an optional fills at least one.  A tensor counts none, although
// an undefined tensor and a wrapped number fill one: the two are rare, and an
// operator whose slots are full refuses the operation then
// (Recording::add_absent and push_wrapped_number).
template <class T>
[[nodiscard]] consteval uint32_t scalar_bound_of() noexcept {
    constexpr ArgumentKind kind = argument_kind_of<T>();
    if constexpr (kind == ArgumentKind::Optional)
        return ::fixy::max(uint32_t{1}, scalar_bound_of<optional_payload_t<T>>());
    else if constexpr (kind == ArgumentKind::OptionalTensorList)
        return kMoreThanInlineScalars;
    else if constexpr (is_scalar_kind_v<T> || is_one_slot_kind_v<T>)
        return 1;
    else if constexpr (kind == ArgumentKind::IntegerList || kind == ArgumentKind::DoubleList
                       || kind == ArgumentKind::SymIntList || kind == ArgumentKind::ScalarList
                       || kind == ArgumentKind::BoolList)
        return kMoreThanInlineScalars;
    else
        return 0;
}

// The scalar slots the arguments can fill.  Each term is at most
// kMoreThanInlineScalars, so the sum of the 32 arguments of an operator
// cannot overflow.
template <class... Args>
inline constexpr uint32_t scalar_bound_v = (uint32_t{0} + ... + scalar_bound_of<Args>());

// The role of the slots of an argument by its declared type (the role of a
// scalar argument, entry_slots.h): data for a double, a Scalar and a list of
// them, the role of the payload for an optional, and structural for each other
// type.  A double is the type float of the schema, and an at::Scalar is the
// type Scalar, so the boxed fallback reads the same role from the schema.
template <class T>
[[nodiscard]] consteval crucible::ScalarRole role_of_kind() noexcept {
    constexpr ArgumentKind kind = argument_kind_of<T>();
    if constexpr (kind == ArgumentKind::Optional)
        return role_of_kind<optional_payload_t<T>>();
    else if constexpr (kind == ArgumentKind::Double || kind == ArgumentKind::Scalar || kind == ArgumentKind::DoubleList
                       || kind == ArgumentKind::ScalarList)
        return crucible::ScalarRole::DATA;
    else
        return crucible::ScalarRole::STRUCTURAL;
}

// The role of the argument at Position of an operator: the role of its type,
// unless kStructuralScalars names the argument.  An argument past
// kMaxSchemaArguments is structural, as on the boxed path.
template <std::size_t Position, class T>
[[nodiscard]] consteval crucible::ScalarRole argument_role(crucible::SchemaHash schema_hash) noexcept {
    if constexpr (Position >= kMaxSchemaArguments) {
        return crucible::ScalarRole::STRUCTURAL;
    } else {
        // The branch holds Position below kMaxSchemaArguments, so the
        // constant index of Position is a position of the schema.
        const ArgumentPosition position{::fixy::Index<kMaxSchemaArguments>{::fixy::index<Position>()}};
        if (is_structural_scalar(schema_hash, position)) return crucible::ScalarRole::STRUCTURAL;
        return role_of_kind<T>();
    }
}

// ---------------------------------------------------------------------
// The table classifies every parameter type that the operators of the fork use.
// The list is the measured inventory of `using schema` parameter types, in
// descending order of use.  A type of a later fork that no kind names stops the
// build in record_argument, and a new shape of a tensor argument stops it in
// the agreement of the masks.  Each type is a type of PyTorch,
// std::array<bool, 3> too, so the block is in an ABI region.

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[witnesses-name-parameter]: the witnesses name the parameter types of the operators of PyTorch")
namespace detail::argument_kind_witnesses {

static_assert(argument_kind_of<const at::Tensor&>() == ArgumentKind::Tensor);
static_assert(argument_kind_of<at::Tensor&>() == ArgumentKind::Tensor);
static_assert(argument_kind_of<bool>() == ArgumentKind::Bool);
static_assert(argument_kind_of<int64_t>() == ArgumentKind::Integer);
static_assert(argument_kind_of<at::TensorList>() == ArgumentKind::TensorList);
static_assert(argument_kind_of<const at::Scalar&>() == ArgumentKind::Scalar);
static_assert(argument_kind_of<c10::SymIntArrayRef>() == ArgumentKind::SymIntList);
static_assert(argument_kind_of<const std::optional<at::Tensor>&>() == ArgumentKind::Optional);
static_assert(argument_kind_of<at::IntArrayRef>() == ArgumentKind::IntegerList);
static_assert(argument_kind_of<double>() == ArgumentKind::Double);
static_assert(argument_kind_of<c10::SymInt>() == ArgumentKind::SymInt);
static_assert(argument_kind_of<std::optional<at::ScalarType>>() == ArgumentKind::Optional);
static_assert(argument_kind_of<std::optional<double>>() == ArgumentKind::Optional);
static_assert(argument_kind_of<std::optional<bool>>() == ArgumentKind::Optional);
static_assert(argument_kind_of<std::optional<at::Layout>>() == ArgumentKind::Optional);
static_assert(argument_kind_of<std::optional<at::Device>>() == ArgumentKind::Optional);
static_assert(argument_kind_of<std::optional<int64_t>>() == ArgumentKind::Optional);
static_assert(argument_kind_of<optional_payload_t<std::optional<at::Generator>>>() == ArgumentKind::Generator);
static_assert(argument_kind_of<std::string_view>() == ArgumentKind::Text);
static_assert(argument_kind_of<std::optional<std::string_view>>() == ArgumentKind::Optional);
static_assert(argument_kind_of<at::OptionalIntArrayRef>() == ArgumentKind::Optional);
static_assert(argument_kind_of<std::optional<at::MemoryFormat>>() == ArgumentKind::Optional);
static_assert(argument_kind_of<at::OptionalSymIntArrayRef>() == ArgumentKind::Optional);
static_assert(argument_kind_of<std::optional<c10::SymInt>>() == ArgumentKind::Optional);
static_assert(argument_kind_of<at::ScalarType>() == ArgumentKind::Enumerator);
static_assert(argument_kind_of<const std::optional<at::Scalar>&>() == ArgumentKind::Optional);
static_assert(argument_kind_of<at::ArrayRef<at::Scalar>>() == ArgumentKind::ScalarList);
static_assert(argument_kind_of<std::optional<at::ArrayRef<double>>>() == ArgumentKind::Optional);
static_assert(argument_kind_of<std::array<bool, 3>>() == ArgumentKind::BoolList);
static_assert(argument_kind_of<const at::ITensorListRef&>() == ArgumentKind::TensorList);
static_assert(argument_kind_of<const c10::List<std::optional<at::Tensor>>&>() == ArgumentKind::OptionalTensorList);
static_assert(argument_kind_of<at::Storage>() == ArgumentKind::Storage);
static_assert(argument_kind_of<at::DeviceIndex>() == ArgumentKind::Integer);
static_assert(argument_kind_of<at::Device>() == ArgumentKind::Device);
static_assert(argument_kind_of<at::MemoryFormat>() == ArgumentKind::Enumerator);
static_assert(argument_kind_of<at::Layout>() == ArgumentKind::Enumerator);
static_assert(argument_kind_of<at::Stream>() == ArgumentKind::Stream);
static_assert(argument_kind_of<at::ArrayRef<double>>() == ArgumentKind::DoubleList);

// The optional payload resolves to what it wraps, which is what makes the
// recursive step below terminate in one hop.
static_assert(argument_kind_of<optional_payload_t<const std::optional<at::Tensor>&>>() == ArgumentKind::Tensor);
static_assert(argument_kind_of<optional_payload_t<at::OptionalIntArrayRef>>() == ArgumentKind::IntegerList);
static_assert(argument_kind_of<optional_payload_t<at::OptionalSymIntArrayRef>>() == ArgumentKind::SymIntList);
static_assert(argument_kind_of<optional_payload_t<std::optional<at::ArrayRef<double>>>>() == ArgumentKind::DoubleList);
static_assert(argument_kind_of<optional_payload_t<std::optional<at::ScalarType>>>() == ArgumentKind::Enumerator);

// The tensor masks follow the kinds, including through an optional.
static_assert(is_tensor_argument_v<const std::optional<at::Tensor>&>);
static_assert(!is_tensor_argument_v<std::optional<at::ScalarType>>);
static_assert(!is_tensor_argument_v<at::TensorList>);
static_assert(is_tensor_list_argument_v<at::TensorList>);
static_assert(is_tensor_list_argument_v<const c10::List<std::optional<at::Tensor>>&>);

}  // namespace detail::argument_kind_witnesses
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// =====================================================================
// The signature, and the cross-check against PyTorch's codegen
// =====================================================================

// The declared type of Op::call: a function type, which the partial
// specialization of RecordKernel takes apart into a parameter pack.  Each
// operator struct declares one call, so the name is no overload set.
template <class Op>
using call_signature = decltype(Op::call);

// The first agreement: the declared call and the typedef PyTorch's generator
// writes describe one function. A const and a non-const out= slot, an
// ITensorListRef and a tuple return each keep their type in both.
template <class Op>
inline constexpr bool call_agrees_with_codegen_v = std::is_same_v<call_signature<Op>, typename Op::schema>;

// =====================================================================
// How many metadata slots an operation can fill
//
// The shared limit is MAX_INLINE_METAS. Most operators cannot come near it:
// an operator with no tensor-list argument fills exactly one input slot per
// tensor argument, which the table's masks already state, and a result that
// is neither a vector nor a list fills a known number of output slots. When
// both bounds are exact the Recording has their sum of slots, so `mm` carries
// three slots rather than thirty-two.
//
// Where the bound is exact, each tensor has a slot.  Where it is not, an
// operation with more than MAX_INLINE_METAS tensors keeps its records in a run
// of the heap (keep_wide_record).
//
// Where the bound is exact, the kernel puts the slots on its own stack, and
// the operation writes almost each slot.  Where it is not, a list of
// MAX_INLINE_METAS slots on the stack would fill 5632 bytes for each call, and
// the operation writes few of them.  So such a kernel takes its slots from a
// frame of the record stack of the Vigil, as the boxed fallback does.
// =====================================================================

// MAX_INLINE_METAS stands for "no smaller bound", which makes the clamp below
// a plain minimum.  A scalar result fills one slot with a meta of rank zero,
// and each other result that is not a tensor fills none.  The result types
// are the types that the operators of PyTorch declare, a std::vector and a
// std::tuple too, so the bounds are in an ABI region.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[bounds-name-result]: the bounds name the result types of the operators of PyTorch")
template <class T>
inline constexpr uint32_t result_meta_bound_v = is_scalar_kind_v<T> ? 1 : 0;
template <>
inline constexpr uint32_t result_meta_bound_v<at::Tensor> = 1;
template <class T>
inline constexpr uint32_t result_meta_bound_v<std::vector<T>> = MAX_INLINE_METAS;
template <class T>
inline constexpr uint32_t result_meta_bound_v<c10::ArrayRef<T>> = MAX_INLINE_METAS;
template <class... Ts>
inline constexpr uint32_t result_meta_bound_v<std::tuple<Ts...>> =
    ::fixy::min(MAX_INLINE_METAS, (uint32_t{0} + ... + result_meta_bound_v<std::remove_cvref_t<Ts>>));
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// =====================================================================
// Recording one operation
// =====================================================================

// MayOverflow is true when the operation can carry more scalars than the
// inline slots or more tensors than Capacity.  Then the Recording folds each
// scalar into the overflow digest of entry_slots.h, and a tensor past Capacity
// goes to the run of the operation (add_without_seat).  An operation that
// cannot overflow keeps the state and the code of a Recording with neither.
//
// The Recording writes the records into slots that its caller gives: a list
// on the stack of the caller, or a frame of the record stack of the Vigil.  A
// slot of a frame holds the record of an earlier operation until the
// Recording writes it, and each reader reads only the slots that the
// Recording wrote.  fill_meta and scalar_result_meta write each byte of a
// slot, so the lanes of a record past its rank stay zero.
//
// Where the slots of a Recording live: in the window of a foreign frame of the
// record stack, or of a list on the stack of the kernel, which the caller
// lends as the ViewMut of the window (SlotsLent).  The ViewMut is the one
// writer of the slots, and the mint of the op takes it by move
// (append_trace_entry), so no code writes the records after the mint.  An
// operation with an exact bound records into a window of a list of its own.
// Each caller of a lent window erases its brand (erase_brand), so each family
// of the record has one instance for its lent windows.
template <class Brand>
struct SlotsLent final {
    template <uint32_t Count>
    using storage = ::fixy::ViewMut<crucible::TensorMeta, Brand, Count>;
};

// Keeps the record of a tensor that finds no seat in the frame of its
// operation, in the run of the operation (Vigil::add_wide_record).  held are
// the records of the frame, and counts their counts.  The operation is the one
// of the nest.  crucible_fallback.cpp holds the body.
[[nodiscard, gnu::visibility("hidden")]] CRUCIBLE_NOINLINE crucible::WideRecords::Added
keep_wide_record(crucible::VigilOpNest const& nest, crucible::RecordSide side, crucible::TensorMeta const& meta,
                 ::fixy::View<const crucible::TensorMeta> held, crucible::OpRecordCounts counts) noexcept;

// Records a described tensor that found no seat.  slots are the ones of the
// frame.  A tensor past the ports of an op counts in the overflow of the seats.
// A refused operation keeps no record.  O(1) amortized.
template <uint32_t Capacity>
void record_without_seat(crucible::VigilOpNest const& nest, RecordSeats<Capacity, true>& seats,
                         ::fixy::View<const crucible::TensorMeta> slots, crucible::RecordSide side,
                         crucible::TensorMeta const& meta, TensorDescription& description) noexcept {
    if (description == TensorDescription::refused) return;
    // Most tensors of a wide operation find its run with room.
    if (nest.record_stack().wide_records().try_add_in_room(nest.depth(), side, meta)) return;
    const crucible::OpRecordCounts counts = seats.counts();
    const ::fixy::View<const crucible::TensorMeta> held =
        slots.window(0, counts.total()).expect("each seat is a slot of the frame");
    switch (keep_wide_record(nest, side, meta, held, counts)) {
        case crucible::WideRecords::Added::kept:
            description = TensorDescription::wide;
            return;
        case crucible::WideRecords::Added::past_the_ports:
            seats.leave_out(side, meta);
            return;
        case crucible::WideRecords::Added::refused:
            description = TensorDescription::refused;
            return;
        default:
            ::fixy::unreachable();
    }
}

// The nest of an operation that can have more tensors than its frame has slots.
// An operation that cannot has no use for it, so its Recording holds nothing.
template <bool MayOverflow>
struct NestOfRecording final {
    explicit NestOfRecording(crucible::VigilOpNest const& open) noexcept
        : nest{::fixy::erase_brand(::fixy::to(open))} {}

    ::fixy::Ref<crucible::VigilOpNest const> nest;
};
template <>
struct NestOfRecording<false> final {
    explicit NestOfRecording(crucible::VigilOpNest const& /*open*/) noexcept {}
};

// Lends the slot at a proven index of the run of a frame to body in place,
// and gives the result of body.  The index is below the extent of the run, so
// the read of the element finds it, and the second arm never runs.
template <class Brand, std::size_t Count, class Body>
CRUCIBLE_INLINE decltype(auto) with_frame_slot(::fixy::ViewMut<crucible::TensorMeta, Brand, Count>& run,
                                               ::fixy::Index<Count> slot, Body&& body) noexcept {
    using Given = std::invoke_result_t<Body&&, crucible::TensorMeta&>;
    return run.get_mut(slot.raw())
        .match(
            [&body](::fixy::RefMut<crucible::TensorMeta, Brand> element) noexcept -> Given {
                return static_cast<Body&&>(body)(*element);
            },
            []() noexcept -> Given { ::fixy::unreachable(); });
}

// The readers of the arguments and the results of an operator, which the
// unboxed kernels and the boxed fallback share.  Each one reads one value of
// PyTorch and decides nothing, so the code that records the value names no type
// of PyTorch.

// A tensor that fill_meta describes.
template <class T>
concept DescribedTensor = requires(crucible::TensorMeta& meta, T const& tensor) {
    { fill_meta(meta, tensor) } -> std::same_as<bool>;
};

namespace replay {
// What an op does in the make of a tensor from data of Python: nothing, or a step of
// torch.tensor and of new_tensor, in their order.
enum class MakeStep : uint8_t {
    none,
    lift_fresh,
    detach,
};
}  // namespace replay

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[record-reads-arguments]: the record reads the arguments and the results of an operator of PyTorch")
namespace replay {
// Keeps the bytes of a tensor that Python code of a watched forward made from data, such
// as torch.tensor([2.0]), for the prepare after the forward (set_output_watch).  No op
// writes these bytes, so the plan holds a copy of the tensor.  Each other forward keeps
// nothing.
//
// The step detach keeps the tensor of the step lift_fresh before it.  PyTorch gives
// other data to aten::lift_fresh too, such as the list of an index, and no judge
// looked at that data.  Cold: only the kernels of the two ops call it.
// crucible_fallback.cpp holds the body.
[[gnu::visibility("hidden")]] CRUCIBLE_COLD void keep_made_tensor(MakeStep step, at::Tensor const& made) noexcept;
}  // namespace replay

[[nodiscard]] CRUCIBLE_INLINE bool is_defined(DescribedTensor auto const& tensor) noexcept { return tensor.defined(); }

// True for a tensor that PyTorch made from a number of Python.  The tensor is
// defined.
[[nodiscard]] CRUCIBLE_INLINE bool is_wrapped_number(DescribedTensor auto const& tensor) noexcept {
    return tensor.unsafeGetTensorImpl()->is_wrapped_number();
}

// The tensor of an element of a list of optional tensors, undefined for None.
// The iterator of a c10::List gives a proxy whose conversion returns by value,
// so a reference would bind to a temporary.
[[nodiscard]] CRUCIBLE_INLINE at::Tensor tensor_of(const auto& element) {
    return static_cast<std::optional<at::Tensor>>(element).value_or(at::Tensor{});
}

// True for an optional that holds a payload.
[[nodiscard]] CRUCIBLE_INLINE bool holds_payload(const auto& optional) noexcept { return optional.has_value(); }

[[nodiscard]] CRUCIBLE_INLINE ::fixy::TextView text_of(std::string_view text) noexcept {
    return ::fixy::mint_foreign_text(text.data(), ::fixy::ElementCount{text.size()}).characters();
}

[[nodiscard]] CRUCIBLE_INLINE int64_t slot_of_device(at::Device device) noexcept {
    return device_slot(std::to_underlying(device.type()), device.index());
}

// Gives a number to body as its kind and its bits, and gives the result of
// body.  The kinds stand in the order of the constructor of IValue: a symbolic
// float is a floating point Scalar too.
template <class Body>
CRUCIBLE_INLINE decltype(auto) with_number(const at::Scalar& value, Body&& body) {
    if (value.isSymbolic()) [[unlikely]]
        return body(Number{.kind = NumberKind::symbolic});
    if (value.isFloatingPoint())
        return body(Number{.kind = NumberKind::floating, .first = ::fixy::bit_cast<uint64_t>(value.toDouble())});
    if (value.isComplex()) {
        const c10::complex<double> number = value.toComplexDouble();
        return body(Number{.kind = NumberKind::complex,
                           .first = ::fixy::bit_cast<uint64_t>(number.real()),
                           .second = ::fixy::bit_cast<uint64_t>(number.imag())});
    }
    if (value.isBoolean()) return body(Number{.kind = NumberKind::boolean, .first = value.toBool() ? 1U : 0U});
    if (value.isUnsigned()) return body(Number{.kind = NumberKind::unsigned_integer, .first = value.toUInt64()});
    return body(Number{.kind = NumberKind::integer, .first = ::fixy::bit_cast<uint64_t>(value.toLong())});
}

// A SymInt of a common integer is the integer itself, in one word.  maybe_as_int gives it
// as an optional, and GCC copies the optional through the frame with a store of the word, a
// store of the flag and a load over both, which waits for them.  So the word comes first,
// and maybe_as_int reads a SymInt with a node.
template <class Body>
CRUCIBLE_INLINE decltype(auto) with_number(const c10::SymInt& value, Body&& body) {
    if (!value.is_heap_allocated()) [[likely]]
        return body(Number{.kind = NumberKind::integer, .first = ::fixy::bit_cast<uint64_t>(value.as_int_unchecked())});
    if (const auto concrete = value.maybe_as_int(); concrete.has_value())
        return body(Number{.kind = NumberKind::integer, .first = ::fixy::bit_cast<uint64_t>(*concrete)});
    return body(Number{.kind = NumberKind::symbolic});
}

// Gives each element of a tuple of results to body, in order.
template <class Tuple, class Body>
CRUCIBLE_INLINE void with_each_result(const Tuple& results, Body&& body) {
    std::apply([&body](const auto&... element) { (body(element), ...); }, results);
}
template <class T>
concept IsTuple = requires { std::tuple_size<T>::value; };
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// What a Recording holds apart from its nest.  The build of its entry keeps one
// borrow of these parts (append_built_entry_ of record_dispatch.h), and no part
// names the Vigil.  They are the first part of the Recording, so the borrow has
// its address.  The slots stand before the counts.  With the counts at the start,
// GCC aligns the frame of each kernel of a list to 64 bytes for one store of them.
template <uint32_t Capacity, bool MayOverflow, class Home>
struct RecordedParts {
    static_assert(Capacity <= MAX_INLINE_METAS, "a Recording must not admit more metadata than either path records");

    // An array of the base holds at least one element, so an operation with
    // no tensor has one slot that it never writes.  The counts stay at most
    // Capacity.
    static constexpr uint32_t kSlots = Capacity > 0 ? Capacity : 1;

    // The slots of the records: the ViewMut of the window that a caller
    // lends.
    using Storage = typename Home::template storage<kSlots>;

    explicit RecordedParts(Storage&& slots) noexcept : metas{std::move(slots)} {}

    Storage metas;
    // The counts of the records, and the tensors with no record.
    RecordSeats<Capacity, MayOverflow> seats{};
    ScalarArgs<MayOverflow> scalars{};
    // refused when fill_meta refuses a recorded tensor: its rank or an extent
    // is past the bound of a meta, or an enumeration names no crucible
    // enumerator.  append_trace_entry then records nothing.  wide when the run
    // of the operation holds the records, and the slots then hold the first ones.
    TensorDescription each_tensor_description = TensorDescription::described;

    // The slots of the records: the inputs and then the outputs.  The
    // Recording gives up its one writer of the slots, so the door of the
    // record takes it, and no code writes the records after the door.
    [[nodiscard]] CRUCIBLE_INLINE Storage take_slots() noexcept { return std::move(metas); }
};

template <uint32_t Capacity, bool MayOverflow, class Home>
struct Recording : RecordedParts<Capacity, MayOverflow, Home> {
    using Parts = RecordedParts<Capacity, MayOverflow, Home>;
    using Parts::each_tensor_description;
    using Parts::kSlots;
    using Parts::metas;
    using Parts::scalars;
    using Parts::seats;
    using Storage = typename Parts::Storage;

    Recording(Storage&& slots, crucible::VigilOpNest const& nest) noexcept : Parts{std::move(slots)}, open{nest} {}

    [[no_unique_address]] NestOfRecording<MayOverflow> open;

    // The three helpers below are always inline, so the optimizer sees each
    // read of the counts, and each check of an index or a window folds.
    //
    // Writes meta into the slot at position.  The slots of a lent window are
    // the ViewMut that the caller lends for the record of one op.  Each
    // caller tests the position against Capacity first, so the optimizer
    // removes the check.
    CRUCIBLE_INLINE void set_slot(uint32_t position, crucible::TensorMeta const& meta) noexcept {
        const ::fixy::Index<kSlots> slot =
            ::fixy::Index<kSlots>::check(position).expect("a count below Capacity names a slot");
        with_frame_slot(metas, slot, [&meta](crucible::TensorMeta& held) noexcept { held = meta; });
    }

    // The slot at a position below Capacity.  Each caller tests the position
    // against Capacity first, so the optimizer removes the check.
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Index<kSlots> slot_at(uint32_t position) const noexcept {
        return ::fixy::Index<kSlots>::check(position).expect("a count below Capacity names a slot");
    }

    // Writes the meta of a tensor into the slot at position in place, and sets
    // each_tensor_description to refused when fill_meta refuses the tensor.  A
    // lent slot is an element of the ViewMut of a window, and fill_meta writes
    // it through with_frame_slot.
    template <DescribedTensor Tensor>
    CRUCIBLE_INLINE void describe_at(uint32_t position, Tensor const& tensor) noexcept {
        if (!with_frame_slot(metas, slot_at(position),
                             [&tensor](crucible::TensorMeta& slot) noexcept { return fill_meta(slot, tensor); })) {
            each_tensor_description = TensorDescription::refused;
        }
    }

    // A defined tensor among the inputs.
    template <DescribedTensor Tensor>
    void add_input(Tensor const& tensor) {
        // The bodies inline, so the seat costs a kernel one compare.
        seats.seat_input(
            [this, &tensor] [[gnu::always_inline]] (uint32_t position) noexcept { describe_at(position, tensor); },
            [this, &tensor] noexcept { add_without_seat(crucible::RecordSide::input, tensor); });
    }

    // Records a tensor with no free seat.  fill_meta must describe it, as it
    // must describe a tensor with a seat.
    template <DescribedTensor Tensor>
    CRUCIBLE_NOINLINE void add_without_seat(crucible::RecordSide side, Tensor const& tensor) noexcept {
        crucible::TensorMeta meta{};
        if (!fill_meta(meta, tensor)) {
            each_tensor_description = TensorDescription::refused;
            return;
        }
        add_meta_without_seat(side, meta);
    }
    void add_meta_without_seat(crucible::RecordSide side, crucible::TensorMeta const& meta) noexcept {
        if constexpr (MayOverflow)
            record_without_seat(*open.nest, seats, metas.view(), side, meta, each_tensor_description);
    }

    // A tensor among the outputs.  An undefined one gives no record.  Outputs
    // follow the inputs in one array, which is the order the MetaLog append
    // and every reader of it expect.
    template <DescribedTensor Tensor>
    void add_output(Tensor const& tensor) {
        if (!is_defined(tensor)) return;
        seats.seat_result(
            [this, &tensor] [[gnu::always_inline]] (uint32_t position) noexcept { describe_at(position, tensor); },
            [this] [[gnu::always_inline]] () noexcept { count_unseated_result(); });
    }

    // A result with no free seat.  A call in the loop over the results would
    // cost each result of a usual operation, so the loop only counts, and
    // record_each_result records the counted ones after it.
    CRUCIBLE_INLINE void count_unseated_result() noexcept {
        if constexpr (MayOverflow) seats.count_unseated_result();
    }

    // An undefined tensor, or a None in a list of tensors, at its place.  An
    // operator whose scalars cannot overflow counts no slot for it, so an
    // operation with full slots gets no record (push_wrapped_number has the
    // same rule).  Cold: only a kernel of PyTorch gives an undefined tensor.
    CRUCIBLE_COLD void add_absent(uint32_t position, uint32_t element) noexcept {
        if constexpr (!MayOverflow) {
            if (scalars.inline_scalars.stored == ScalarArgs<false>::kCapacity) {
                each_tensor_description = TensorDescription::refused;
                return;
            }
        }
        push_absent(scalars, position, element);
    }

    // A result that is one scalar, as the meta of scalar_result_meta.
    void add_scalar_output(crucible::ScalarType dtype) {
        seats.seat_result([this, dtype] [[gnu::always_inline]] (
                              uint32_t position) noexcept { set_slot(position, scalar_result_meta(dtype)); },
                          [this] [[gnu::always_inline]] () noexcept { count_unseated_result(); });
    }
};

// A second walk over the results of an operation (record_result), which leaves out the
// first ones and gives each later one to add.  add takes a tensor, or the element type of
// a result that is one scalar.
template <class Add>
struct LaterResults final {
    Add add;
    uint32_t left_to_skip = 0;

    template <DescribedTensor Tensor>
    void add_output(Tensor const& tensor) noexcept {
        if (is_defined(tensor)) add_next_(tensor);
    }
    void add_scalar_output(crucible::ScalarType dtype) noexcept { add_next_(dtype); }

private:
    template <class Result>
    void add_next_(Result const& result) noexcept {
        if (left_to_skip == 0) return add(result);
        --left_to_skip;
    }
};

// The three functions below read the arguments and the results of an operator
// through the readers above.
//
// One argument, classified by the table above and recorded accordingly. An
// Optional recurses once into its payload, which the payload witnesses prove
// terminates, and a list of numbers once into each element.  Role is the role
// of each slot of the argument (argument_role), and Position is its position in
// the schema, which an absent slot holds.  An absent slot and an opaque slot
// are structural.
template <crucible::ScalarRole Role, uint32_t Position, uint32_t Capacity, bool MayOverflow, class Home, class T>
void record_argument(Recording<Capacity, MayOverflow, Home>& recording, const T& value) {
    constexpr ArgumentKind kind = argument_kind_of<T>();
    static_assert(kind != ArgumentKind::Unnamed,
                  "an operator of PyTorch has a parameter of a type that no kind names, so its entry would have no "
                  "trace of the argument: give the type a kind in argument_kind_of and a branch here");

    // One element of a list of tensors.
    [[maybe_unused]] const auto record_tensor = [&recording](const auto& tensor, uint32_t element) {
        if (is_defined(tensor)) [[likely]]
            recording.add_input(tensor);
        else
            recording.add_absent(Position, element);
    };

    if constexpr (kind == ArgumentKind::Tensor) {
        if (!is_defined(value)) [[unlikely]] {
            recording.add_absent(Position, kNoElement);
            return;
        }
        recording.add_input(value);
        if (is_wrapped_number(value)) [[unlikely]]
            push_wrapped_number(recording.scalars, recording.each_tensor_description, value);
    } else if constexpr (kind == ArgumentKind::TensorList) {
        // IListRef dereferences to const Tensor& for Tensor through its
        // ivalue_to_const_ref_overload_return specialization, and ArrayRef
        // dereferences to the element, so both bind to the list's own storage.
        push_list(recording.scalars, value, record_tensor);
    } else if constexpr (kind == ArgumentKind::OptionalTensorList) {
        push_list(recording.scalars, value,
                  [&record_tensor](const auto& element, uint32_t index) { record_tensor(tensor_of(element), index); });
    } else if constexpr (kind == ArgumentKind::Optional) {
        if (holds_payload(value)) {
            record_argument<Role, Position>(recording, *value);
        } else {
            push_absent(recording.scalars, Position);
        }
    } else if constexpr (kind == ArgumentKind::Text) {
        push_text(recording.scalars, text_of(value));
    } else if constexpr (kind == ArgumentKind::Device) {
        recording.scalars.push(slot_of_device(value), crucible::ScalarType2::INT, Role);
    } else if constexpr (kind == ArgumentKind::Generator) {
        push_opaque(recording.scalars, opaque_seed(OpaqueKind::generator));
    } else if constexpr (kind == ArgumentKind::Storage) {
        static_assert(MayOverflow, "a storage is a tensor with no record, and only the tail of an op tells it: set "
                                   "may_overflow of the family of the kernel");
        push_opaque(recording.scalars, opaque_seed(OpaqueKind::storage));
    } else if constexpr (kind == ArgumentKind::Stream) {
        push_opaque(recording.scalars, opaque_seed(OpaqueKind::stream));
    } else if constexpr (kind == ArgumentKind::Bool) {
        recording.scalars.push(value ? 1 : 0, crucible::ScalarType2::BOOL, Role);
    } else if constexpr (kind == ArgumentKind::Integer) {
        recording.scalars.push(static_cast<int64_t>(value), crucible::ScalarType2::INT, Role);
    } else if constexpr (kind == ArgumentKind::Enumerator) {
        recording.scalars.push(static_cast<int64_t>(std::to_underlying(value)), crucible::ScalarType2::INT, Role);
    } else if constexpr (kind == ArgumentKind::Double) {
        recording.scalars.push(::fixy::bit_cast<int64_t>(value), crucible::ScalarType2::FLOAT, Role);
    } else if constexpr (kind == ArgumentKind::Scalar || kind == ArgumentKind::SymInt) {
        with_number(value, [&recording](Number number) { push_number(recording.scalars, number, Role); });
    } else {
        static_assert(kind == ArgumentKind::BoolList || kind == ArgumentKind::IntegerList
                          || kind == ArgumentKind::DoubleList || kind == ArgumentKind::SymIntList
                          || kind == ArgumentKind::ScalarList,
                      "every ArgumentKind must have a branch");
        push_list(recording.scalars, value,
                  [&recording](const auto& element, uint32_t) { record_argument<Role, Position>(recording, element); });
    }
}

// A result that is one scalar.  The boxed fallback reads it off the stack as
// an IValue whose tag gives the element type of its meta (result_type_of).  A
// symbolic number gives no meta.  recording is a Recording, or the LaterResults
// of a second walk.
template <class Recorder, class T>
void record_scalar_result(Recorder& recording, const T& value) {
    constexpr ArgumentKind kind = argument_kind_of<T>();
    if constexpr (kind == ArgumentKind::Bool) {
        recording.add_scalar_output(crucible::ScalarType::Bool);
    } else if constexpr (kind == ArgumentKind::Integer || kind == ArgumentKind::Enumerator) {
        recording.add_scalar_output(crucible::ScalarType::Long);
    } else if constexpr (kind == ArgumentKind::Double) {
        recording.add_scalar_output(crucible::ScalarType::Double);
    } else {
        static_assert(kind == ArgumentKind::Scalar || kind == ArgumentKind::SymInt,
                      "every scalar kind must have a branch");
        with_number(value, [&recording](Number number) {
            for (const crucible::ScalarType dtype : result_type_of(number.kind))
                recording.add_scalar_output(dtype);
        });
    }
}

// One result. The boxed fallback reads return values off the stack, where a
// tuple return has already been flattened into one slot per element, so
// destructuring the tuple reaches the same elements in the same order. A
// result that is neither a tensor, a scalar nor a list of tensors
// contributes nothing, which is what the fallback does with one.
template <class Recorder, class T>
void record_result(Recorder& recording, const T& result) {
    using Result = std::remove_cvref_t<T>;
    if constexpr (argument_kind_of<Result>() == ArgumentKind::Tensor) {
        recording.add_output(result);
    } else if constexpr (is_scalar_kind_v<Result>) {
        record_scalar_result(recording, result);
    } else if constexpr (result_meta_bound_v<Result> == 0) {
        // Nothing to record. Named rather than left to a trailing else so
        // that a tensor-bearing shape cannot fall through here silently.
    } else if constexpr (IsTuple<Result>) {
        with_each_result(result, [&recording](const auto& element) { record_result(recording, element); });
    } else {
        for (const auto& tensor : result)
            recording.add_output(tensor);
    }
}

// Records the results of an operation that found no seat in the walk of
// record_result, in their order, into the run of the operation.  Linear in the
// results.
template <uint32_t Capacity, class Home, class T>
CRUCIBLE_COLD void record_counted_results(Recording<Capacity, true, Home>& recording, const T& result) {
    static_cast<void>(recording.seats.take_unseated_results());
    const auto add = [&recording]<class Result>(Result const& later) noexcept {
        if constexpr (std::same_as<Result, crucible::ScalarType>)
            recording.add_meta_without_seat(crucible::RecordSide::output, scalar_result_meta(later));
        else
            recording.add_without_seat(crucible::RecordSide::output, later);
    };
    LaterResults later_results{.add = add, .left_to_skip = recording.seats.counts().outputs};
    record_result(later_results, result);
}

// Records each result of an operation: the walk of record_result, and then the results
// with no seat.  A usual operation has none of them, and pays one compare.
template <uint32_t Capacity, bool MayOverflow, class Home, class T>
CRUCIBLE_INLINE void record_each_result(Recording<Capacity, MayOverflow, Home>& recording, const T& result) {
    record_result(recording, result);
    if constexpr (MayOverflow) {
        if (recording.seats.overflow().results() != 0) [[unlikely]]
            record_counted_results(recording, result);
    }
}

// =====================================================================
// The recording gate
//
// Three questions, asked in the order the boxed fallback asks them, and shared
// by every kernel rather than compiled into each of them. A null answer
// means the caller redispatches and records nothing.
//
// The producer-thread question is the one that is not about configuration. The
// ring is single-producer and the recorded operation order is the trace's
// identity: it fixes the region content hash, the memory plan and the replay
// order. This runtime's autograd engine runs a backward pass on a worker
// thread of its own by default, and the Crucible key travels there with the
// captured ThreadLocalState, so this handler fires there for every backward
// operation of a model on an accelerator. A foreign thread executes its
// operation and leaves the ring alone. The trace is then short by that
// thread's operations, which is incomplete and reproducible. Recording them
// would be complete and irreproducible, and content addressing, the memory
// plan and bit-exact replay are built on the reproducibility.
//
// A recording session gives the backward window one producer instead of
// widening this gate. It holds the engine on the thread that calls backward()
// for every window, the replayed ones included, so the window arrives here on
// the producer thread and passes. Replay needs that as much as recording does:
// a replayed dispatch records nothing but it advances the replay cursor, and a
// window turned away here leaves the cursor standing still until the next op
// fails its guard. Refer to the serialisation note in
// vessel/torch/crucible_native.py. This question then turns away the sessions
// that do not arm that guard.
//
// The TLS state of PyTorch holds the handle of the Vigil of the thread as the
// bits of its context, which nothing reads as an address.  PyTorch copies the
// TLS state into each ThreadLocalState that it carries to another thread, so a
// copy of the handle can outlive its Vigil.  The table of the handles
// (vigil_handles.h) answers each question of the Vigil: the handle names a
// live Vigil, and the calling thread holds it.  A thread that does not hold
// the handle reads no memory of the Vigil, so a stale copy reads no freed
// memory.  The first op of a handle that no thread holds claims it.
//
// A kernel takes only the recorder of the Vigil (crucible/VigilRecorder.h).
// The dispatch to the Vigil is one function for each family of operators, and
// record_dispatch.h holds its body, so this header includes no other part of a
// Vigil.
// =====================================================================

// The handle of the TLS state.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[tls-state-pytorch]: the TLS state of PyTorch holds the handle as the bits of its context")
[[nodiscard]] CRUCIBLE_HOT VigilHandle handle_of_tls(c10::CrucibleState const& state) noexcept {
    return VigilHandle{std::bit_cast<std::uint64_t>(state.context())};
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The calling thread for an op: whether PyTorch records on it, and its handle.
// with_recorder of vigil_slots.h gives the recorder of its Vigil to a kernel.  The
// fast path of the two is one load of the context, the load of the table, and two
// loads and two compares of the slot.
[[nodiscard]] CRUCIBLE_HOT ThreadOfOp thread_of_op() noexcept {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[gate-reads-recording]: the gate reads the recording state that PyTorch keeps for each thread")
    auto& state = c10::CrucibleState::get_tls_state();
    if (state.mode() == c10::CrucibleMode::INACTIVE) [[likely]]
        return ThreadOfOp{};
    return ThreadOfOp{.recording = ThreadRecording::on, .handle = handle_of_tls(state)};
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// The two functions and the type below read the modes and the dispatch keys
// of PyTorch for one operation, so they are in an ABI region.
//
// The phase of the operation on this thread, for the boxed fallback, which
// reads the gradient mode for no flag of its own and so has no value to
// share.  `is_foreach` is a property of the operator, which the unboxed path
// knows at compile time and the boxed path caches beside the schema hash.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[flags-read-modes]: the flags read the modes and the dispatch keys of PyTorch for an operation")
[[nodiscard]] inline crucible::TrainingPhase training_phase_now(bool is_foreach) noexcept {
    return derive_training_phase(is_foreach, c10::GradMode::is_enabled());
}

// The dispatch keys of PyTorch at the call of a recorded operator, which the
// flags of its entry read (entry_op_flags).  The record functions take this
// type, so their signatures name no type of PyTorch.  It holds one word, and
// it goes in one register.
struct EntryDispatchKeys {
    c10::DispatchKeySet keys{};
};

// The five bits of per-operation context. Mutability is a template parameter
// here and a parsed schema on the boxed path; the generator derives it from
// the same alias annotation FunctionSchema::is_mutable() reads, and the two
// were compared over the 3765 aten schemas the fork registers. The same split
// holds for the fused-kernel question the phase derivation asks: a template
// parameter here, a cached name search on the boxed path, one operator name
// behind both.  Always inline, because the rare entry of a wide operation calls it
// too, and a copy out of line would cost each usual operation the call.
template <bool IsMutable, bool IsForeach>
[[nodiscard, gnu::always_inline]] inline crucible::OpFlags entry_op_flags(EntryDispatchKeys dispatch_keys) noexcept {
    // One read, shared with the phase derivation below rather than repeated
    // inside it.
    const bool grad_enabled = c10::GradMode::is_enabled();
    crucible::OpFlags flags = crucible::OpFlags{}.with_phase(derive_training_phase(IsForeach, grad_enabled));
    if (c10::InferenceMode::is_enabled()) flags = flags.with_inference_mode();
    if (grad_enabled) flags = flags.with_grad_enabled();
    if constexpr (IsMutable) flags = flags.with_mutable();
    if (dispatch_keys.keys.has(c10::DispatchKey::Python)) flags = flags.with_torch_function();
    return flags;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The entry the unboxed path builds for one operator, with each bounded field
// at the largest value it can take. The input and output counts are each at
// most `capacity`, because Recording stops both at its capacity. The scalar
// count is at most kInlineScalars, because write_scalar_slots writes at most
// that many slots, the overflow digest included.
[[nodiscard]] consteval crucible::TraceRing::Entry unboxed_entry_ceiling(crucible::SchemaHash schema_hash,
                                                                         uint32_t capacity) {
    crucible::TraceRing::Entry entry{};
    entry.schema_hash = schema_hash;
    entry.num_inputs = static_cast<uint16_t>(capacity);
    entry.num_outputs = static_cast<uint16_t>(capacity);
    entry.num_scalar_args = kInlineScalars;
    return entry;
}

// Builds the entry and hands it to the Vigil. The schema hash arrives as an
// argument rather than as a template parameter so that one instantiation
// serves every operator of the same capacity, mutability and kernel family,
// which is around a hundred rather than kAtenOpCount.  The dispatch keys of PyTorch
// give the flags of the entry (EntryDispatchKeys).  The nest is the open nest
// of the operation, which names the Vigil and holds the context of its producer
// claim and the depth of the operation.
//
// This header only declares the function, and record_dispatch.h holds its body.
// So a unit with kernels compiles no dispatch of a Vigil, and record_families.cpp
// compiles the body one time for each family.
//
// Never inlined: an inline copy in the kernel of each operator would take the place
// of the one copy of each family.  The attribute used keeps each instance in the
// object of record_families.cpp, where no code calls it.  The function is hidden,
// so each kernel calls it directly and not through the table of the global
// addresses.  GCC reads the attributes of a function template only at its first
// declaration, so they stand here.
template <bool IsMutable, bool IsForeach, uint32_t Capacity, bool MayOverflow, class Home>
[[gnu::noinline, gnu::used, gnu::visibility("hidden")]] void
append_trace_entry(RecordedParts<Capacity, MayOverflow, Home>& recording, crucible::SchemaHash schema_hash,
                   EntryDispatchKeys dispatch_keys, crucible::VigilOpNest const& nest,
                   crucible::ScopeHash scope_hash) noexcept;

// Builds the entry of an operation whose run holds its records, and hands it to
// the Vigil.  Each recording path of the dispatch library calls it after the
// operation ran.  O(the records).  crucible_fallback.cpp holds the body.
[[gnu::visibility("hidden")]] CRUCIBLE_COLD void
append_wide_entry(crucible::SchemaHash schema_hash, crucible::OpFlags op_flags, ScalarArgs<true> const& scalars,
                  TensorOverflow const& overflow, crucible::VigilOpNest const& nest,
                  crucible::ScopeHash scope_hash) noexcept;

// Registers the name of a recorded operator with the schema tables, from the
// thread that holds the producer claim of the recorder.  Cold: a kernel calls it
// one time.  crucible_fallback.cpp holds the body.
[[gnu::visibility("hidden")]] CRUCIBLE_COLD void register_recorded_name(crucible::VigilRecorder& recorder,
                                                                        crucible::InternalSchemaName const& name);

// =====================================================================
// The nest and the slots of one recorded operation
//
// The kernel below gives each operation of PyTorch to run_recorded_op with a
// callable that records its arguments into slots, runs it, and gives it to
// the Vigil.  This part names no type of PyTorch: it opens the nest of the
// operation, which checks the thread one time, and lends the callable its
// slots from a frame of the record stack of the Vigil or from a list on the
// stack of the call.  Ret is the result type of the callable,
// which can be a reference or void.  Each function is inline in the kernel,
// so the record path has no call more than before.
// =====================================================================

// Lends the callable Slots slots from a list on the stack of this call.  The
// list is a window stack, and its foreign door lends its slots to the
// callable, so each path shares one body of the record, and the mint of the
// op takes the one writer of the slots.  The list costs a fill of each of
// its slots.  A new list holds no window, so the window of Slots fits.  An
// operator with an exact bound records here with each call.
template <class Ret, uint32_t Slots, class Record>
CRUCIBLE_INLINE Ret record_on_list(crucible::VigilOpNest const& nest, Record& record) {
    ::foundation::core::WindowStack<crucible::TensorMeta, Slots> list{};
    return list.template with_foreign_window<Slots>(
        [&](auto slots) -> Ret { return record(nest, ::fixy::erase_brand(std::move(slots))); },
        []() -> Ret { ::fixy::unreachable(); });
}

// The list of a deep nest.  The kernel takes this path only when the record
// stack of the Vigil has fewer free slots than Slots, which a deep nest of
// operations needs.  The list is in this function, so the frame of the call
// of the kernel holds no list.
template <class Ret, uint32_t Slots, class Record>
CRUCIBLE_COLD Ret record_on_deep_list(crucible::VigilOpNest const& nest, Record& record) {
    return record_on_list<Ret, Slots>(nest, record);
}

// Runs one operation in the nest of the Vigil, with Slots slots for its
// records.  The nest holds the depth of the operation from here until the
// callable returns or unwinds.  Each operation that the callable runs opens
// its nest inside this one, so it gets a depth one more.  When the operation
// raises, or the Vigil refuses it, the close of the nest gives the opaque op
// in its place (VigilRecorder::with_foreign_op_nest).
//
// With RecordsInFrame, the slots come from a frame of the record stack of the
// Vigil, and else from a list on the stack of this call.  An operation that
// the callable runs opens its frame past these slots, and its frame closes
// before the callable returns.  An unwind of an error of PyTorch closes the
// frame too.  When the stack has fewer free slots than Slots, the slots come
// from record_on_deep_list.  The callable runs the operator and gives its
// result, which can be a reference, so the frame is a foreign frame
// (with_foreign_frame of ValidatedOp.h).
//
// The callable takes the nest, which holds the recorder, the context of the
// producer claim and the depth, and the slots, with the brand of their window
// erased, so each path shares one instance of the body of the record.
template <class Ret, uint32_t Slots, bool RecordsInFrame, class Record>
CRUCIBLE_INLINE Ret run_recorded_op(crucible::VigilRecorder& recorder, Record& record) {
    auto record_nested = [&record] [[gnu::always_inline]] (crucible::VigilOpNest const& nest) -> Ret {
        if constexpr (RecordsInFrame) {
            return nest.record_stack().template with_foreign_frame<Slots>(
                [&](auto slots) -> Ret { return record(nest, ::fixy::erase_brand(std::move(slots))); },
                [&]() -> Ret { return record_on_deep_list<Ret, Slots>(nest, record); });
        } else {
            return record_on_list<Ret, Slots>(nest, record);
        }
    };
    return recorder.with_foreign_op_nest(record_nested);
}

// =====================================================================
// The family of a kernel
//
// One function of the dispatch serves each kernel of the same family
// (append_trace_entry).  The row of the operator and the types of its signature
// give the family.  The kernel below and record_families.cpp both read it here,
// so record_families.cpp makes no kernel class to know a family.
// =====================================================================

struct KernelFamily final {
    // The count of the slots for the records of the inputs and the results.
    uint32_t capacity = 0;

    bool is_mutable = false;

    // One of the fused multi-tensor kernels, which is half of what the phase
    // derivation reads to name an operation an optimizer operation. Constant
    // here, so the derivation folds to a grad-mode question on this path.
    bool is_foreach = false;

    // True when the operator can carry more scalars than the inline slots,
    // more input tensors than the capacity, or more results than the slots after
    // them: a list has no length bound at compile time.  Only such an operator
    // folds the overflow digest and gives a tail (entry_slots.h).
    bool may_overflow = false;
};

// The bounds that the types of a signature give.  Not defined: the
// specialization below takes the signature apart.
template <class Signature>
struct SignatureBounds;

template <class Ret, class... Args>
struct SignatureBounds<Ret(Args...)> final {
    static constexpr uint32_t kResults = result_meta_bound_v<std::remove_cvref_t<Ret>>;
    static constexpr uint32_t kScalars = scalar_bound_v<Args...>;
    // True when an argument is a storage, which no record names.
    static constexpr bool kTakesStorage = (false || ... || (argument_kind_of<Args>() == ArgumentKind::Storage));
};

// The family of the kernel of one row, with the bounds of its signature.  The
// bound of the inputs is exact when no argument is a tensor list: one slot for
// each tensor argument.  A storage has no slot, so its operation always has a
// tensor with no record.
[[nodiscard]] consteval KernelFamily family_of_row(OpEntry const& row, uint32_t result_bound, uint32_t scalar_bound,
                                                   bool takes_storage) noexcept {
    const bool takes_list = row.tensor_list_mask != 0u;
    const uint32_t tensor_args = ::fixy::narrow<uint32_t>(::fixy::popcount(row.tensor_arg_mask))
                                     .expect("the count of the bits of a mask is not negative");
    const uint32_t input_bound = takes_list ? MAX_INLINE_METAS : tensor_args;
    const uint32_t capacity = ::fixy::min(MAX_INLINE_METAS, input_bound + result_bound);
    return KernelFamily{.capacity = capacity,
                        .is_mutable = row.is_mutable,
                        .is_foreach = is_foreach_op_name(row.name),
                        .may_overflow = scalar_bound > kInlineScalars || takes_list || takes_storage
                                     || input_bound > capacity || result_bound == MAX_INLINE_METAS};
}

template <uint32_t TableIndex, class Signature>
inline constexpr KernelFamily kernel_family_v =
    family_of_row(aten_op_row<TableIndex>(), SignatureBounds<Signature>::kResults, SignatureBounds<Signature>::kScalars,
                  SignatureBounds<Signature>::kTakesStorage);

// =====================================================================
// The kernel
// =====================================================================

// The op that takes each tensor which PyTorch made from data of Python, and the op
// that ends torch.tensor and new_tensor.
inline constexpr crucible::SchemaHash kLiftFreshHash = schema_hash_of_name("aten::lift_fresh").value();
inline constexpr crucible::SchemaHash kDetachHash = schema_hash_of_name("aten::detach_").value();

// The step of an op in the make of a tensor from data of Python.
[[nodiscard]] consteval replay::MakeStep make_step_of(crucible::SchemaHash op) noexcept {
    return op == kLiftFreshHash ? replay::MakeStep::lift_fresh
         : op == kDetachHash    ? replay::MakeStep::detach
                                : replay::MakeStep::none;
}

// Not defined: the specialization below takes the signature apart, and a
// Signature that is not a function type is a shape this file does not handle.
template <class Op, uint32_t TableIndex, class Signature>
struct RecordKernel;

template <class Op, uint32_t TableIndex, class Ret, class... Args>
struct RecordKernel<Op, TableIndex, Ret(Args...)> {
    // The row of the operator in the table.
    static constexpr const OpEntry& kRow = aten_op_row<TableIndex>();

    static_assert(call_agrees_with_codegen_v<Op>,
                  "the declared signature of Op::call is not the signature Op::schema declares; the fork's "
                  "operator-header shape changed");
    static_assert(sizeof...(Args) == kRow.arity,
                  "the parameter count of Op::call is not the arity in aten_op_table.h; the table was generated "
                  "against a different revision of the fork than this build compiles");
    static_assert(tensor_argument_mask<Args...>() == kRow.tensor_arg_mask,
                  "the tensor positions read from the C++ parameter types are not the positions the generator read "
                  "from the schema string");
    static_assert(tensor_list_argument_mask<Args...>() == kRow.tensor_list_mask,
                  "the tensor-list positions read from the C++ parameter types are not the positions the generator "
                  "read from the schema string");

    static constexpr crucible::SchemaHash kSchemaHash{kRow.schema_hash};

    // The role of the slots of the argument at Position, of the type Arg.
    template <std::size_t Position, class Arg>
    static constexpr crucible::ScalarRole kArgumentRole = argument_role<Position, Arg>(kSchemaHash);

    // The constants of the family of the kernel (KernelFamily).
    static constexpr KernelFamily kFamily = kernel_family_v<TableIndex, Ret(Args...)>;
    static constexpr bool kIsMutable = kFamily.is_mutable;
    static constexpr bool kIsForeach = kFamily.is_foreach;
    static constexpr bool kMayOverflow = kFamily.may_overflow;
    static constexpr uint32_t kCapacity = kFamily.capacity;

    // append_trace_entry certifies this operator's entries without a runtime
    // check. That is sound only while the ladder accepts the largest entry
    // this operator can build: a schema hash other than zero, both tensor
    // counts at kCapacity, and the scalar count at its saturation point. A
    // change to any of those caps, or to a ladder bound, fails here.
    static_assert(crucible::entry_is_well_formed(unboxed_entry_ceiling(kSchemaHash, kCapacity)),
                  "the trust ladder rejects an entry this operator can build, so append_trace_entry must not skip it");

    // The SchemaTable maps a schema hash to a human name, for the trace reader
    // and for the diagnostic C API in crucible_fallback.cpp. The boxed path
    // fills it the first time it sees an operator; this is that first sighting
    // for the unboxed path.
    //
    // It is a first-record event and not a load-time one.  The global table
    // holds SCHEMA_TABLE_CAP names, fewer than the kAtenOpCount operators, so a
    // registration of each operator at load would end the process.  A
    // registration at the first record also keeps the names of the tables
    // equal to the operators that the run used.
    //
    // A producer thread of a Vigil writes the flag, and the store comes after
    // the registration.  A second store of true writes the same value, so two
    // Vigils on two threads need no other order.  On x86_64 the acquire load
    // and the release store are plain moves.  A registration costs one branch
    // per operator after the first, not one per operation.
    //
    // The flag is a static member of a class template, so CRUCIBLE_PROCESS_WIDE
    // has no effect on it, and each library that instantiates the kernel holds
    // its own flag.  That is correct: the schema tables are process-wide, and a
    // second registration of one name in a second library finds the name there
    // and keeps it.  Only libcrucible_dispatch.so instantiates the kernels.
    static inline ::fixy::Atomic<bool> schema_name_registered{false};

    [[gnu::cold, gnu::noinline]] static void register_schema_name_once(crucible::VigilRecorder& recorder) {
        // The tables take names only from a thread that holds a Vigil's
        // producer claim, which this thread does.  The global table is
        // sealed by now, so the name goes to the late table, which the vessel
        // library reads.  PyTorch's operator names are compiled into the
        // generated headers this table was built from, so crucible produced
        // the name.  The hash and the two parts of the row are constants of the
        // program image, and the constructor of the internal name checks them
        // at compile time.
        register_recorded_name(recorder, crucible::InternalSchemaName{
                                             kSchemaHash, ::fixy::side_as<crucible::side::SchemaBaseName>(kRow.name),
                                             ::fixy::side_as<crucible::side::SchemaOverload>(kRow.overload)});
        schema_name_registered.store_release(true);
    }

    // The Recording of the kernel, on a window whose brand its caller erased.
    using LentRecording = Recording<kCapacity, kMayOverflow, SlotsLent<::foundation::brand::DefaultBrand>>;

    // The count of the slots of a Recording of the kernel.
    static constexpr uint32_t kSlots = LentRecording::kSlots;

    // True when the operator has no exact bound of its records: a tensor-list
    // argument, or a result that is a list.  Then the records go into a frame
    // of the record stack of the Vigil, and no call fills a list of
    // MAX_INLINE_METAS slots.
    static constexpr bool kRecordsInFrame = kCapacity == MAX_INLINE_METAS;

    // The first registration of the name of the operator, before its first
    // record (schema_name_registered above).
    CRUCIBLE_INLINE static void register_schema_name_first(crucible::VigilRecorder& recorder) {
        if (!schema_name_registered.load_acquire()) [[unlikely]]
            register_schema_name_once(recorder);
    }

    // The work before the record of an op: the first registration of its name, and the
    // tensor of a step of a make (replay::keep_made_tensor), which few operators have.
    CRUCIBLE_INLINE static void start_record(crucible::VigilRecorder& recorder, Args const&... args) {
        register_schema_name_first(recorder);
        if constexpr (make_step_of(kSchemaHash) != replay::MakeStep::none)
            replay::keep_made_tensor(make_step_of(kSchemaHash), args...);
    }

    // Outlined so that the not-recording path above stays a gate, a branch and
    // a redispatch. Not cold: when recording is on this is the only path that
    // runs, and `cold` would put it in .text.unlikely on that claim.
    //
    // run_recorded_op opens the nest of the operation and lends the record its
    // slots.  The dispatch to the Vigil stays after the redispatch, so a child
    // gets to the Vigil before its parent, as the replay cursor expects.
    //
    // The functions from here to call take the arguments of an operator of
    // PyTorch and its dispatch keys, so they are in an ABI region.
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[kernel-takes-arguments]: the kernel takes the arguments of an operator of PyTorch and runs it again")
    [[gnu::noinline]] static Ret call_recording(crucible::VigilRecorder& recorder, c10::DispatchKeySet dispatch_keys,
                                                Args... args) {
        start_record(recorder, args...);
        auto record = [&](crucible::VigilOpNest const& nest, auto slots) -> Ret {
            return record_in_slots(nest, dispatch_keys, std::move(slots), args...);
        };
        return run_recorded_op<Ret, kSlots, kRecordsInFrame>(recorder, record);
    }

    // The record of an operator, into the slots of a frame or of a list.  Each
    // caller erases the brand of its window, so each path takes one instance.
    // The body is inline in each caller, because the ABI passes a ViewMut by
    // value in memory.  The path of the frame then has no call, and the copy
    // of the list is in the code of its caller.
    template <class Brand>
    CRUCIBLE_INLINE static Ret record_in_slots(crucible::VigilOpNest const& nest, c10::DispatchKeySet dispatch_keys,
                                               ::fixy::ViewMut<crucible::TensorMeta, Brand, kSlots> metas,
                                               Args... args) {
        Recording<kCapacity, kMayOverflow, SlotsLent<Brand>> recording{std::move(metas), nest};
        return record_operation(nest, dispatch_keys, recording, args...);
    }

    // Records each argument with the role of its position (kArgumentRole), in
    // the order of the arguments, as the boxed fallback reads its stack.
    template <class Home, std::size_t... Positions>
    CRUCIBLE_INLINE static void record_arguments(Recording<kCapacity, kMayOverflow, Home>& recording,
                                                 std::index_sequence<Positions...>, const Args&... args) {
        (record_argument<kArgumentRole<Positions, Args>, uint32_t{Positions}>(recording, args), ...);
    }

    // Records the inputs into the slots of recording, runs the operation,
    // records its results, and gives the operation to the Vigil.  The slots
    // hold the records from the first record_argument to the dispatch, and no
    // other operation writes them in between.
    template <class Home>
    CRUCIBLE_INLINE static Ret record_operation(crucible::VigilOpNest const& nest, c10::DispatchKeySet dispatch_keys,
                                                Recording<kCapacity, kMayOverflow, Home>& recording, Args... args) {
        // Inputs before the operation runs, because an out= argument is
        // written by it.  The role of each argument comes from its type and
        // its position, at compile time.
        record_arguments(recording, std::index_sequence_for<Args...>{}, args...);
        const auto scope_hash = crucible::ScopeHash{c10::CrucibleState::get_tls_state().scope_hash()};

        if constexpr (std::is_void_v<Ret>) {
            Op::redispatch(dispatch_keys & kAfterCrucibleKeyset, args...);
            append_trace_entry<kIsMutable, kIsForeach>(recording, kSchemaHash, EntryDispatchKeys{dispatch_keys}, nest,
                                                       scope_hash);
        } else if constexpr (std::is_reference_v<Ret>) {
            // An in-place or out= operator returns a reference to an argument
            // the caller owns, which outlives this frame. The result is held
            // as a pointer rather than bound to a reference because
            // -Wdangling-reference flags any reference-returning call whose
            // arguments include a temporary, and every operator here takes a
            // DispatchKeySet by value.
            auto* result = &Op::redispatch(dispatch_keys & kAfterCrucibleKeyset, args...);
            record_each_result(recording, *result);
            append_trace_entry<kIsMutable, kIsForeach>(recording, kSchemaHash, EntryDispatchKeys{dispatch_keys}, nest,
                                                       scope_hash);
            return *result;
        } else {
            Ret result = Op::redispatch(dispatch_keys & kAfterCrucibleKeyset, args...);
            record_each_result(recording, result);
            append_trace_entry<kIsMutable, kIsForeach>(recording, kSchemaHash, EntryDispatchKeys{dispatch_keys}, nest,
                                                       scope_hash);
            return result;
        }
    }

    // Registration goes through a captureless lambda rather than TORCH_FN.
    // TORCH_FN reaches c10::KernelFunction::makeFromUnboxedFunction, whose
    // static_assert compares the function pointer with nullptr, and
    // -fno-delete-null-pointer-checks stops GCC folding that comparison to a
    // constant, so the assertion fails on every operator. The build carries
    // that flag on purpose and this library is the one that talks to foreign
    // code, so the flag stays and the registration changes.
    //
    // A captureless lambda is also the form that keeps the call direct.
    // makeFromUnboxedLambda stores an empty functor whose operator() names
    // `call`, so the dispatcher's trampoline calls it directly, where the
    // runtime-function-pointer overload would call through a stored pointer.
    [[nodiscard]] static torch::CppFunction as_cpp_function() {
        return torch::CppFunction(
            [](c10::DispatchKeySet dispatch_keys, Args... args) -> Ret { return call(dispatch_keys, args...); });
    }

    static Ret call(c10::DispatchKeySet dispatch_keys, Args... args) {
        return with_recorder(
            thread_of_op(),
            [&](crucible::VigilRecorder& recorder) -> Ret { return call_recording(recorder, dispatch_keys, args...); },
            [&]() -> Ret { return Op::redispatch(dispatch_keys & kAfterCrucibleKeyset, args...); });
    }
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
};

// The kernel of one table row, with its signature derived rather than named.
template <uint32_t TableIndex, class Op>
using RecordKernelFor = RecordKernel<Op, TableIndex, call_signature<Op>>;

}  // namespace crucible::vessel

#pragma once

// The fields of a tensor descriptor at the border of the process.
//
//   UncheckedTensorMeta      the fields as a writer outside the process gave them
//   decode_tensor_shape(f)   the shape of the fields, or no value
//   decode_tensor_meta(f, p) the TensorMeta of the fields, or no value
//   fields_of(meta)          the fields of a TensorMeta for a reader outside
//
// The two conversions pair the fields of the two classes by name
// (foundation/core/FieldPairs.h).  So a field that a person adds to one class stops
// the build until the other class has it.  The store, the trace file and the C entry
// of the vessel each convert their own record to or from an UncheckedTensorMeta, so
// one check judges each descriptor from outside.

#include <crucible/TensorMeta.h>
#include <crucible/Types.h>

#include <fixy/Core.h>
#include <fixy/Refined.h>
#include <foundation/Simd.h>
#include <foundation/core/FieldPairs.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible {

// The fields of one tensor descriptor as a writer outside the process gave
// them: a C caller of the vessel, a metadata record of a trace file, or the
// image of a descriptor in a region of the store.  No field holds a checked
// claim, so this type is not a TensorMeta, and decode_tensor_meta is the one
// door from it to a TensorMeta.  The data pointer is not a field, because
// only the caller of the door knows if the address has a meaning in this
// process.
//
// The image of the Protocol family of this type has the bytes of the image of
// a TensorMeta, part for part: the pad of the C layout and the hash of the
// grad_fn are local parts, as the local parts of a TensorMeta are.  So the
// reader of the store decodes the image of a TensorMeta as this type.
struct[[= ::fixy::derive_protocol{}]] UncheckedTensorMeta {
    ::fixy::FixedArray<int64_t, kMaxTensorNDim> sizes{};
    ::fixy::FixedArray<int64_t, kMaxTensorNDim> strides{};
    uint8_t ndim = 0;
    int8_t dtype = 0;
    int8_t device_type = 0;
    int8_t device_idx = 0;
    int8_t layout = 0;
    uint8_t requires_grad = 0;
    uint8_t flags = 0;
    uint8_t output_nr = 0;
    int64_t storage_offset = 0;
    uint32_t version = 0;
    // The padding before the storage size.  The door does not read it, and
    // the image does not hold it.
    [[= ::fixy::local_part{}]] uint32_t pad0 = 0;
    uint64_t storage_nbytes = 0;
    // The identity of an autograd object of the process of the writer.  The
    // image does not hold it, so a descriptor of the store has no grad_fn.
    [[= ::fixy::local_part{}]] uint64_t grad_fn_hash = 0;
};

inline TensorShape::TensorShape(UncheckedTensorMeta const& checked_fields) noexcept
    : rank_{::fixy::mint_refined<::fixy::bounded_above<kMaxTensorNDim>>(checked_fields.ndim)} {
    sizes_.set_lanes_(checked_fields.sizes);
    strides_.set_lanes_(checked_fields.strides);
}

// True when the fields of a writer outside the process hold a shape: the rank is
// at most kMaxTensorNDim, each size and each stride below the rank is at most
// kMaxTensorDimExtent, and each lane past the rank is zero.  The function tests
// the rank first, and then each lane of the two blocks in one vector
// compare: one load of each block, one mask of the lanes below the rank, and
// one test of the lanes that break their claim.  So the check of outside
// data costs a few cycles at its boundary.  O(1).
[[nodiscard]] inline bool holds_tensor_shape(UncheckedTensorMeta const& fields) noexcept {
    using Lanes = ::foundation::simd::vec<int64_t, kMaxTensorNDim>;
    const uint8_t ndim = fields.ndim;
    if (ndim > kMaxTensorNDim) return false;
    const Lanes sizes = ::foundation::simd::load<Lanes>(fields.sizes.view());
    const Lanes strides = ::foundation::simd::load<Lanes>(fields.strides.view());
    const auto below_rank = ::foundation::simd::prefix_mask<Lanes>(static_cast<int>(ndim));
    const Lanes bound{kMaxTensorDimExtent};
    const auto past_bound = (sizes > bound) | (strides > bound);
    const auto not_zero = (sizes | strides) != Lanes{int64_t{0}};
    return !::foundation::simd::any_of((past_bound & below_rank) | (not_zero & ~below_rank));
}

// The shape of the fields of a writer outside the process, or no shape when
// holds_tensor_shape refuses them.  O(1).
[[nodiscard]] inline auto decode_tensor_shape(UncheckedTensorMeta const& fields) noexcept {
    using Answer = ::fixy::Option<TensorShape>;
    if (!holds_tensor_shape(fields)) return Answer{::fixy::none};
    return Answer::some(TensorShape{fields});
}

// The fields that the pairs of a descriptor and its fields leave out.  The hash of the
// grad_fn is a local part of both, and it goes from one to the other in one process.
// The fields have no data pointer and no storage generation, and their pad is no value.
using TensorMetaLeftOut =
    ::foundation::core::LeftOut<^^TensorMeta::data_ptr, ^^TensorMeta::storage_generation, ^^UncheckedTensorMeta::pad0>;

// The fields of a record that change from one iteration of a program to the next one, while
// the program does the same.  The compare of two iterations leaves these out
// (crucible/RegionBase.h), and it takes each other field, a new one too.
using ChangesEachIteration = ::foundation::core::LeftOut<
    // The address and the generation of a storage.  The compare reads their pattern: which
    // tensors share a storage.
    ^^TensorMeta::data_ptr, ^^TensorMeta::storage_generation,
    // The count of the writes to the storage, which grows at each step of an optimizer.
    ^^TensorMeta::version>;

// The rule of the pairs of decode_tensor_meta.  Each call that gives no value refuses
// the descriptor.
//
// ScalarType and DeviceType are sparse, and a switch over the element type ends the
// process for a value of no enumerator.  A device and a layout fold into the content
// hash of a node, so a value of no enumerator would change the identity of the node
// with no other sign.  enum_from reads the enumerators by reflection, so a new
// enumerator needs no edit here.
struct TensorMeta::FromCheckedFields {
    using left_out = TensorMetaLeftOut;

    // The lanes and the rank passed holds_tensor_shape, so each call writes its field.
    [[nodiscard]] constexpr bool operator()(::fixy::FixedArray<int64_t, kMaxTensorNDim> const& checked_lanes,
                                            TensorDimArray& lanes) const noexcept {
        lanes.set_lanes_(checked_lanes);
        return true;
    }
    [[nodiscard]] constexpr bool operator()(uint8_t checked_rank, TensorRank& rank) const noexcept {
        rank = TensorRank{::fixy::mint_refined<::fixy::bounded_above<kMaxTensorNDim>>(checked_rank)};
        return true;
    }

    [[nodiscard]] constexpr ::fixy::Option<ScalarType>
    operator()(int8_t number, std::type_identity<ScalarType> /*to*/) const noexcept {
        return ::fixy::enum_from<ScalarType>(number);
    }
    [[nodiscard]] constexpr ::fixy::Option<DeviceType>
    operator()(int8_t number, std::type_identity<DeviceType> /*to*/) const noexcept {
        return ::fixy::enum_from<DeviceType>(number);
    }
    [[nodiscard]] constexpr ::fixy::Option<Layout> operator()(int8_t number,
                                                              std::type_identity<Layout> /*to*/) const noexcept {
        return ::fixy::enum_from<Layout>(number);
    }
    // A bool with another byte than 0 and 1 is undefined behaviour to read.
    [[nodiscard]] constexpr ::fixy::Option<bool> operator()(uint8_t byte,
                                                            std::type_identity<bool> /*to*/) const noexcept {
        if (byte > 1) return ::fixy::none;
        return ::fixy::some(byte == 1);
    }
    [[nodiscard]] constexpr ::fixy::Option<TensorFlags>
    operator()(uint8_t byte, std::type_identity<TensorFlags> /*to*/) const noexcept {
        return TensorFlags::from_byte(byte);
    }
    [[nodiscard]] constexpr GradFnHash operator()(uint64_t hash, std::type_identity<GradFnHash> /*to*/) const noexcept {
        return ::crucible::grad_fn_hash(hash);
    }
};

// The words of a descriptor, for the fields of it or for a record with the same words,
// such as the record of the C entry.  Left names the fields that the pairs leave out.
template <class Left>
struct TensorMetaWords {
    using left_out = Left;

    [[nodiscard]] constexpr ::fixy::FixedArray<int64_t, kMaxTensorNDim>
    operator()(TensorDimArray const& block,
               std::type_identity<::fixy::FixedArray<int64_t, kMaxTensorNDim>> /*to*/) const noexcept {
        ::fixy::FixedArray<int64_t, kMaxTensorNDim> lanes{};
        lanes.copy_from(block.lanes());
        return lanes;
    }
    [[nodiscard]] constexpr uint8_t operator()(TensorRank const& rank,
                                               std::type_identity<uint8_t> /*to*/) const noexcept {
        return rank.count();
    }
    [[nodiscard]] constexpr int8_t operator()(ScalarType dtype, std::type_identity<int8_t> /*to*/) const noexcept {
        return std::to_underlying(dtype);
    }
    [[nodiscard]] constexpr int8_t operator()(DeviceType type, std::type_identity<int8_t> /*to*/) const noexcept {
        return std::to_underlying(type);
    }
    [[nodiscard]] constexpr int8_t operator()(Layout layout, std::type_identity<int8_t> /*to*/) const noexcept {
        return std::to_underlying(layout);
    }
    [[nodiscard]] constexpr uint8_t operator()(bool is_set, std::type_identity<uint8_t> /*to*/) const noexcept {
        return is_set ? uint8_t{1} : uint8_t{0};
    }
    [[nodiscard]] constexpr uint8_t operator()(TensorFlags flags, std::type_identity<uint8_t> /*to*/) const noexcept {
        return flags.bits();
    }
    [[nodiscard]] constexpr uint64_t operator()(GradFnHash hash, std::type_identity<uint64_t> /*to*/) const noexcept {
        return raw_grad_fn_hash(hash);
    }
};

// The fields of a descriptor for a reader outside the process: the inverse of
// decode_tensor_meta.  The data pointer and the storage generation are not in them.
[[nodiscard]] inline UncheckedTensorMeta fields_of(TensorMeta const& meta) noexcept {
    return ::foundation::core::gather_fields<UncheckedTensorMeta, TensorMetaWords<TensorMetaLeftOut>>(meta);
}

// The TensorMeta of the fields, with data_ptr as its data pointer, or no value
// when a field breaks a claim of the type: an Option of a TensorMeta.  The claims are:
//
//   - the rank is at most kMaxTensorNDim
//   - each size and each stride below the rank is at most kMaxTensorDimExtent
//   - each lane past the rank holds zero, so equal descriptors write equal bytes
//   - the element type, the device and the layout each name an enumerator
//   - the device index is -1 for the host, or zero or more.  The door
//     stores -1 for each index of the host (normalize_device_index)
//   - the gradient byte is 0 or 1, because a bool with another byte is
//     undefined behaviour to read
//   - no reserved bit of the flags is set.
//
// The storage generation of the TensorMeta stays zero, because a writer
// outside the process gives no generation.  Linear in kMaxTensorNDim.
[[nodiscard]] inline auto decode_tensor_meta(UncheckedTensorMeta const& fields,
                                             ::fixy::Option<TensorDataKey> data_ptr) noexcept {
    using Answer = ::fixy::Option<TensorMeta>;
    if (!holds_tensor_shape(fields) || fields.device_idx < -1) return Answer{::fixy::none};
    TensorMeta read{};
    const bool is_taken = ::foundation::core::scatter_fields<TensorMeta::FromCheckedFields>(fields, read);
    // The result is a value of its own, so GCC holds its words in registers and writes
    // each of them one time.  A change of read itself puts its bytes on the stack, and the
    // copy into the answer then waits for them.
    TensorMeta meta{read};
    // The record keeps one index for the host, so each stored device is the
    // device that device_of gives.
    meta.device_idx = normalize_device_index(read.device_type, fields.device_idx);
    meta.data_ptr = data_ptr;
    return is_taken ? Answer::some(meta) : Answer{::fixy::none};
}

}  // namespace crucible

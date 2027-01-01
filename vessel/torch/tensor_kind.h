#pragma once

// The kind of a tensor of PyTorch at the entry of the record path, and the
// proof that the record path can read the tensor.
//
// Why a classifier
//
//   The record path reads each tensor of an op in a noexcept path.  Many
//   accessors of c10::TensorImpl throw for some kinds of tensor, and an error
//   of c10 or of Python then ends the process.  Others give a false value, or
//   change the tensor.  DispatchKey::Crucible is the highest functionality key,
//   so the record kernel sees each tensor as the caller made it: a functorch
//   wrapper, a functional wrapper, a Python subclass, a fake tensor, a nested
//   tensor and each other kind.  The accessors that the record path reads, and
//   the kinds that break each one, in PyTorch 2.16.0:
//
//     sizes, dim, storage_offset   a custom sizes policy calls a virtual: a
//                                  nested tensor and a batched nested tensor
//                                  throw, a Python subclass calls Python, and a
//                                  symbolic tensor adds guards to its shape
//                                  environment or throws
//     strides, is_contiguous       a custom strides policy: sparse, undefined
//                                  and Python subclasses throw or call Python
//     layout, device               a custom policy calls Python, or gives the
//                                  fake device of a fake tensor
//     data_ptr (mutable_data)      throws with no storage (functorch batched
//                                  and grad wrappers, a released storage) or
//                                  with a throw flag of the storage, and
//                                  materializes a copy-on-write storage
//     storage, storage().nbytes    throws when the storage refuses access, and
//                                  for a symbolic size of the storage
//     current_version              throws for a tensor with no version counter:
//                                  an inference tensor, and one that got the
//                                  data of a normal tensor
//
//   classify_tensor reads only flags, and no accessor that can throw or call
//   Python.
//
// The policies of a tensor
//
//   A tensor whose class has __torch_dispatch__ carries the Python key, so
//   classify_tensor refuses it before a read of its shape.  Its policy can give
//   other sizes than the tensor stores.
//
//   A tensor of a supported kind can hold a policy too, and PyTorch has no
//   getter for that flag: Tensor._make_subclass gives a size, stride or device
//   policy to a class with no __torch_dispatch__.  Such a policy has no answer.
//   The accessor finds no Python key and raises an internal error of PyTorch,
//   which eager PyTorch gives to the program at each op that reads the shape.
//   So each read here takes the accessor of c10::TensorImpl that asks no policy,
//   such as sizes_default.  It gives what the tensor stores, and the op then
//   raises its own error outside of the noexcept path.
//
// The supported kinds
//
//   Undefined, Dense, DenseInference and WrappedNumber.  Each other kind is a
//   refusal reason: the record path records nothing for the op, and the op
//   runs eagerly.  A dense tensor carries only the functionality keys of
//   kDenseFunctionalityKeys, and a backend other than Meta and Lazy.  The set
//   is an allowlist, so a new kind of PyTorch is refused by default.
//
// The door
//
//   mint_supported_tensor is the only door to SupportedTensor.  It gives the
//   kind of a refused tensor as its error.  The readers of the record path
//   take a SupportedTensor, and SupportedTensor gives no at::Tensor back, so a
//   reader cannot reach a throwing accessor.

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>

#include <crucible/TensorMeta.h>

#include <ATen/core/Tensor.h>
#include <c10/core/DispatchKeySet.h>
#include <c10/core/StorageImpl.h>
#include <c10/core/TensorImpl.h>
#include <torch/csrc/autograd/variable.h>

#include <cstdint>

namespace crucible::vessel {

// The kind of a tensor at the entry of the record path.  The first four kinds
// are supported.  Each other kind names the reason of a refusal.
//
// The kind has 64 bits, so a SupportedTensor is two whole words with no
// padding.  Each of them passes in a register.  A kind of one byte goes through
// the frame, and the load of its word waits for the store of the byte.
enum class TensorKind : uint64_t {
    // No tensor: an absent optional tensor.  A record holds no meta for it.
    Undefined,
    // A strided tensor with a storage of its own and concrete sizes.
    Dense,
    // A dense tensor of torch.inference_mode, which tracks no version.
    DenseInference,
    // A Python number that PyTorch wraps into a CPU tensor of rank zero.  A
    // symbolic number gives such a tensor too, with a placeholder as its value.
    // Eager computes with the same placeholder, so the record holds its number.
    WrappedNumber,
    // A nested tensor, or a batched nested tensor.
    Nested,
    // A tensor with symbolic sizes or strides.
    SymbolicShape,
    // A tensor with concrete sizes over a storage of a symbolic size.
    SymbolicStorage,
    // A tensor of a Python subclass: a wrapper subclass, a fake tensor or a
    // jagged nested tensor.
    PythonSubclass,
    // A fake tensor of C++ with no Python key.
    Fake,
    // A tensor of the functionalization pass.
    Functional,
    // A tensor of vmap of torch.func.
    FunctorchBatched,
    // A tensor of grad, jvp or vjp of torch.func.
    FunctorchGradWrapper,
    // A tensor of the legacy vmap.
    LegacyBatched,
    // A sparse tensor of the COO layout.
    Sparse,
    // A sparse tensor of a compressed layout: CSR, CSC, BSR or BSC.
    SparseCompressed,
    // An opaque tensor of the MKLDNN layout.
    Mkldnn,
    // A quantized tensor.
    Quantized,
    // An efficient zero tensor, which has no data.
    ZeroTensor,
    // A tensor of the meta device, which has no data.
    Meta,
    // A tensor of the lazy backend.
    Lazy,
    // A dense tensor with no storage, such as a released storage.
    NoStorage,
    // A dense tensor whose storage throws on a read of its data address.
    GuardedStorage,
    // A dense tensor whose storage materializes on a mutable read, such as a
    // copy-on-write storage.
    CopyOnWrite,
    // A dense tensor of a rank past kMaxTensorNDim.
    RankPastLimit,
    // A tensor with a functionality key that no other kind names.
    OtherKeys,
};

// The count of the kinds.  The last enumerator is OtherKeys.
inline constexpr uint32_t kTensorKindCount = static_cast<uint32_t>(TensorKind::OtherKeys) + 1;

// True for a kind that the record path reads.
[[nodiscard]] constexpr bool is_supported_kind(TensorKind kind) noexcept {
    return kind == TensorKind::Undefined || kind == TensorKind::Dense || kind == TensorKind::DenseInference
        || kind == TensorKind::WrappedNumber;
}

// The bits of the gradient state of a tensor.  A tensor with no autograd metadata, as each
// result of an op under no_grad, has none of them.
namespace grad_state {
inline constexpr uint8_t REQUIRES_GRAD = 1 << 0;
inline constexpr uint8_t HAS_GRAD_FN = 1 << 1;
// A tangent of forward-mode differentiation, as the result of
// torch.autograd.forward_ad.make_dual holds one.  A replay calls the kernels at the CPU key
// and computes no tangent.
inline constexpr uint8_t HAS_TANGENT = 1 << 2;
// A view that asks for a gradient by itself, while its base asks for none.  PyTorch gives a view
// of a view the same base, so a view of this tensor asks for none.  A view of each other tensor
// asks as the tensor does.
inline constexpr uint8_t ASKS_ALONE = 1 << 3;

// The bits of the facts that hold.  Few tensors have one, so each bit has a branch.
[[nodiscard]] CRUCIBLE_INLINE constexpr uint8_t bits_of(bool requires_grad, bool has_grad_fn,
                                                        bool has_tangent) noexcept {
    uint8_t bits = 0;
    if (requires_grad) bits = REQUIRES_GRAD;
    if (has_grad_fn) bits |= HAS_GRAD_FN;
    if (has_tangent) bits |= HAS_TANGENT;
    return bits;
}
}  // namespace grad_state

// The access of a prefetch for a read.
inline constexpr ::foundation::core::PrefetchAccess kPrefetchRead = ::foundation::core::PrefetchAccess::read;

// The facts of a tensor of a supported kind beside its sizes and its strides: the address of
// its storage, the word of its key set, its storage offset, the bits of its gradient state,
// its rank, and its element type and its device as the integers of their PyTorch enums.  The
// key set holds the negative and the conjugate bit, the layout and each kind that has a
// functionality key.  It does not hold the kind WrappedNumber, which is a flag of the
// TensorImpl.  The facts do not hold the version, the size of the storage or a hook.  So equal
// facts, sizes and strides of one tensor tell what a kernel of a plan reads of it, apart from
// its bytes (with_tensor_facts).
struct TensorFacts {
    ::fixy::AddressKey storage = ::fixy::AddressKey::of_null();
    uint64_t keys = 0;
    int64_t storage_offset = 0;
    uint32_t grad_bits = 0;
    uint8_t ndim = 0;
    int8_t dtype = 0;
    int8_t device_type = 0;
    int8_t device_index = 0;

    [[nodiscard]] bool operator==(TensorFacts const&) const noexcept = default;
};

// Counts one refusal of a tensor of the kind, for the C entry
// crucible_dispatch_tensor_refusal_entry.  crucible_fallback.cpp holds the
// counts of the process.  Cold: a refused tensor is rare, and its op runs
// eagerly.
CRUCIBLE_COLD void count_tensor_refusal(TensorKind kind) noexcept;

// The functionality keys and the backends of PyTorch name the kinds, so the
// classifier is in an ABI region.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[classifier-reads-dispatch]: the classifier reads the dispatch keys and the flags of a TensorImpl of PyTorch")

// The functionality keys of a dense tensor of this build: the dense backend,
// the conjugate and the negative views, autograd, and the autocast key of each
// backend.  test_vessel_tensor_kind builds plain tensors and makes sure that
// each one classifies as Dense, so a key of a plain tensor that this set
// misses fails a test.
inline constexpr c10::DispatchKeySet kDenseFunctionalityKeys =
    c10::DispatchKeySet({c10::DispatchKey::Dense, c10::DispatchKey::Conjugate, c10::DispatchKey::Negative,
                         c10::DispatchKey::ADInplaceOrView, c10::DispatchKey::AutogradFunctionality})
    | c10::autocast_dispatch_keyset;

// The keys whose absence makes a tensor an inference tensor (is_inference of
// c10::TensorImpl): no autograd key and no ADInplaceOrView key.
inline constexpr c10::DispatchKeySet kInferenceAbsentKeys = c10::autograd_dispatch_keyset_with_ADInplaceOrView;

// True when the key set holds each functionality key of the kind.
[[nodiscard]] constexpr bool has_key(c10::DispatchKeySet keys, c10::DispatchKey key) noexcept {
    return keys.has_all(c10::DispatchKeySet(key));
}

// The kind of a tensor with a functionality key that kDenseFunctionalityKeys
// does not hold.  The first key of the list that the set holds names the kind.
// Cold: such a tensor is refused.
[[nodiscard]] CRUCIBLE_COLD inline TensorKind kind_of_other_keys(c10::DispatchKeySet keys) noexcept {
    using c10::DispatchKey;
    if (has_key(keys, DispatchKey::Python) || has_key(keys, DispatchKey::PythonTLSSnapshot))
        return TensorKind::PythonSubclass;
    if (has_key(keys, DispatchKey::Fake)) return TensorKind::Fake;
    if (has_key(keys, DispatchKey::Functionalize)) return TensorKind::Functional;
    if (has_key(keys, DispatchKey::FuncTorchGradWrapper)) return TensorKind::FunctorchGradWrapper;
    if (has_key(keys, DispatchKey::BatchedNestedTensor)) return TensorKind::Nested;
    if (has_key(keys, DispatchKey::FuncTorchBatched)) return TensorKind::FunctorchBatched;
    if (has_key(keys, DispatchKey::Batched)) return TensorKind::LegacyBatched;
    if (has_key(keys, DispatchKey::NestedTensor) || has_key(keys, DispatchKey::AutogradNestedTensor))
        return TensorKind::Nested;
    if (has_key(keys, DispatchKey::Sparse)) return TensorKind::Sparse;
    if (has_key(keys, DispatchKey::SparseCsr)) return TensorKind::SparseCompressed;
    if (has_key(keys, DispatchKey::MkldnnCPU)) return TensorKind::Mkldnn;
    if (has_key(keys, DispatchKey::Quantized)) return TensorKind::Quantized;
    if (has_key(keys, DispatchKey::ZeroTensor)) return TensorKind::ZeroTensor;
    return TensorKind::OtherKeys;
}

// The kind of the storage of a dense tensor: Dense when the record path can
// read its data address and its size with no throw and no change, and else the
// reason.  The reads are flags and the device of the c10::StorageImpl.
// sym_nbytes gives its size by value, and flatten puts the copy and its release
// in line, so a tensor with a plain size pays no call.
//
// The device of the storage can differ from the keys of the tensor.  A Meta
// kernel that makes a view of a fake tensor of C++ gives the view the key of the
// CPU with no key Fake, over a storage of the meta device.  Such a storage has no
// data, so the storage tells the kind.
[[nodiscard]] CRUCIBLE_FLATTEN CRUCIBLE_INLINE TensorKind kind_of_storage(c10::TensorImpl const& impl) noexcept {
    if (!impl.unsafe_storage()) [[unlikely]]
        return TensorKind::NoStorage;
    c10::StorageImpl const& storage = *impl.unsafe_storage().unsafeGetStorageImpl();
    if (storage.throw_on_immutable_data_ptr() || storage.throw_on_mutable_data_ptr()) [[unlikely]]
        return TensorKind::GuardedStorage;
    if (storage.has_materializer()) [[unlikely]]
        return TensorKind::CopyOnWrite;
    if (storage.sym_nbytes().is_heap_allocated()) [[unlikely]]
        return TensorKind::SymbolicStorage;
    if (storage.device_type() == c10::DeviceType::Meta) [[unlikely]]
        return TensorKind::Meta;
    return TensorKind::Dense;
}

// The kind of a tensor, from flags only: one load of the key set, two bits of
// the TensorImpl, and four flags and the device of its storage.  No read calls a
// virtual function of a subclass or Python.  A null impl is no tensor.
[[nodiscard]] CRUCIBLE_INLINE TensorKind classify_tensor(c10::TensorImpl const& impl) noexcept {
    const c10::DispatchKeySet keys = impl.key_set();
    if ((keys - kDenseFunctionalityKeys).highestFunctionalityKey() != c10::DispatchKey::Undefined) [[unlikely]]
        return kind_of_other_keys(keys);
    if (keys.has_backend(c10::BackendComponent::MetaBit)) [[unlikely]]
        return TensorKind::Meta;
    if (keys.has_backend(c10::BackendComponent::LazyBit)) [[unlikely]]
        return TensorKind::Lazy;
    if (!impl.dtype_initialized()) [[unlikely]]
        return TensorKind::OtherKeys;
    if (impl.has_symbolic_sizes_strides()) [[unlikely]]
        return TensorKind::SymbolicShape;
    if (impl.dim_default() > int64_t{::crucible::kMaxTensorNDim}) [[unlikely]]
        return TensorKind::RankPastLimit;
    const TensorKind storage = kind_of_storage(impl);
    if (storage != TensorKind::Dense) [[unlikely]]
        return storage;
    if (impl.is_wrapped_number()) [[unlikely]]
        return TensorKind::WrappedNumber;
    if (!keys.has_any(kInferenceAbsentKeys)) [[unlikely]]
        return TensorKind::DenseInference;
    return TensorKind::Dense;
}

// True when the metadata holds a tangent of its own tensor.
[[nodiscard]] CRUCIBLE_INLINE bool has_own_tangent(torch::autograd::AutogradMeta const& meta) noexcept {
    return meta.fw_grad_ != nullptr && !meta.fw_grad_->empty();
}

// The bits of the gradient state of a view that autograd knows.  PyTorch asks the base of such
// a view too.  So a write into the base alone, such as base.requires_grad_(), changes the state
// of the view.  Out of line, because few tensors that a program holds are views.  The metadata
// of the tensor has the mark of a view.
[[nodiscard]] CRUCIBLE_NOINLINE inline uint8_t gradient_bits_of_view(at::Tensor const& tensor) noexcept {
    auto const* const view = torch::autograd::impl::get_view_autograd_meta(tensor);
    CRUCIBLE_PRE(view != nullptr);
    torch::autograd::AutogradMeta const* const base =
        view->has_fw_view() ? torch::autograd::impl::get_autograd_meta(view->get_forward_view().base_) : nullptr;
    const bool asks = view->requires_grad();
    const bool asks_alone = asks && view->has_bw_view() && !view->get_backward_view().base_.requires_grad();
    const uint8_t bits = grad_state::bits_of(asks, view->grad_fn_.defined(),
                                             has_own_tangent(*view) || (base != nullptr && has_own_tangent(*base)));
    return asks_alone ? bits | grad_state::ASKS_ALONE : bits;
}

// The bits of the gradient state of a defined tensor (grad_state), from one read of its
// autograd metadata.  The qualified name calls the inline accessor of a tensor that is no view,
// with no look into the table of its class.
[[nodiscard]] CRUCIBLE_INLINE uint8_t gradient_bits_of(at::Tensor const& tensor) noexcept {
    torch::autograd::AutogradMeta const* const meta = torch::autograd::impl::get_autograd_meta(tensor);
    if (meta == nullptr) return 0;
    if (meta->is_view_) [[unlikely]]
        return gradient_bits_of_view(tensor);
    return grad_state::bits_of(meta->torch::autograd::AutogradMeta::requires_grad(), meta->grad_fn_.defined(),
                               has_own_tangent(*meta));
}

// The proof that the record path can read a tensor: a tensor of a supported
// kind.  It reaches the tensor of its caller, and it lives in the frame of the
// read, so the tensor outlives it.  Each read of the shape takes the accessor of
// c10::TensorImpl that asks no policy (the policies of a tensor), and no read
// throws.
class SupportedTensor {
public:
    SupportedTensor(SupportedTensor&&) noexcept = default;
    SupportedTensor(const SupportedTensor&) = delete("a proof of a tensor names one read of one tensor");
    SupportedTensor& operator=(const SupportedTensor&) = delete("a proof of a tensor names one read of one tensor");
    SupportedTensor& operator=(SupportedTensor&&) = delete("a proof of a tensor names one read of one tensor");
    ~SupportedTensor() = default;

    [[nodiscard]] TensorKind kind() const noexcept { return kind_; }
    [[nodiscard]] bool is_defined() const noexcept { return kind_ != TensorKind::Undefined; }
    [[nodiscard]] bool is_wrapped_number() const noexcept { return kind_ == TensorKind::WrappedNumber; }

    // The rank, at most kMaxTensorNDim: the mint refuses a larger rank.
    [[nodiscard]] uint8_t rank() const noexcept {
        CRUCIBLE_PRE(is_defined());
        return static_cast<uint8_t>(impl_().dim_default());
    }

    // The sizes and the strides, each of length rank().  The views live as
    // long as the tensor keeps its shape.
    [[nodiscard]] ::fixy::View<int64_t const> sizes() const noexcept {
        CRUCIBLE_PRE(is_defined());
        const c10::IntArrayRef sizes = impl_().sizes_default();
        return ::fixy::mint_foreign_view(sizes.data(), ::fixy::ElementCount{sizes.size()});
    }
    [[nodiscard]] ::fixy::View<int64_t const> strides() const noexcept {
        CRUCIBLE_PRE(is_defined());
        const c10::IntArrayRef strides = impl_().strides_default();
        return ::fixy::mint_foreign_view(strides.data(), ::fixy::ElementCount{strides.size()});
    }

    [[nodiscard]] int64_t storage_offset() const noexcept { return impl_().storage_offset_default(); }
    [[nodiscard]] c10::ScalarType scalar_type() const noexcept { return tensor_->scalar_type(); }
    // The device of the storage, from which PyTorch takes the device of each
    // tensor that has one.
    [[nodiscard]] c10::Device device() const noexcept {
        CRUCIBLE_PRE(is_defined());
        return storage_().device();
    }
    [[nodiscard]] bool requires_grad() const noexcept { return tensor_->requires_grad(); }
    [[nodiscard]] bool is_leaf() const noexcept { return tensor_->is_leaf(); }
    [[nodiscard]] bool is_neg() const noexcept { return tensor_->is_neg(); }
    [[nodiscard]] bool is_conj() const noexcept { return tensor_->is_conj(); }
    [[nodiscard]] bool is_contiguous() const noexcept {
        return impl_().is_contiguous_default(c10::MemoryFormat::Contiguous);
    }

    // The address of the first element: the address of the storage plus the
    // offset, as data_impl of c10::TensorImpl computes it, with no mutable
    // read, so the read never materializes the storage.  Null for a tensor of
    // no element, whose storage can be null.
    [[nodiscard]] CRUCIBLE_INLINE void* data_address() const noexcept {
        CRUCIBLE_PRE(is_defined());
        if (impl_().numel_default() == 0) return nullptr;
        const std::size_t offset_bytes =
            impl_().itemsize()
            * ::fixy::narrow<std::size_t>(storage_offset()).expect("a storage offset is not negative");
        return static_cast<char*>(storage_base()) + offset_bytes;
    }

    // The storage, the address of its first byte and its size in bytes.  A
    // supported kind other than Undefined has a storage, its data pointer
    // reads with no throw, and its size is concrete.
    [[nodiscard]] c10::StorageImpl const& storage_impl() const noexcept {
        CRUCIBLE_PRE(is_defined());
        return storage_();
    }
    [[nodiscard]] void* storage_base() const noexcept {
        CRUCIBLE_PRE(is_defined());
        return storage_().data_ptr().get();
    }
    [[nodiscard]] size_t storage_nbytes() const noexcept {
        CRUCIBLE_PRE(is_defined());
        return storage_().nbytes();
    }

    // The bytes of one element and of all elements, and whether they lie on the host.
    [[nodiscard]] std::size_t item_bytes() const noexcept { return impl_().itemsize(); }
    [[nodiscard]] std::size_t byte_count() const noexcept { return tensor_->nbytes(); }
    [[nodiscard]] bool is_on_host() const noexcept { return device().is_cpu(); }
    // The bytes of a contiguous tensor on the host whose storage holds each of them.
    [[nodiscard]] ::fixy::View<std::byte const> bytes() const noexcept {
        CRUCIBLE_PRE(is_on_host() && is_contiguous());
        return ::fixy::mint_foreign_view(static_cast<std::byte const*>(data_address()),
                                         ::fixy::ElementCount{byte_count()});
    }

    // The version of the tensor, or 0 for a tensor with no version counter.  Only
    // the counter tells that.  An inference tensor has none, and it keeps none
    // when the program gives it the data of a normal tensor (tensor.data = other),
    // although it then has the dispatch keys of a normal tensor.
    //
    // So 0 does not tell that the tensor had no write.  No guard, no hash and no
    // replay reads a version (fill_zeroed_meta of record_kernel.h).
    [[nodiscard]] uint32_t version() const noexcept {
        c10::VariableVersion const& counter = impl_().version_counter();
        return counter.enabled() ? counter.current_version() : 0;
    }

    // The autograd metadata and the node of the gradient, or null.
    [[nodiscard]] torch::autograd::AutogradMeta const* autograd_meta() const noexcept {
        if (impl_().autograd_meta() == nullptr) return nullptr;
        return torch::autograd::impl::get_autograd_meta(*tensor_);
    }
    // The bits of the gradient state of a defined tensor (grad_state).
    [[nodiscard]] uint8_t gradient_bits() const noexcept {
        CRUCIBLE_PRE(is_defined());
        return gradient_bits_of(*tensor_);
    }
    [[nodiscard]] torch::autograd::Node* grad_fn() const noexcept {
        if (impl_().autograd_meta() == nullptr) return nullptr;
        return torch::autograd::impl::grad_fn_unsafe(*tensor_);
    }

    // The count of the objects that hold the storage of a defined tensor: each
    // tensor on it, and its object of Python when has_storage_object() holds.  A
    // storage has that object from the first untyped_storage() on, and keeps it as
    // long as it lives.
    [[nodiscard]] uint64_t storage_use_count() const noexcept {
        CRUCIBLE_PRE(is_defined());
        return tensor_->storage().use_count();
    }
    [[nodiscard]] bool has_storage_object() const noexcept {
        CRUCIBLE_PRE(is_defined());
        return storage_().pyobj_slot()->load_pyobj() != nullptr;
    }

    // The one element of a wrapped number, of the element type T of its
    // scalar type.  The data of a wrapped number is on the host.  The caller
    // tests the scalar type first, so the typed read of PyTorch, which checks
    // the type against T, does not throw, and it reads the const data, which
    // never materializes the storage.
    template <class T>
    [[nodiscard]] T wrapped_value() const noexcept {
        CRUCIBLE_PRE(is_wrapped_number());
        return *tensor_->const_data_ptr<T>();
    }

private:
    SupportedTensor(at::Tensor const& tensor, TensorKind kind) noexcept
        : tensor_{::fixy::erase_brand(::fixy::to(tensor))}, kind_{kind} {}

    [[nodiscard]] c10::TensorImpl const& impl_() const noexcept { return *tensor_->unsafeGetTensorImpl(); }
    [[nodiscard]] c10::StorageImpl const& storage_() const noexcept {
        return *impl_().unsafe_storage().unsafeGetStorageImpl();
    }

    // A Result of SupportedTensor needs the full class, so the friend
    // declaration of the mint deduces its return type, and the definition
    // below gives it.
    friend auto mint_supported_tensor(at::Tensor const& tensor) noexcept;

    ::fixy::Ref<at::Tensor const> tensor_;
    TensorKind kind_ = TensorKind::Undefined;
};

// The proof that the record path can read tensor, or the kind of a refused
// tensor.  An undefined tensor gives the kind Undefined, which reads nothing.
// One classify_tensor.
//
// The mint runs for each tensor of each recorded op.  GCC keeps the mint and
// data_address out of line in the kernels, and then each tensor pays a call
// and a Result in memory.  So the mint, the classifier and data_address are
// always inline.
[[nodiscard]] CRUCIBLE_INLINE auto mint_supported_tensor(at::Tensor const& tensor) noexcept {
    using Minted = ::fixy::Result<SupportedTensor, TensorKind>;
    if (!tensor.defined()) return Minted{SupportedTensor{tensor, TensorKind::Undefined}};
    const TensorKind kind = classify_tensor(*tensor.unsafeGetTensorImpl());
    if (!is_supported_kind(kind)) [[unlikely]]
        return Minted{::fixy::err(kind)};
    return Minted{SupportedTensor{tensor, kind}};
}

// Gives body(facts, sizes, strides) for a defined tensor, or false for one with symbolic sizes
// and for one whose storage is not dense (kind_of_storage).
//
// A replay compares the tensors that its plan holds on each call, and this door reads each
// field one time and mints no proof.  A tensor of a supported kind has facts.  A later read of
// it with equal facts tells a supported kind too: the key set, the element type and the rank
// are equal, and the storage is dense again.  The one call into PyTorch comes first, so no
// other read lives across it.  The views live as long as the tensor keeps its shape.
template <class Body>
[[nodiscard]] CRUCIBLE_INLINE bool with_tensor_facts(at::Tensor const& tensor, Body&& body) noexcept {
    const uint8_t grad_bits = gradient_bits_of(tensor);
    c10::TensorImpl const& impl = *tensor.unsafeGetTensorImpl();
    if (impl.has_symbolic_sizes_strides() || kind_of_storage(impl) != TensorKind::Dense) [[unlikely]]
        return false;
    c10::StorageImpl const& storage = *impl.unsafe_storage().unsafeGetStorageImpl();
    const c10::IntArrayRef sizes = impl.sizes_default();
    const c10::IntArrayRef strides = impl.strides_default();
    return body(TensorFacts{.storage = ::fixy::mint_address_key(storage.data_ptr().get()),
                            .keys = impl.key_set().raw_repr(),
                            .storage_offset = impl.storage_offset_default(),
                            .grad_bits = grad_bits,
                            .ndim = ::fixy::saturating_narrow<uint8_t>(sizes.size()),
                            .dtype = static_cast<int8_t>(tensor.scalar_type()),
                            .device_type = static_cast<int8_t>(storage.device_type()),
                            .device_index = storage.device().index()},
                ::fixy::mint_foreign_view(sizes.data(), ::fixy::ElementCount{sizes.size()}),
                ::fixy::mint_foreign_view(strides.data(), ::fixy::ElementCount{strides.size()}));
}

// Asks the cache for the TensorImpl of a defined tensor, whose three lines the mint and the
// reads of the place of the tensor take.
CRUCIBLE_INLINE void prefetch_tensor(at::Tensor const& tensor) noexcept {
    c10::TensorImpl const& impl = *tensor.unsafeGetTensorImpl();
    ::fixy::prefetch<kPrefetchRead, 3>(impl);
    ::fixy::prefetch_byte<kPrefetchRead, 3, 64>(impl);
    ::fixy::prefetch_byte<kPrefetchRead, 3, sizeof(c10::TensorImpl) - 1>(impl);
}

// Asks the cache for the lines of the storage and of the autograd metadata of a defined tensor
// that the same reads take.  The addresses stand in the TensorImpl, so the caller asks for
// that one first (prefetch_tensor).  The bytes name the fields from the gradient function to
// the request for a gradient.  With another order of the fields the reads only wait longer.
CRUCIBLE_INLINE void prefetch_tensor_parts(at::Tensor const& tensor) noexcept {
    if (c10::StorageImpl const* const storage = tensor.unsafeGetTensorImpl()->unsafe_storage().unsafeGetStorageImpl()) {
        ::fixy::prefetch<kPrefetchRead, 3>(*storage);
        ::fixy::prefetch_byte<kPrefetchRead, 3, 64>(*storage);
    }
    if (torch::autograd::AutogradMeta const* const meta = torch::autograd::impl::get_autograd_meta(tensor)) {
        ::fixy::prefetch_byte<kPrefetchRead, 3, 48>(*meta);
        ::fixy::prefetch_byte<kPrefetchRead, 3, 64>(*meta);
        ::fixy::prefetch_byte<kPrefetchRead, 3, 128>(*meta);
    }
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace crucible::vessel

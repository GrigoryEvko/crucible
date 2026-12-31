#pragma once

// The Immortal family: one object of the whole process, whose destructor
// never runs.
//
//   Immortal<T>          storage for one T.  A constant initializer gives an
//                        empty holder, and the destructor of the holder is
//                        trivial
//   Immortal<T, Proof>   the same storage, with the proof read for a reader
//                        that holds a Proof
//   holder.fill(args)    builds the T in the storage, one time, and gives a
//                        Ref to the T: the view that reads it
//   holder.get()         a Ref to the T, with the fresh brand of the call
//   holder.get(proof)    the same Ref with no test of the fill (the proof
//                        read)
//   ref_of_static<^^holder>()
//                        a Ref to the T with the brand of static storage, for a
//                        holder of static storage (foundation/core/Ref.h)
//   holder.is_filled()   true after the fill
//
// Storage
//   An Immortal holds the address of its T, and then aligned storage for the
//   T.  Each read loads the address, so it comes before the storage: the last
//   words of a T can be words that many threads write, such as the claim index
//   of the chunk source of the root.  An empty holder is zero bytes, so a
//   constinit variable of it runs no code at the start of the process.  The
//   destructor of the holder is trivial, and it never runs the destructor of
//   T, so the storage of T is never released.  So an Immortal is only for an
//   object of the whole process, such as the window of the root of the
//   allocator: its destructor would unmap the window while code at the end of
//   the process still frees blocks of it.  A process-wide variable with a
//   destructor also makes each unit that holds it register the destructor with
//   the C library, and a holder makes no such call.
//
// Rules
//   fill builds the T one time, and a second fill ends the process.  The Ref
//   that fill gives is the read of a holder in the flow of its fill, so that
//   read needs no test.  The Ref has the brand that to() gives for a T.  A T
//   that states a brand of its own thus gives its Ref that brand, so a holder
//   of automatic storage can keep the Ref.
//   A static that keeps a borrow takes it from ref_of_static, because the rule
//   view-escape refuses each other brand there.  get() of an empty
//   holder ends the process.  Each check is one test of the address and a
//   branch to a cold call of the fatal exit, as each access of a Box has, so
//   get() is one load of the address and its test.  The holder does not copy or
//   move, because the address of the T is in its storage.
//
// Threads
//   One thread fills the holder.  The fill stores the address with release
//   order after the build of the T, and is_filled() and get() load it with
//   acquire order.  So a reader beside the fill sees no address, or it sees the
//   whole T.  Such a reader asks is_filled() first, because get() of an empty
//   holder ends the process.  On x86-64 the two orders cost nothing.
//
// Proof read
//   A holder can name a proof class in its second argument: a class whose
//   object exists only after the fill, on a thread that read the publish of
//   the fill.  get(proof) takes such an object and reads the address with no
//   test and no acquire order, so the read is one plain load.  The owner of
//   the holder states why each object of the proof class comes after the fill.
//   The claimed heap of foundation/alloc/HeapState.h is the one proof class: a
//   claim of a heap runs after the init of the root, so the window doors of a
//   claimed heap read the chunk source of the root with no test.  A holder with
//   no proof class has no proof read.

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Ref.h>

#include <new>
#include <type_traits>

namespace foundation::core {

// A type that an Immortal holds: an object type that is not an array, not
// const and not volatile.
template <class T>
concept ImmortalPayload = std::is_object_v<T> && !std::is_array_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>;

template <ImmortalPayload T, class Proof = void>
class Immortal;

namespace detail {

// The parameter of the proof read of a holder with no proof class: a class
// with no object, so no call reaches that read.
class NoImmortalProof final : ::foundation::NoObject<NoImmortalProof> {};

}  // namespace detail

// The parameter type of the proof read of a holder (the proof read).
template <class Proof>
using immortal_proof_t = std::conditional_t<std::is_void_v<Proof>, detail::NoImmortalProof, Proof>;

// The door of an Immortal to the door of a Ref (the doors of the owners above
// foundation/core/Ref.h).  Its one member is private, and Immortal is its one
// friend.  The invariant: fill lends the object that it built, get() lends
// the object only after the test of the fill, the object lives for the whole
// process, and the brand is the brand of the payload or the fresh brand of
// the call.  A home owner row of utils/rule-table.txt keeps this definition
// in this header.
class ImmortalRefDoor final : ::foundation::NoObject<ImmortalRefDoor> {
    template <ImmortalPayload T, class Proof>
    friend class Immortal;

    // The object of a filled holder, as a Ref of the brand.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

template <ImmortalPayload T, class Proof>
class[[= detail::object_in_raw_words{}]] Immortal final {
public:
    // The empty holder (the storage).
    constexpr Immortal() noexcept = default;

    Immortal(Immortal const&) = delete("the object of an Immortal lives in its storage for the whole process");
    Immortal&
    operator=(Immortal const&) = delete("the object of an Immortal lives in its storage for the whole process");

    // Trivial, so the destructor of T never runs (the storage).
    ~Immortal() = default;

    // Builds the T from the arguments in the storage, and gives the T as a Ref
    // with the brand that to() gives for a T (the rules).  A holder that holds a
    // T ends the process.
    template <class... Args, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires std::is_nothrow_constructible_v<T, Args&&...>
    Ref<T, carrier_brand_t<T, Fresh>> fill(Args&&... args) noexcept {
        static_assert(::foundation::linear::HoldsNoLinearValue<T>,
                      "Immortal: the object never ends, so no code consumes a linear value that it holds: keep the "
                      "value in an owner that consumes it");
        if (object_ != nullptr) [[unlikely]] {
            fatal("an Immortal holds one object for the process, and a second fill would build another one over it");
        }
        T* const built = ::new(static_cast<void*>(storage_)) T(static_cast<Args&&>(args)...);
        detail::store_word<detail::WordOrder::release>(object_, built);
        return ImmortalRefDoor::lend_<carrier_brand_t<T, Fresh>>(*built);
    }

    // True for a reader that can call get() (the threads).
    [[nodiscard]] constexpr bool is_filled() const noexcept {
        // No constant evaluation fills a holder, and the atomic load is no constant expression.
        if consteval {
            return object_ != nullptr;
        }
        return detail::load_word<detail::WordOrder::acquire>(object_) != nullptr;
    }

    // The T as a Ref with the fresh brand of the call.  An empty holder ends
    // the process (the rules).  The pack refuses each explicit argument, so
    // no caller names the brand.
    //
    // In the allocator, two owners read through this door.  The root reads at
    // its init, at the claim of a heap and at the purge of its host source.  The
    // chunk source reads the range of an extent.  The window doors of a claimed
    // heap take the proof read.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    [[nodiscard]] Ref<T, ::foundation::brand::undeducible_brand_t<Fresh>> get() noexcept {
        return ImmortalRefDoor::lend_<Fresh>(*held_());
    }
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    [[nodiscard]] Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>> get() const noexcept {
        T const& object = *held_();
        return ImmortalRefDoor::lend_<Fresh>(object);
    }

    // The T as a Ref with the fresh brand of the call, with no test of the
    // fill, for a reader that holds an object of the proof class of the
    // holder (the proof read).  A holder with no proof class has no such
    // read.  Complexity: one load.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0 && !std::is_void_v<Proof>)
    [[nodiscard]] Ref<T, ::foundation::brand::undeducible_brand_t<Fresh>>
    get(immortal_proof_t<Proof> const& /*proof*/) noexcept {
        return ImmortalRefDoor::lend_<Fresh>(*object_);
    }

    // The T as a Ref with the brand of static storage.  Only
    // ref_of_static<^^holder>() of foundation/core/Ref.h builds the key, and it proves
    // that the holder itself has static storage.  An empty holder ends the process, as
    // for get().
    [[nodiscard]] Ref<T, StaticStorageBrand> lend_static(StaticHolderKey const& /*key*/) noexcept {
        return ImmortalRefDoor::lend_<StaticStorageBrand>(*held_());
    }

private:
    [[nodiscard, gnu::always_inline]] T* held_() const noexcept {
        T* const object = detail::load_word<detail::WordOrder::acquire>(object_);
        if (object == nullptr) [[unlikely]] {
            fatal("a read of an Immortal came before its fill, so the holder has no object to give");
        }
        return object;
    }

    // The payload stands in raw words, and the class states no ownership.
    // object_ names the payload through a pointer, which each gate of a borrow
    // reads, so the class passes the refusal of raw words
    // (refuse_unstated_raw_words_ of foundation/core/TypeParts.h).  The mark
    // object_in_raw_words tells the walk of the process-wide objects of
    // foundation/core/Choice.h that a T is there.
    T* object_ = nullptr;
    alignas(T) unsigned char storage_[sizeof(T)]{};
};

}  // namespace foundation::core

#pragma once

// RunAddress and DataAddress<Device>: the address of the first byte of a run
// of data, such as the bytes of a tensor, alone and with its device.
//
// A run of data is not an object of the program.  It is a run of bytes in
// the memory of a device: the host or an accelerator.  An address of the
// memory of an accelerator has no meaning on the host, so each address has
// a device, and the two types give two places for it:
//
//   RunAddress          the address alone, in one word.  The holder keeps
//                       the device beside it, such as a column of devices
//                       beside a column of addresses, or the device fields
//                       of a record.  A hot path that only gives an address
//                       on reads one word
//   DataAddress<Device> a RunAddress and its device, in two words.  The
//                       device is a value of a class or an enumeration of
//                       fewer than eight bytes, such as a kind of device and
//                       an index, and the front end gives the meaning of
//                       each value
//
// A RunAddress is never null, so an Option<RunAddress> holds no address with
// the null pointer and takes one word, and an Option<DataAddress<Device>>
// takes two.  The values go in registers.
//
// is_aligned<N>(address) and == answer for each of the two types, and a
// DataAddress also answers address() and device().  Two data addresses are equal when they hold the
// same address on the same device.  An address changes from run to run, so
// neither type has a hash or an order.  Neither has arithmetic, because the
// replay of a region only gives an address on.
//
// Doors
//   mint_run_address(bytes, offset)   the address of the byte at offset of a
//                       run of bytes that the program owns, such as a pool.
//                       An offset equal to the count gives the address one
//                       past the last byte.  No value for an empty run and
//                       for an offset past the count.  bytes is a View of
//                       bytes, or the ViewMut of a frame through a const
//                       reference
//   mint_foreign_run_address(first)   the address that a foreign ABI gives,
//                       such as the data pointer of a tensor of a front end.
//                       No value for the null pointer
//   DataAddress{address, device}   the pair of an address and its device.
//                       The address is never null, so the pair needs no check
//   foreign_pointer(address)   the pointer of an address, for a foreign
//                       reader such as a C caller that takes a void*
// The foreign mint cannot prove that the run lives, or that it is on the
// device that its holder states.  So a call of the foreign mint and of
// foreign_pointer stands only at the edge of a foreign ABI, in an opt-out
// region of the class ABI, or in a test that writes the run.

#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

// The device of a run of data: a class or an enumeration with equality, of
// fewer than eight bytes, whose copy is a copy of its bytes.  The device and
// a named pad fill the second word of a DataAddress.  An integer is no
// device, because a device id needs a type of its own.
template <class Device>
concept DeviceIdentity =
    (std::is_class_v<Device> || std::is_enum_v<Device>) && !std::is_const_v<Device> && !std::is_volatile_v<Device>
    && std::is_trivially_copyable_v<Device> && std::is_nothrow_default_constructible_v<Device>
    && std::equality_comparable<Device> && sizeof(Device) < sizeof(void*) && alignof(Device) <= alignof(void*);

// The gate of the mint from a run of bytes: a byte element with no const, so
// the address lends the right to write the run.
template <class Byte>
concept RunBytes = std::same_as<Byte, unsigned char> || std::same_as<Byte, std::byte>;

// The gate of the foreign mint: a pointer to data that the holder can
// write, with no const, no volatile and no function.  A void* is such a
// pointer.
template <class Pointer>
concept ForeignRunPointer =
    std::is_pointer_v<Pointer> && !std::is_function_v<std::remove_pointer_t<Pointer>>
    && !std::is_const_v<std::remove_pointer_t<Pointer>> && !std::is_volatile_v<std::remove_pointer_t<Pointer>>;

namespace detail {

// The door of the two mints, and the key of the constructor of a
// RunAddress.  RunAddressDoor is the one friend of the key.  Its key() is
// private, and the two mints of this header are its only friends, so each
// RunAddress comes from a mint that refuses the null pointer.  An explicit
// specialization of a mint is a declaration in this namespace, which the
// rule home refuses outside the base.  The door stands after the niche of
// a RunAddress, because its friends give an Option of a RunAddress.
class RunAddressDoor;

class [[nodiscard]] RunAddressKey final {
    friend class RunAddressDoor;

    constexpr RunAddressKey() noexcept {}
    constexpr RunAddressKey(RunAddressKey const&) noexcept {}

public:
    RunAddressKey& operator=(RunAddressKey const&) = delete("a key of a RunAddress lives for one construction");

    // The mark of a key of the base (the check of the statement of
    // foundation/core/Choice.h).
    static constexpr niche_statement is_niche_voucher{};
};

}  // namespace detail

template <DeviceIdentity Device>
class DataAddress;

// The mark equal_bytes: the == compares the address, the one part with bytes.
// The byte_seal member has no ==, so the == cannot be defaulted.
//
// The mark names_data_bytes (the erased object of foundation/core/Frame.h):
// the pointer names bytes of data and no object of the program.  The one
// reader of the pointer is foreign_pointer, which gives a pointer to void, so
// no door gives an object back.  A gate that refuses an erased object thus
// admits a RunAddress.
class[[= equal_bytes{}]][[= names_data_bytes{}]] RunAddress {
    void* address_ = nullptr;
    // The seal makes the assignment user-provided, so std::bit_cast cannot
    // build a RunAddress from the bytes of an integer.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    // The tag of the null value.  Only the two hidden friends below build a
    // RunAddress from it.
    struct NullTag {};
    constexpr explicit RunAddress(NullTag) noexcept {}

    // The one reader of the pointer.
    friend void* foreign_pointer(RunAddress address) noexcept;

    // A DataAddress builds and tests the null value for its own niche.
    template <DeviceIdentity Device>
    friend class DataAddress;

public:
    // An address that is not null, with the key that only the mints take.
    // The constructor has no [[assume]] that the address is not null, for
    // the reason that the constructor of a Ref gives.
    constexpr RunAddress(void* address, detail::RunAddressKey const& /*key*/) noexcept : address_{address} {}

    // The niche of an Option of a RunAddress (the niche protocol of
    // foundation/core/Choice.h): the null pointer, which no RunAddress holds.
    // No door builds the null pointer: each mint gives no value for it, and
    // the seal refuses std::bit_cast.  The payload gate checks the statement
    // (the check of the statement in foundation/core/Choice.h): the one
    // constructor from a pointer takes the key of the mints, no public member
    // writes a RunAddress, and the statement stands in a header of the base.
    // So a loop over a mutable Option of a RunAddress gets a cursor that
    // writes the RunAddress, and the storage of a full Option tests no
    // RunAddress for the null pointer.  Each member takes the key that only
    // the storage of an Option builds.
    static constexpr niche_statement is_niche_empty_never_built{};
    [[nodiscard]] static constexpr RunAddress niche_empty(niche_key<RunAddress> const& /*key*/) noexcept {
        return RunAddress{NullTag{}};
    }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<RunAddress> const& /*key*/) const noexcept {
        return address_ == nullptr;
    }

    // True when the address is a multiple of Alignment, a power of two.  The
    // query is a friend and not a member function template, because a
    // reflection gives no const qualifier of a member function template, and
    // the niche statement of a RunAddress needs members that write nothing.
    template <std::size_t Alignment>
        requires(Alignment != 0 && (Alignment & (Alignment - 1)) == 0)
    [[nodiscard]] friend bool is_aligned(RunAddress const& address) noexcept {
        return (__builtin_bit_cast(std::uintptr_t, address.address_) & (Alignment - 1)) == 0;
    }

    [[nodiscard]] friend constexpr bool operator==(RunAddress const& left, RunAddress const& right) noexcept {
        return left.address_ == right.address_;
    }
};

namespace detail {

// An absent pad scalar of a DataAddress: an empty class, one type for each
// width, so that two absent scalars of one DataAddress take no byte.
template <std::size_t Width>
struct NoPadScalar final {};

// The pad scalar of the width of Scalar when Present, and no byte when not.
template <bool Present, class Scalar>
using pad_scalar_t = std::conditional_t<Present, Scalar, NoPadScalar<sizeof(Scalar)>>;

}  // namespace detail

// The pad bytes after the device are named scalars of one, two and four
// bytes, as the count of the pad bytes needs, in that order.  The device
// starts at byte 8, so each scalar sits at a multiple of its width, and the
// pad ends at byte 16.  A pad of scalars keeps a copy of a DataAddress in two
// registers.  A pad that is an array, or a struct of the scalars, makes GCC
// copy the value through the stack, and a value built in parts then pays a
// stall of the store forwarding at the load of the whole.
template <DeviceIdentity Device>
class DataAddress {
    static constexpr std::size_t pad_bytes = sizeof(void*) - sizeof(Device);

    RunAddress address_;
    Device device_{};
    [[no_unique_address]] detail::pad_scalar_t<(pad_bytes & 1U) != 0, std::uint8_t> pad_byte_{};
    [[no_unique_address]] detail::pad_scalar_t<(pad_bytes & 2U) != 0, std::uint16_t> pad_half_{};
    [[no_unique_address]] detail::pad_scalar_t<(pad_bytes & 4U) != 0, std::uint32_t> pad_word_{};

public:
    // The address on device.  The address is never null, so the pair needs
    // no check.
    constexpr DataAddress(RunAddress address, Device device) noexcept : address_{address}, device_{device} {}

    // The niche of an Option of a DataAddress (the niche protocol of
    // foundation/core/Choice.h): the null address with the device of value
    // initialization.  Each DataAddress holds a RunAddress, and no RunAddress
    // holds the null pointer, so no DataAddress holds the empty value.  Each
    // member takes the key that only the storage of an Option builds, so it
    // is a niche door.  DataAddress is a friend of RunAddress, so the kind
    // niche-access of the rule proof-routes reads these bodies, and it admits
    // the null RunAddress only in a function that takes a niche key.
    static constexpr niche_statement is_niche_empty_never_built{};
    [[nodiscard]] static constexpr DataAddress niche_empty(niche_key<DataAddress> const& /*key*/) noexcept {
        return DataAddress{RunAddress{RunAddress::NullTag{}}, Device{}};
    }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<DataAddress> const& /*key*/) const noexcept {
        return address_.address_ == nullptr;
    }

    // The address alone, for a holder that keeps the device beside it.
    [[nodiscard]] constexpr RunAddress address() const noexcept { return address_; }

    // The device that holds the run.
    [[nodiscard]] constexpr Device device() const noexcept { return device_; }

    // True when the address is a multiple of Alignment, a power of two.  The
    // query is a friend for the reason that RunAddress gives.
    template <std::size_t Alignment>
        requires(Alignment != 0 && (Alignment & (Alignment - 1)) == 0)
    [[nodiscard]] friend bool is_aligned(DataAddress const& data) noexcept {
        return is_aligned<Alignment>(data.address_);
    }

    // The same address on the same device.
    [[nodiscard]] friend constexpr bool operator==(DataAddress const& left, DataAddress const& right) noexcept {
        return left.address_ == right.address_ && left.device_ == right.device_;
    }
};

template <class Byte, std::size_t Extent>
    requires RunBytes<Byte>
[[nodiscard]] constexpr Option<RunAddress> mint_run_address(View<Byte, Extent> bytes, std::size_t offset) noexcept;
template <class Byte, ::foundation::brand::IsBrand Brand, std::size_t Extent>
    requires RunBytes<Byte>
[[nodiscard]] constexpr Option<RunAddress> mint_run_address(ViewMut<Byte, Brand, Extent> const& bytes,
                                                            std::size_t offset) noexcept;

template <class Pointer>
    requires ForeignRunPointer<Pointer>
[[nodiscard]] Option<RunAddress> mint_foreign_run_address(Pointer first) noexcept;

namespace detail {

class RunAddressDoor final : ::foundation::NoObject<RunAddressDoor> {
    template <class Byte, std::size_t Extent>
        requires RunBytes<Byte>
    friend constexpr Option<RunAddress> core::mint_run_address(View<Byte, Extent> bytes, std::size_t offset) noexcept;
    template <class Byte, ::foundation::brand::IsBrand Brand, std::size_t Extent>
        requires RunBytes<Byte>
    friend constexpr Option<RunAddress> core::mint_run_address(ViewMut<Byte, Brand, Extent> const& bytes,
                                                               std::size_t offset) noexcept;
    template <class Pointer>
        requires ForeignRunPointer<Pointer>
    friend Option<RunAddress> core::mint_foreign_run_address(Pointer first) noexcept;

    [[nodiscard]] static constexpr RunAddressKey key() noexcept { return RunAddressKey{}; }
};

}  // namespace detail

// The address of the byte at offset of bytes, or no value for an empty run
// and for an offset past the count.  An offset equal to the count gives the
// address one past the last byte, where a run of no bytes at the end of
// bytes starts.  The run can have a fixed extent or a dynamic one.
template <class Byte, std::size_t Extent>
    requires RunBytes<Byte>
[[nodiscard]] constexpr Option<RunAddress> mint_run_address(View<Byte, Extent> bytes, std::size_t offset) noexcept {
    if (bytes.size() == 0 || offset > bytes.size()) [[unlikely]] {
        return Option<RunAddress>{none};
    }
    Byte* const first = first_of_(detail::BaseLayerRead{}, bytes);
    return Option<RunAddress>::some(RunAddress{static_cast<void*>(first + offset), detail::RunAddressDoor::key()});
}

// The address of the byte at offset of the run of a frame, as the form above
// gives it for a View.  The mint reads the run through a const reference, so
// the frame keeps its one writer, and a body mints the addresses of many
// offsets of one run.
template <class Byte, ::foundation::brand::IsBrand Brand, std::size_t Extent>
    requires RunBytes<Byte>
[[nodiscard]] constexpr Option<RunAddress> mint_run_address(ViewMut<Byte, Brand, Extent> const& bytes,
                                                            std::size_t offset) noexcept {
    if (bytes.size() == 0 || offset > bytes.size()) [[unlikely]] {
        return Option<RunAddress>{none};
    }
    Byte* const first = first_of_(detail::BaseLayerRead{}, bytes);
    return Option<RunAddress>::some(RunAddress{static_cast<void*>(first + offset), detail::RunAddressDoor::key()});
}

// The address that a foreign ABI gives, or no value for the null pointer.
// The mint cannot prove that the run lives, so a call stands only at the
// edge of a foreign ABI.
template <class Pointer>
    requires ForeignRunPointer<Pointer>
[[nodiscard]] Option<RunAddress> mint_foreign_run_address(Pointer first) noexcept {
    if (first == nullptr) [[unlikely]] {
        return Option<RunAddress>{none};
    }
    return Option<RunAddress>::some(RunAddress{static_cast<void*>(first), detail::RunAddressDoor::key()});
}

// The pointer of an address, for a foreign reader such as a C caller that
// takes a void*.  The pointer is not null.  The caller reads the run only on
// the device that the holder of the address states.
[[nodiscard]] inline void* foreign_pointer(RunAddress address) noexcept { return address.address_; }

// ── ForeignAddressKey ────────────────────────────────────────────────────

// The word of a ForeignAddressKey: the bits of its address.  A key holds its
// word as a private member, and only the private constructor of a key takes a
// word, so a word makes no key outside the members of its owner and the mint.
// No integer and no order comes back from a key.
enum class ForeignAddressWord : std::uintptr_t {
};

// A class that owns the keys of the foreign addresses that its objects hold:
// the one class whose members re-mint an address from such a key.
template <class Owner>
concept ForeignAddressOwner = std::is_class_v<Owner> && !std::is_const_v<Owner> && !std::is_volatile_v<Owner>;

template <class Owner>
    requires ForeignAddressOwner<Owner>
class ForeignAddressKey;

// The key of the address, which Owner holds and re-mints (the definition
// follows the key).  The mint is a friend of each key.
template <class Owner>
    requires ForeignAddressOwner<Owner>
[[nodiscard]] ForeignAddressKey<Owner> mint_foreign_address_key(RunAddress address) noexcept;

// The key of an address that a foreign ABI gave, for an object that outlives
// the call that gave it, such as a record of an arena.  A key compares for
// equality and gives the AddressKey of its address.  It has no order and no
// hash of its own, because an address changes from run to run, and an order
// of addresses breaks the same bits on each run.  No pointer and no integer
// comes back from a key.
//
// Owner is the one class whose members re-mint a RunAddress from a key, with
// remint_.  So no other code reaches the bytes at the address of a key.
// mint_foreign_address_key is the one door from a RunAddress, so each key
// holds the address of a RunAddress, which is not null.  The class carries
// no_start_over_bytes, so no byte door of the base makes a key or a class
// that holds one: the bit cast and the decode of the Scalar family, the
// decode of the Protocol family and each start of life over bytes refuse it.
//
// The copy is trivial and the key holds no pointer, so a holder of a key
// stays trivially copyable, and an object of an arena can hold a key.  The
// word zero, which no key holds, is the empty value of an Option of a key, so
// that Option takes one word.
template <class Owner>
    requires ForeignAddressOwner<Owner>
class[[= ::foundation::lifetime::no_start_over_bytes{}]] ForeignAddressKey {
    ForeignAddressWord word_{};

    friend Owner;
    template <class KeyOwner>
        requires ForeignAddressOwner<KeyOwner>
    friend ForeignAddressKey<KeyOwner> mint_foreign_address_key(RunAddress address) noexcept;

    constexpr explicit ForeignAddressKey(ForeignAddressWord word) noexcept : word_{word} {}

    // The key of a word that the owner gives in place of the address of a
    // foreign ABI, such as a synthetic address of a test, which is an integer
    // from its start.  The word is not zero, because zero is the empty value
    // of an Option of a key.  Only the members of Owner call it, so each key
    // of a word comes from a door of the owner.  A constant word of zero is a
    // compile error.  O(1).
    [[nodiscard]] static constexpr ForeignAddressKey of_word_(std::uintptr_t word) noexcept {
        CRUCIBLE_FATAL_INVARIANT(word != 0);
        return ForeignAddressKey{ForeignAddressWord{word}};
    }

    // The RunAddress bytes below the address of the key, or no value for a
    // count of bytes at or past the address.  Only the members of Owner call
    // it.  A foreign ABI gave the address, so the door cannot prove that the
    // bytes live, and the caller reads them only on the device that its
    // record states.  O(1).
    [[nodiscard]] static Option<RunAddress> remint_(ForeignAddressKey key, std::size_t bytes) noexcept {
        std::uintptr_t const value = std::to_underlying(key.word_);
        if (bytes >= value) return Option<RunAddress>{none};
        return mint_foreign_run_address(__builtin_bit_cast(void*, value - bytes));
    }

public:
    // The empty value of an Option of a key, and its test.  Each takes the key
    // that only the storage of an Option builds.
    [[nodiscard]] static constexpr ForeignAddressKey niche_empty(niche_key<ForeignAddressKey> const& /*key*/) noexcept {
        return ForeignAddressKey{ForeignAddressWord{}};
    }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<ForeignAddressKey> const& /*key*/) const noexcept {
        return word_ == ForeignAddressWord{};
    }

    // The key of the address, for a lookup such as the key of a storage.
    [[nodiscard]] AddressKey address_key() const noexcept {
        return mint_address_key(__builtin_bit_cast(void const*, std::to_underlying(word_)));
    }

    // The == compares the word.  It is a defaulted member, so the walk of
    // EqualsByBytes reads it, and an Option of a key compares its one word.
    [[nodiscard]] constexpr bool operator==(ForeignAddressKey const& other) const noexcept = default;
};

// The key of the address, which Owner holds and re-mints.  O(1).
template <class Owner>
    requires ForeignAddressOwner<Owner>
[[nodiscard]] ForeignAddressKey<Owner> mint_foreign_address_key(RunAddress address) noexcept {
    return ForeignAddressKey<Owner>{ForeignAddressWord{__builtin_bit_cast(std::uintptr_t, foreign_pointer(address))}};
}

}  // namespace foundation::core

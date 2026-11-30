#pragma once

// The mint of a keyed in-place owner and its key (the loan key of
// foundation/core/Frame.h), and the one key of a holder.
//
//   auto [array, key] = mint_keyed_owner(fixed_array_owner<int, 64>);
//   auto holder = mint_keyed(maker, arguments...);
//
// mint_keyed_owner gives a Record of the owner of the fresh brand of its call
// site and the one LoanKey of that brand, which a body uses to open the
// frames of the owner.  The maker of the family of the owner builds the owner:
// a stateless callable that takes the proof MintedBrand<Brand> and the
// arguments of the mint, and gives the owner of the brand as a prvalue.  Each
// family names its maker beside its owner, such as fixed_array_owner of
// foundation/core/Array.h, so a new family needs no mint of its own.  The
// Record takes the owner as a prvalue part, so an owner that does not move
// comes back with no move.
//
// A holder of its own key keeps the one key of its frames as a private member
// (the holder key below), and no door of it takes a key.  Its maker builds it
// from the proof of the fresh brand of a call of mint_keyed, which gives the
// holder as a prvalue and no key.
//
// The brand is the fresh brand of the call site (CRUCIBLE_FRESH_BRAND), in
// undeducible_brand_t, so no caller names it, and no target type sets it.  The
// pack refuses each explicit argument.  The brand names the site, and not one
// object: two runs of the site give two owners of one brand (the brand of a
// key of foundation/core/Frame.h).
//
// MintedBrand<Brand> is the proof that the mint of the brand runs.  Its one
// constructor is private, and only this mint makes one, so a maker builds an
// owner only inside a mint.
//
// Complexity: the cost of the maker.
//
// Held key
//   A class that holds a keyed owner as a member, such as the replay context of
//   a Vigil, names the brand of the owner in the type of the member.  No class
//   names a fresh brand, so the brand of such an owner is a named class, and a
//   key of it comes from mint_held_key:
//     key_{mint_held_key<HeldBrand>(HeldBrand::key_proof{})}
//   The brand names an empty class key_proof that no code builds with no
//   argument and that does not copy or move (HeldKeyBrand).  Its constructor is
//   private, and its friends are the holders of the brand, so only a holder
//   mints a key of the brand.  One key opens each owner of its brand (the brand
//   of a key of foundation/core/Frame.h).  So a holder keeps its key private and
//   opens only its own owner with it, as the holder of a held split keeps its
//   split private (fixy/concurrent/SpscEnds.h).  The gate of each keyed door
//   refuses a body that reaches a key of the brand, so no code in a body opens
//   a second frame of an owner of the brand.  A dispatch brand is no held brand:
//   only the dispatch door mints its keys.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Frame.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/Record.h>

#include <meta>
#include <type_traits>

namespace foundation::core {

class KeyedMintFrameKeyDoor;

template <class Holder>
class HolderKey;

// The proof that the mint of a keyed owner of the brand runs.  The class is
// empty and copies.  Its one constructor is private, and the door of the mint
// is its one friend.  The seal makes its assignment user-provided, so no copy
// of bytes builds a proof.  The proof of the brand Unkeyed is the proof of a
// holder Keyed (foundation/core/Keyed.h) that builds its owner in place: a
// maker that takes it gives the owner with no key.
template <class Brand>
class [[nodiscard]] MintedBrand final {
    friend class KeyedMintFrameKeyDoor;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr MintedBrand() noexcept = default;

public:
    using brand_type = Brand;
};

namespace detail {

// True when the type is a keyed in-place owner of the brand: a complete class
// with loan_key_mark of foundation/core/LoanKeyTrait.h whose template arguments
// name the brand, and no LoanKey.
[[nodiscard]] consteval bool is_keyed_owner_of_(std::meta::info type, std::meta::info brand) {
    std::meta::info const bare = std::meta::dealias(std::meta::remove_cv(type));
    return !std::meta::is_reference_type(type) && !is_loan_key_type_(bare) && is_owner_or_key_of_(bare, brand, brand);
}

// True when the type is a holder of its own key: a complete class with a data
// member HolderKey (the holder key).  The read takes the kept parts of the
// class (foundation/core/TypeParts.h), which the gates of its doors read too.
// Complexity: linear in its parts.
[[nodiscard]] consteval bool holds_own_key_(std::meta::info type) {
    if (std::meta::is_reference_type(type)) return false;
    std::meta::info const bare = std::meta::dealias(std::meta::remove_cv(type));
    if (!std::meta::is_class_type(bare) || !std::meta::is_complete_type(bare)) return false;
    TypeParts const& parts = std::meta::extract<TypeParts const&>(kept_parts_of(bare));
    PartRun const run = parts.run();
    for (std::size_t index = parts.member_start; index < parts.size; ++index) {
        std::meta::info const part = run[index].type;
        if (std::meta::has_template_arguments(part) && std::meta::template_of(part) == ^^HolderKey) return true;
    }
    return false;
}

}  // namespace detail

// The owner that a maker gives for the brand and the arguments of a mint.
template <class Make, class Brand, class... Arguments>
using keyed_owner_t = std::invoke_result_t<Make const&, MintedBrand<Brand>, Arguments&&...>;

// A maker of a keyed owner for the brand and the arguments: a stateless
// callable that holds no linear value, takes the proof of the brand and the
// arguments with no throw, and gives a keyed in-place owner of the brand as a
// prvalue.  A holder of its own key takes no key from a mint, so its maker is
// no such maker (OwnHolderMake).
template <class Make, class Brand, class... Arguments>
concept KeyedOwnerMake =
    std::is_empty_v<Make> && ::foundation::linear::HoldsNoLinearValue<Make>
    && std::is_nothrow_invocable_v<Make const&, MintedBrand<Brand>, Arguments&&...>
    && detail::is_keyed_owner_of_(^^keyed_owner_t<Make, Brand, Arguments...>, std::meta::dealias(^^Brand))
    && !detail::holds_own_key_(^^keyed_owner_t<Make, Brand, Arguments...>);

// A maker of a holder of its own key for the brand and the arguments: a
// stateless callable that holds no linear value, takes the proof of the brand
// and the arguments with no throw, and gives a class with a data member
// HolderKey as a prvalue.
template <class Make, class Brand, class... Arguments>
concept OwnHolderMake = std::is_empty_v<Make> && ::foundation::linear::HoldsNoLinearValue<Make>
                     && std::is_nothrow_invocable_v<Make const&, MintedBrand<Brand>, Arguments&&...>
                     && detail::holds_own_key_(^^keyed_owner_t<Make, Brand, Arguments...>);

// The mint of a holder of its own key (the definition below).
// KeyedMintFrameKeyDoor names it as a friend, so this declaration stands before
// the door, and the default argument of the brand belongs to it.  The mint of
// a holder Keyed of foundation/core/Keyed.h has the same name.
template <class... Refused, class Make, class... Arguments, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
    requires(sizeof...(Refused) == 0) && OwnHolderMake<Make, Fresh, Arguments...>
[[nodiscard]] constexpr keyed_owner_t<Make, ::foundation::brand::undeducible_brand_t<Fresh>, Arguments...>
mint_keyed(Make const& make, Arguments&&... arguments) noexcept;

// The mint of a keyed owner (the definition below).  KeyedMintFrameKeyDoor
// names it as a friend, so this declaration stands before the door, and the
// default argument of the brand belongs to it.
template <class... Refused, class Make, class... Arguments, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
    requires(sizeof...(Refused) == 0) && KeyedOwnerMake<Make, Fresh, Arguments...>
[[nodiscard]] constexpr Record<keyed_owner_t<Make, ::foundation::brand::undeducible_brand_t<Fresh>, Arguments...>,
                               LoanKey<::foundation::brand::undeducible_brand_t<Fresh>>>
mint_keyed_owner(Make const& make, Arguments&&... arguments) noexcept;

// A held brand (the held key): a named key brand that is no dispatch brand, and
// that names an empty class key_proof that no code builds with no argument and
// that does not copy or move.
template <class Brand>
concept HeldKeyBrand = IsKeyBrand<Brand> && !IsDispatchBrand<Brand> && requires { typename Brand::key_proof; }
                    && std::is_class_v<typename Brand::key_proof> && std::is_empty_v<typename Brand::key_proof>
                    && !std::is_default_constructible_v<typename Brand::key_proof>
                    && !std::is_copy_constructible_v<typename Brand::key_proof>
                    && !std::is_move_constructible_v<typename Brand::key_proof>;

// The mint of a held key (the definition below).  KeyedMintFrameKeyDoor names it
// as a friend, so this declaration stands before the door.
template <class Brand>
    requires HeldKeyBrand<Brand>
[[nodiscard]] constexpr LoanKey<Brand> mint_held_key(typename Brand::key_proof const& proof) noexcept;

// The door of the mint of a keyed owner to the key of the frame doors (the
// doors of the owners above foundation/core/Frame.h).  Its members are private,
// and mint_keyed_owner, mint_held_key, the mint of a holder of its own key, the
// holder key HolderKey and the holder template Keyed of foundation/core/Keyed.h
// are its friends.  The invariant: mint_keyed_owner gives the one key of the
// fresh brand of its call, beside the owner of that brand that the maker builds
// from the proof of the brand.  mint_held_key gives a key of a held brand only
// for its proof, which only a holder of the brand builds.  A HolderKey mints the
// one key of the private brand of its holder as its own member and gives it to
// no code.  The mint of a holder of its own key gives the proof of the fresh
// brand of its call to the maker of the holder, and no key.  A holder Keyed
// opens the frames of the owner that it holds only in its own doors, and it
// takes the proof of Unkeyed only in its own constructor, for the maker that
// builds its owner in place.  A home owner row of utils/rule-table.txt keeps
// this definition in this header, and a second row keeps the one definition of
// Keyed in its header.
class KeyedMintFrameKeyDoor final : ::foundation::NoObject<KeyedMintFrameKeyDoor> {
    template <class Owner, class Brand>
    friend class Keyed;
    template <class Holder>
    friend class HolderKey;

    template <class... Refused, class Make, class... Arguments, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0) && KeyedOwnerMake<Make, Fresh, Arguments...>
    friend constexpr auto ::foundation::core::mint_keyed_owner(Make const& make, Arguments&&... arguments) noexcept
        -> Record<keyed_owner_t<Make, ::foundation::brand::undeducible_brand_t<Fresh>, Arguments...>,
                  LoanKey<::foundation::brand::undeducible_brand_t<Fresh>>>;
    template <class... Refused, class Make, class... Arguments, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0) && OwnHolderMake<Make, Fresh, Arguments...>
    friend constexpr auto ::foundation::core::mint_keyed(Make const& make, Arguments&&... arguments) noexcept
        -> keyed_owner_t<Make, ::foundation::brand::undeducible_brand_t<Fresh>, Arguments...>;
    template <class Brand>
        requires HeldKeyBrand<Brand>
    friend constexpr auto ::foundation::core::mint_held_key(typename Brand::key_proof const& proof) noexcept
        -> LoanKey<Brand>;

    // The key of the frame doors, for the key of a mint.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }

    // The proof of the brand of a mint.
    template <class Brand>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr MintedBrand<Brand> proof_() noexcept {
        return MintedBrand<Brand>{};
    }
};

// A keyed owner of the fresh brand of the call site and its LoanKey: auto
// [owner, key] = mint_keyed_owner(maker, arguments...).  The maker builds the
// owner from the proof of the brand and the arguments.  The owner and the key
// come back as prvalue parts of the Record.  Complexity: the cost of the
// maker.
template <class... Refused, class Make, class... Arguments, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0) && KeyedOwnerMake<Make, Fresh, Arguments...>
[[nodiscard]] constexpr Record<keyed_owner_t<Make, ::foundation::brand::undeducible_brand_t<Fresh>, Arguments...>,
                               LoanKey<::foundation::brand::undeducible_brand_t<Fresh>>>
mint_keyed_owner(Make const& make, Arguments&&... arguments) noexcept {
    return {make(KeyedMintFrameKeyDoor::proof_<Fresh>(), static_cast<Arguments&&>(arguments)...),
            LoanKey<Fresh>{KeyedMintFrameKeyDoor::key_()}};
}

// The one key of a holder (the holder key): the empty member that a holder
// keeps beside its owner, as Keyed of foundation/core/Keyed.h does, and as
// each class that holds its own key does: a member HolderKey<Holder> of the
// class Holder.  The holder is the one friend, so
// only the holder builds its key and names its brand, a private member class
// of this class.  The member mints its key from the door of the mint, and no
// member gives the key out.  So the walk of the gate (ReachesNoLoanKey of
// foundation/core/Frame.h) finds the key in each object that holds the holder,
// and each body door of the holder states the gate with the brand: no body
// reaches its own holder, and no code in a body opens a second door of it.
// The member does not copy and does not move, so its holder does neither: a
// body finds no second holder of the storage, and the holder stays where its
// maker built it.  The member is empty, so it takes no byte.  A class with
// such a member is a holder of its own key, and its maker takes no key from a
// mint (OwnHolderMake).
template <class Holder>
class [[nodiscard]] HolderKey final {
    friend Holder;

    // The brand of the key.  It is private, so only the holder names it.
    struct brand final {};

    [[no_unique_address]] LoanKey<brand> key_{KeyedMintFrameKeyDoor::key_()};

    // Only the holder builds its key.
    constexpr HolderKey() noexcept = default;

public:
    HolderKey(HolderKey const&) = delete("a holder keeps the one key of its owner: a copy would be a second key");
    HolderKey&
    operator=(HolderKey const&) = delete("a holder keeps the one key of its owner: a copy would be a second key");
    HolderKey(HolderKey&&) = delete("a holder does not move, so a body of a door finds no second holder of its "
                                    "storage: build the holder in its place");
    HolderKey& operator=(HolderKey&&) = delete("a holder does not move, so a body of a door finds no second holder "
                                               "of its storage: build the holder in its place");
    ~HolderKey() = default;
};

// A holder of its own key of the fresh brand of the call site, for a local of
// a function: auto holder = mint_keyed(maker, arguments...).  The
// maker builds the holder from the proof of the brand and the arguments, and
// the holder comes back as a prvalue, so it is the object that the call
// initializes, and nothing moves.  The brand is the fresh brand of the call
// site, in undeducible_brand_t, so no caller names it, and the pack refuses
// each explicit argument.  One mint call gives one brand for each instance of
// the function that holds it (the mint of Keyed of foundation/core/Keyed.h).
// Complexity: the cost of the maker.
template <class... Refused, class Make, class... Arguments, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0) && OwnHolderMake<Make, Fresh, Arguments...>
[[nodiscard]] constexpr keyed_owner_t<Make, ::foundation::brand::undeducible_brand_t<Fresh>, Arguments...>
mint_keyed(Make const& make, Arguments&&... arguments) noexcept {
    return make(KeyedMintFrameKeyDoor::proof_<Fresh>(), static_cast<Arguments&&>(arguments)...);
}

// A key of a held brand, for the holder that builds the proof of the brand (the
// held key).  The holder keeps the key as a member beside its owner.
// Complexity: O(1), and the key costs no byte.
template <class Brand>
    requires HeldKeyBrand<Brand>
[[nodiscard]] constexpr LoanKey<Brand> mint_held_key(typename Brand::key_proof const& /*proof*/) noexcept {
    return LoanKey<Brand>{KeyedMintFrameKeyDoor::key_()};
}

// A maker that holds a linear value by value binds to this overload, so the
// refusal gives its reason.
template <class... Refused, class Make, class... Arguments>
    requires(!::foundation::linear::HoldsNoLinearValue<Make>)
void mint_keyed_owner(Make const& make, Arguments&&... arguments) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

}  // namespace foundation::core

// The compile-time checks of foundation/core/KeyedMint.h.

#include <foundation/core/KeyedMint.h>

#include <foundation/core/Array.h>

#include <type_traits>

namespace foundation::core {

namespace detail::keyed_mint_checks {

struct CheckBrand final {};

// The proof of a brand is empty and copies, no caller makes one, and no copy
// of bytes builds one.  The checks of the mint of a holder Keyed stand in the
// check file of foundation/core/Keyed.h.
static_assert(std::is_empty_v<MintedBrand<CheckBrand>>
              && std::is_trivially_copy_constructible_v<MintedBrand<CheckBrand>>);
static_assert(!std::is_default_constructible_v<MintedBrand<CheckBrand>>);
static_assert(!std::is_trivially_copyable_v<MintedBrand<CheckBrand>>);
static_assert(std::is_same_v<MintedBrand<CheckBrand>::brand_type, CheckBrand>);

// The holder key is empty, only its holder builds it, it does not copy or
// move, and a class that holds one as a member takes no byte for it and does
// not copy or move either.
static_assert(std::is_empty_v<HolderKey<CheckBrand>>);
static_assert(!std::is_default_constructible_v<HolderKey<CheckBrand>>);
static_assert(!std::is_copy_constructible_v<HolderKey<CheckBrand>>
              && !std::is_move_constructible_v<HolderKey<CheckBrand>>
              && !std::is_copy_assignable_v<HolderKey<CheckBrand>>
              && !std::is_move_assignable_v<HolderKey<CheckBrand>>);

// A holder of its own key: a class with a member HolderKey of its class,
// built by its maker from the proof of the brand of a mint.
template <class Brand>
class OwnHolder final {
    using key_brand = typename HolderKey<OwnHolder>::brand;

    int value_ = 0;
    [[no_unique_address]] HolderKey<OwnHolder> key_{};

public:
    constexpr explicit OwnHolder(MintedBrand<Brand> /*proof*/, int value) noexcept : value_{value} {}

    [[nodiscard]] constexpr int value() const noexcept { return value_; }
    // True when a body of a door of this holder reaches the holder.
    template <class Body>
    static constexpr bool is_refused_body = !ReachesNoLoanKey<Body, key_brand>;
};

struct OwnHolderOwner final {
    template <class Brand>
    [[nodiscard]] constexpr OwnHolder<Brand> operator()(MintedBrand<Brand> proof, int value) const noexcept {
        return OwnHolder<Brand>{proof, value};
    }
};

// A maker that can throw, a maker that gives a reference to a holder, and a
// maker that gives a class with no holder key.
struct ThrowingHolderOwner final {
    template <class Brand>
    [[nodiscard]] constexpr OwnHolder<Brand> operator()(MintedBrand<Brand> proof) const {
        return OwnHolder<Brand>{proof, 0};
    }
};

struct ReferenceHolderOwner final {
    template <class Brand>
    [[nodiscard]] OwnHolder<Brand>& operator()(MintedBrand<Brand> proof) const noexcept;
};

struct KeylessOwner final {
    template <class Brand>
    [[nodiscard]] constexpr FixedArray<int, 4> operator()(MintedBrand<Brand> /*proof*/) const noexcept {
        return {};
    }
};

// The gate takes the maker of a holder of its own key, and refuses each maker
// above.  The maker of a FixedArray takes only the proof of Unkeyed, which a
// holder Keyed gives, so it is no such maker.
static_assert(sizeof(OwnHolder<CheckBrand>) == sizeof(int));
static_assert(!std::is_copy_constructible_v<OwnHolder<CheckBrand>>
              && !std::is_move_constructible_v<OwnHolder<CheckBrand>>);
static_assert(OwnHolderMake<OwnHolderOwner, CheckBrand, int>);
static_assert(!OwnHolderMake<ThrowingHolderOwner, CheckBrand> && !OwnHolderMake<ReferenceHolderOwner, CheckBrand>);
static_assert(!OwnHolderMake<KeylessOwner, CheckBrand>);
static_assert(!OwnHolderMake<FixedArrayOwner<int, 4>, CheckBrand>);
static_assert(!std::is_invocable_v<FixedArrayOwner<int, 4> const&, MintedBrand<CheckBrand>>);

// The mint gives the holder of the fresh brand of its call in place, two mints
// give two brands, and the gate of the holder refuses a body that reaches it.
consteval bool mints_own_holders() {
    auto first = mint_keyed(OwnHolderOwner{}, 7);
    auto second = mint_keyed(OwnHolderOwner{}, 8);
    static_assert(!std::is_same_v<decltype(first), decltype(second)>);
    auto const reaching = [&first] noexcept { return first.value(); };
    static_assert(decltype(first)::is_refused_body<decltype(reaching)>);
    auto const reaching_second = [&second] noexcept { return second.value(); };
    static_assert(!decltype(first)::is_refused_body<decltype(reaching_second)>);
    return first.value() == 7 && second.value() == 8;
}
static_assert(mints_own_holders());

}  // namespace detail::keyed_mint_checks

}  // namespace foundation::core

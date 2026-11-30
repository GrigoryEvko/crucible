// The compile-time checks of foundation/core/KeyedMint.h.

#include <foundation/core/KeyedMint.h>

#include <foundation/core/Array.h>

#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::keyed_mint_checks {

struct CheckBrand final {};

// The proof of a brand is empty and copies, no caller makes one, and no copy
// of bytes builds one.
static_assert(std::is_empty_v<MintedBrand<CheckBrand>>
              && std::is_trivially_copy_constructible_v<MintedBrand<CheckBrand>>);
static_assert(!std::is_default_constructible_v<MintedBrand<CheckBrand>>);
static_assert(!std::is_trivially_copyable_v<MintedBrand<CheckBrand>>);
static_assert(std::is_same_v<MintedBrand<CheckBrand>::brand_type, CheckBrand>);

// A maker whose owner has no key brand, and a maker whose owner has a brand
// other than the brand of the mint.
struct UnkeyedOwner final {
    template <class Brand>
    [[nodiscard]] constexpr FixedArray<int, 4> operator()(MintedBrand<Brand> /*proof*/) const noexcept {
        return {};
    }
};

struct OtherBrand final {};

struct OwnerOfOtherBrand final {
    template <class Brand>
    [[nodiscard]] constexpr FixedArray<int, 4, OtherBrand> operator()(MintedBrand<Brand> /*proof*/) const noexcept {
        return {};
    }
};

// A maker that can throw, and a maker that gives a reference to an owner.
struct ThrowingOwner final {
    template <class Brand>
    [[nodiscard]] constexpr FixedArray<int, 4, Brand> operator()(MintedBrand<Brand> /*proof*/) const {
        return {};
    }
};

struct ReferenceOwner final {
    template <class Brand>
    [[nodiscard]] FixedArray<int, 4, Brand>& operator()(MintedBrand<Brand> /*proof*/) const noexcept;
};

// The gate takes the maker of a family, and refuses each maker above.
static_assert(KeyedOwnerMake<FixedArrayOwner<int, 4>, CheckBrand>);
static_assert(!KeyedOwnerMake<UnkeyedOwner, CheckBrand>);
static_assert(!KeyedOwnerMake<OwnerOfOtherBrand, CheckBrand>);
static_assert(!KeyedOwnerMake<ThrowingOwner, CheckBrand>);
static_assert(!KeyedOwnerMake<ReferenceOwner, CheckBrand>);

// The owner and the key of one mint carry one brand, and two mints give two
// brands.
consteval bool mints_pair_one_brand() {
    auto [first, first_key] = mint_keyed_owner(fixed_array_owner<int, 4>);
    auto [second, second_key] = mint_keyed_owner(fixed_array_owner<int, 4>);
    using FirstBrand = typename std::remove_cvref_t<decltype(first_key)>::brand_type;
    using SecondBrand = typename std::remove_cvref_t<decltype(second_key)>::brand_type;
    static_assert(std::is_same_v<std::remove_cvref_t<decltype(first)>, FixedArray<int, 4, FirstBrand>>);
    static_assert(!std::is_same_v<FirstBrand, SecondBrand>);
    first_key = first.with_mut(std::move(first_key), [](auto run) noexcept {
        for (int& element : run) {
            element = 3;
        }
    });
    static_cast<void>(second_key);
    return first.at(index<3>()) == 3 && second.at(index<0>()) == 0;
}
static_assert(mints_pair_one_brand());

// A held brand and its holder: the proof has a private constructor, its one
// friend is the holder, and the holder keeps its key beside its owner.
class CheckHolder;

struct CheckHeldBrand final {
    class key_proof final {
        friend class CheckHolder;

        constexpr key_proof() noexcept {}

    public:
        key_proof(key_proof const&) = delete("a proof of a held key stays with its holder");
        key_proof& operator=(key_proof const&) = delete("a proof of a held key stays with its holder");
    };
};

class CheckHolder final {
public:
    [[nodiscard]] constexpr int fill_and_read() noexcept {
        array_.with_mut(key_, [](auto run) noexcept {
            for (int& element : run) {
                element = 5;
            }
        });
        return array_.at(index<2>());
    }

private:
    FixedArray<int, 4, CheckHeldBrand> array_{};
    [[no_unique_address]] LoanKey<CheckHeldBrand> key_{mint_held_key<CheckHeldBrand>(CheckHeldBrand::key_proof{})};
};

// A brand with no proof, a proof with a public constructor, a proof that
// copies, a proof with a member, and a dispatch brand are no held brands.
struct NoProofBrand final {};

struct PublicProofBrand final {
    struct key_proof final {
        constexpr key_proof() noexcept {}
        key_proof(key_proof const&) = delete("a proof of a held key stays with its holder");
    };
};

struct CopiedProofBrand final {
    class key_proof final {
        constexpr key_proof() noexcept {}
    };
};

struct FullProofBrand final {
    class key_proof final {
        constexpr key_proof() noexcept {}
        int value_ = 0;

    public:
        key_proof(key_proof const&) = delete("a proof of a held key stays with its holder");
    };
};

struct[[= dispatch_brand{}]] DispatchHeldBrand final {
    class key_proof final {
        constexpr key_proof() noexcept {}

    public:
        key_proof(key_proof const&) = delete("a proof of a held key stays with its holder");
    };
};

static_assert(HeldKeyBrand<CheckHeldBrand>);
static_assert(!HeldKeyBrand<NoProofBrand>);
static_assert(!HeldKeyBrand<PublicProofBrand>);
static_assert(!HeldKeyBrand<CopiedProofBrand>);
static_assert(!HeldKeyBrand<FullProofBrand>);
static_assert(!HeldKeyBrand<DispatchHeldBrand>);
static_assert(!HeldKeyBrand<Unkeyed>);

// The key of the holder costs no byte, and it opens the frame of its owner.
static_assert(sizeof(CheckHolder) == sizeof(FixedArray<int, 4, CheckHeldBrand>));
consteval bool holder_opens_its_owner() {
    CheckHolder holder{};
    return holder.fill_and_read() == 5;
}
static_assert(holder_opens_its_owner());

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

static_assert(sizeof(OwnHolder<CheckBrand>) == sizeof(int));
static_assert(!std::is_copy_constructible_v<OwnHolder<CheckBrand>>
              && !std::is_move_constructible_v<OwnHolder<CheckBrand>>);
static_assert(OwnHolderMake<OwnHolderOwner, CheckBrand, int>);
static_assert(!OwnHolderMake<FixedArrayOwner<int, 4>, CheckBrand>);
static_assert(!KeyedOwnerMake<OwnHolderOwner, CheckBrand, int>);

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

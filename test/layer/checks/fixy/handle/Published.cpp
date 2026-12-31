// The compile-time checks of fixy/handle/Published.h.

#include <fixy/handle/Published.h>

#include <foundation/Brand.h>
#include <foundation/Transfer.h>
#include <foundation/core/Ref.h>

#include <type_traits>

#include "../../../../fixy/publish_stage.h"

namespace fixy::handle {

namespace detail::published_checks {

// The brand of the store of the objects of the checks.  Plain states it, so
// to(object) gives a Ref of the brand.
struct Store final {};
struct Other final {};

struct Plain {
    using brand_type = Store;
    int value = 0;
};
struct HoldsBorrow {
    int& target;
};
using PublishesPlain = ::crucible_test::PublishStage<Plain>;
using PublishesAddresses = ::crucible_test::PublishStage<HoldsBorrow>;
// Classes with the alias that each caller can build: a plain one, and one that states
// the marks of a token.
struct SelfMade {
    using published_type = Plain;
};
struct[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] MarkedSelfMade {
    using published_type = Plain;
};
// Two classes with the marks and a public constructor: one takes a number, and one takes
// the object itself.
class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] MadeOfANumber {
    int number_ = 0;

public:
    using published_type = Plain;
    constexpr explicit MadeOfANumber(int number) noexcept : number_{number} {}
    [[nodiscard]] constexpr int number() const noexcept { return number_; }
};
class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] MadeOfTheObject {
    bool is_known_ = false;

public:
    using published_type = Plain;
    constexpr explicit MadeOfTheObject(Plain const& object) noexcept : is_known_{object.value != 0} {}
    [[nodiscard]] constexpr bool is_known() const noexcept { return is_known_; }
};

// The mint takes a proof that publishes the type, of a type whose const
// object two threads can read.
static_assert(CanPublish<PublishesPlain, Plain>);
static_assert(!CanPublish<PublishesPlain, HoldsBorrow> && !CanPublish<Plain, Plain>);
static_assert(!CanPublish<PublishesAddresses, HoldsBorrow>);
static_assert(!CanPublish<SelfMade, Plain> && !CanPublish<MarkedSelfMade, Plain>);
static_assert(!CanPublish<MadeOfANumber, Plain> && !CanPublish<MadeOfTheObject, Plain>);

// A Published takes a fresh brand: the erased brand gives no Published.
template <class Brand>
concept PublishedBrand = requires { typename Published<Plain, Brand>; };
static_assert(PublishedBrand<Store> && !PublishedBrand<::foundation::brand::DefaultBrand>);

// A Published states no fact: the walk proves its facts from a const T.
static_assert(::foundation::transfer::Sendable<Published<Plain, Store>>
              && ::foundation::transfer::Shareable<Published<Plain, Store>>);
static_assert(!::foundation::transfer::Sendable<Published<HoldsBorrow, Store>>);

// It gives the object only as const, it copies, and it keeps its brand.
static_assert(std::is_same_v<decltype(std::declval<Published<Plain, Store> const&>().get()), Plain const&>);
static_assert(std::is_same_v<decltype(std::declval<Published<Plain, Store> const&>().ref()),
                             ::foundation::core::Ref<Plain const, Store>>);
static_assert(std::is_nothrow_copy_constructible_v<Published<Plain, Store>>
              && !std::is_default_constructible_v<Published<Plain, Store>>);
static_assert(!std::is_convertible_v<Published<Plain, Store>, Published<Plain, Other>>);

consteval bool names_its_object() {
    Plain const first{.value = 3};
    Plain second{.value = 3};
    const Published<Plain, Store> one = mint_published(PublishesPlain::open(), ::foundation::core::to(first));
    const Published<Plain, Store> again = mint_published(PublishesPlain::open(), ::foundation::core::to(first));
    const Published<Plain, Store> other = mint_published(PublishesPlain::open(), ::foundation::core::to(second));
    return one.get().value == 3 && one == again && !(one == other);
}
static_assert(names_its_object());

// The object of the process that a declaration makes const publishes, and one that code
// can write does not.
inline constexpr Plain fixed_object{.value = 4};
static_assert(CanPublishRef<PublishesPlain, Plain const, ::foundation::core::StaticStorageBrand>);
static_assert(!CanPublishRef<PublishesPlain, Plain, ::foundation::core::StaticStorageBrand>);
static_assert(CanPublishRef<PublishesPlain, Plain const, Store> && CanPublishRef<PublishesPlain, Plain, Store>);
static_assert(mint_published(PublishesPlain::open(), ::foundation::core::ref_of_static<^^fixed_object>()).get().value
              == 4);

}  // namespace detail::published_checks

}  // namespace fixy::handle

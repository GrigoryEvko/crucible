// The compile-time checks of fixy/Tagged.h.

#include <fixy/Tagged.h>

#include <foundation/Brand.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/ByteFacts.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/TypeParts.h>

#include <cstdint>
#include <utility>

namespace fixy {

static_assert(sizeof(Tagged<int, tags::source::FromUser>) == sizeof(int));
static_assert(sizeof(Tagged<void*, tags::trust::Verified>) == sizeof(void*));
static_assert(sizeof(Tagged<long, tags::access::AppendOnly>) == sizeof(long));

namespace detail::tagged_self_test {

struct LookalikeTagged {
    using value_type = int;
    using tag_type = tags::source::FromUser;
};

using T_int_user = Tagged<int, tags::source::FromUser>;
using T_int_db = Tagged<int, tags::source::FromDb>;
using T_double_user = Tagged<double, tags::source::FromUser>;

static_assert(is_tagged_v<T_int_user>);
static_assert(is_tagged_v<T_int_db>);
static_assert(is_tagged_v<T_double_user>);
static_assert(is_tagged_v<T_int_user&>);
static_assert(is_tagged_v<T_int_user&&>);
static_assert(is_tagged_v<T_int_user const>);
static_assert(is_tagged_v<T_int_user const&>);
static_assert(is_tagged_v<T_int_user volatile>);
static_assert(!is_tagged_v<int>);
static_assert(!is_tagged_v<int*>);
static_assert(!is_tagged_v<T_int_user*>);
static_assert(!is_tagged_v<void>);
static_assert(!is_tagged_v<LookalikeTagged>);
static_assert(IsTagged<T_int_user>);
static_assert(IsTagged<T_int_db const&>);
static_assert(!IsTagged<int>);

// The float rule of equal, the pin of the mark equal_parts: the == of a
// Tagged tells +0 from -0, and the canonical NaN equals itself.
static_assert(mint_tagged<tags::source::FromUser>(0.0) != mint_tagged<tags::source::FromUser>(-0.0));
static_assert(mint_tagged<tags::source::FromUser>(::foundation::core::quiet_nan_of<double>)
              == mint_tagged<tags::source::FromUser>(::foundation::core::quiet_nan_of<double>));

}  // namespace detail::tagged_self_test

// The sentinel pair, rather than a production pair, is what makes the
// assertions below witness a structural property.  A production pair
// would only witness that the catalog has not yet grown that edge, and
// would red the day it does.
static_assert(RetagAllowed<tags::source::FromUser, tags::source::FromUser>,
              "RetagAllowed must admit identity (X -> X)");
static_assert(!RetagAllowed<detail::retag_sentinel::NeverFrom, detail::retag_sentinel::NeverTo>,
              "RetagAllowed MUST be fail-closed for any (From -> To) pair without an edge in "
              "fixy::tags::admitted_retags");
static_assert(retag_policy<tags::source::FromUser, tags::source::FromUser>::allowed,
              "retag_policy must agree with RetagAllowed on identity");
static_assert(!retag_policy<detail::retag_sentinel::NeverFrom, detail::retag_sentinel::NeverTo>::allowed,
              "retag_policy must agree with RetagAllowed on the sentinel pair");

// Which tags are earned, read off the catalog.  Each earned tag names a
// check, and the factory refuses it; each mintable tag names a source, a
// parameter of a pin family, or a tag that no edge enters.
static_assert(!MintableTag<tags::source::Sanitized> && !MintableTag<tags::source::IntegrityVerified>
                  && !MintableTag<tags::source::Loaded> && !MintableTag<tags::trust::Verified>
                  && !MintableTag<tags::trust::Tested> && !MintableTag<tags::trust::Assumed>,
              "a tag that names a check must come from retag along its discharge edge, never from mint_tagged");

// A keyed tag of this file, with a key that only its door can write, and
// a tag whose key has a public constructor.
class CheckKey;
struct CheckKeyed {
    using retag_key = CheckKey;
    using earned_from = tags::source::External;
    using drops_to = void;
};
class CheckKey {
    constexpr CheckKey() noexcept = default;
    friend struct CheckKeyDoor;

public:
    CheckKey(const CheckKey&) = delete("a key cannot copy");
    CheckKey(CheckKey&&) = delete("a key cannot move");
    CheckKey& operator=(const CheckKey&) = delete("a key cannot copy");
    CheckKey& operator=(CheckKey&&) = delete("a key cannot move");
    ~CheckKey() = default;
};
struct CheckKeyDoor {
    [[nodiscard]] static constexpr Tagged<int, CheckKeyed> retag(Tagged<int, tags::source::External>&& raw) noexcept {
        return ::fixy::retag<CheckKeyed>(std::move(raw), CheckKey{});
    }
};
struct PublicCheckKey {
    constexpr PublicCheckKey() noexcept = default;
    PublicCheckKey(const PublicCheckKey&) = delete("a key cannot copy");
    PublicCheckKey(PublicCheckKey&&) = delete("a key cannot move");
};
struct PublicKeyed {
    using retag_key = PublicCheckKey;
    using earned_from = tags::source::External;
};
static_assert(RetagKeyType<CheckKey> && !RetagKeyType<PublicCheckKey> && !RetagKeyType<int>,
              "a key has no public constructor, no copy and no move");
static_assert(KeyedTag<CheckKeyed> && ValidTaggedTag<CheckKeyed> && KeyedTagDropsToValue<CheckKeyed>,
              "a tag with a key, an earned_from tag and drops_to void is a keyed tag that drops to its value");
static_assert(!KeyedTag<PublicKeyed> && !ValidTaggedTag<PublicKeyed> && !MintableTag<PublicKeyed>,
              "a tag whose key has a public constructor is no tag");
static_assert(!MintableTag<CheckKeyed> && !RetagAllowed<tags::source::External, CheckKeyed>
                  && RetagAllowed<CheckKeyed, CheckKeyed> && !BoundaryTag<CheckKeyed>,
              "only the keyed retag enters a keyed tag, and identity stays admitted");
static_assert(CheckKeyDoor::retag(mint_tagged<tags::source::External>(5)).value() == 5,
              "the door of the key moves the value under the keyed tag");
static_assert(!std::is_trivially_copyable_v<Tagged<int, CheckKeyed>>,
              "a Tagged of a keyed tag is not trivially copyable, so no byte route builds one");
static_assert(MintableTag<tags::source::External> && MintableTag<tags::source::FromUser>
                  && MintableTag<tags::trust::Unverified> && MintableTag<tags::vessel_trust::FromPytorch>
                  && MintableTag<tags::source::CipherPath> && MintableTag<tags::access::RO>
                  && MintableTag<tags::version::V<3>>,
              "a tag that names where a value came from, or that no edge enters, is mintable");
static_assert(MintableTag<tags::source::X86Pinned> && MintableTag<tags::source::ArmPinned>
                  && MintableTag<tags::source::PortablePinned>,
              "an edge inside one pin family changes a parameter and records no check, so every pin is mintable");
// The tags of a boundary, read off the catalog: each tag that an edge takes
// into Sanitized.  A foreign text takes only such a tag, and the generic
// factory takes no foreign text.
static_assert(BoundaryTag<tags::source::External> && BoundaryTag<tags::source::ABIBoundary>
                  && BoundaryTag<tags::source::FromUser> && BoundaryTag<tags::source::FromDb>
                  && BoundaryTag<tags::source::FromConfig> && BoundaryTag<tags::source::FromUserPath>
                  && BoundaryTag<tags::source::FromEnvPath> && BoundaryTag<tags::source::FromConfigPath>,
              "a tag that the input sanitizer discharges names a boundary of the process");
static_assert(!BoundaryTag<tags::source::FromInternal> && !BoundaryTag<tags::source::Interned>
                  && !BoundaryTag<tags::source::Sanitized> && !BoundaryTag<tags::source::Recorded>
                  && !BoundaryTag<tags::source::CipherPath> && !BoundaryTag<tags::trust::Unverified>,
              "a tag of a value that the program made, or of a check, names no boundary");
static_assert(MintableTagOf<tags::source::FromInternal, ::foundation::core::TextView>
                  && !MintableTagOf<tags::source::FromInternal, ::foundation::core::ForeignText>
                  && !MintableTagOf<tags::source::External, ::foundation::core::ForeignText const&>,
              "a foreign text takes its tag only at its own door");
static_assert(
    std::is_same_v<decltype(mint_tagged<tags::source::ABIBoundary>(std::declval<::foundation::core::ForeignText>())),
                   Tagged<::foundation::core::TextView, tags::source::ABIBoundary>>,
    "the door of a foreign text gives its characters under the tag of the boundary");
static_assert(!std::is_default_constructible_v<Tagged<int, tags::trust::Verified>>
                  && std::is_default_constructible_v<Tagged<int, tags::source::FromUser>>,
              "an earned tag has no empty-slot door: a default value under it would claim a check that never ran");
static_assert(!std::is_trivially_copyable_v<Tagged<int, tags::source::Sanitized>>
                  && !std::is_trivially_copyable_v<Tagged<void*, tags::trust::Verified>>,
              "std::bit_cast must not build a value under an earned tag from bytes");
static_assert(std::is_trivially_copy_constructible_v<Tagged<int, tags::source::Sanitized>>
                  && std::is_trivially_move_constructible_v<Tagged<int, tags::source::Sanitized>>
                  && std::is_trivially_destructible_v<Tagged<int, tags::source::Sanitized>>,
              "the constructors stay trivial, so an earned value still passes in a register");
static_assert(std::is_trivially_copyable_v<Tagged<int, tags::source::External>>,
              "a tag that names a source keeps a trivially copyable wrapper for byte transport");
static_assert(!::foundation::lifetime::ImplicitLifetimeThroughout<Tagged<int, tags::source::Sanitized>>
                  && !::foundation::lifetime::ImplicitLifetimeThroughout<Tagged<int, tags::source::External>>,
              "the checked lifetime start refuses a Tagged over bytes");

// The record of the bytes of a value takes the source from the tag: outside for
// each tag of a boundary, at each depth of a class that holds the value, and own
// data for each other tag.  The check of a value ends that source.
namespace detail::tagged_source_checks {

namespace core = ::foundation::core;

struct HoldsPeerLength {
    std::uint64_t own = 0;
    Tagged<std::uint32_t, tags::source::External> length = mint_tagged<tags::source::External>(std::uint32_t{0});
};
static_assert(core::OutsideData<Tagged<int, tags::source::External>> && core::OutsideData<HoldsPeerLength>);
static_assert(core::OutsideData<Tagged<int, tags::source::FromUser>>
              && core::OutsideData<Tagged<int, tags::source::ABIBoundary>>
              && core::OutsideData<Tagged<int, tags::source::FromEnvPath>>);
static_assert(!core::OutsideData<Tagged<int, tags::source::Sanitized>>
              && !core::OutsideData<Tagged<int, tags::source::FromInternal>>
              && !core::OutsideData<Tagged<int, tags::source::Vendor>> && !core::OutsideData<int>);
static_assert(core::OutsideData<Tagged<Tagged<int, tags::source::External>, tags::source::Sanitized>>,
              "a tag around a value does not check the value inside it");

}  // namespace detail::tagged_source_checks

// The catalog's discipline, derived from the namespace.  The count is
// the one place a new edge must be acknowledged by hand: an edge is
// admitted the moment it is declared, and this pin is what makes the
// declaration a reviewed two-place edit.
static_assert(admitted_retag_count == ::foundation::fail_closed::edge_count<^^tags::admitted_retags>(),
              "fixy::tags::admitted_retags holds a different number of edges than admitted_retag_count.  An edge "
              "was added or removed: review it as the security change it is, then write the new count in the "
              "initializer of admitted_retag_count.");
static_assert(::foundation::fail_closed::every_edge_is_admitted<^^tags::admitted_retags>(),
              "every edge declared in fixy::tags::admitted_retags must be admitted by the "
              "fail-closed check that reads the same namespace");
static_assert(::foundation::fail_closed::is_antisymmetric<^^tags::admitted_retags>(),
              "fixy::tags::admitted_retags is a one-way ratchet: no edge may have its inverse "
              "admitted.  An inverse edge would let a proof, a sanitize pass or an integrity check "
              "be erased by relabelling.");
static_assert(::foundation::fail_closed::is_intra_namespace<^^tags::admitted_retags>(),
              "fixy::tags::admitted_retags must not cross tag families: laundering across "
              "orthogonal axes (source::* to trust::*, source::* to access::*) is never safe");

// A Tagged<void*, Tag> is an address that no reader follows (stated_address of
// foundation/core/TypeParts.h): an object of an arena keeps it, and the store
// gate of an epoch body reads it as no slot.  A Tagged of a pointer to an
// object stays a borrow, and so does an Option<void*>.
namespace detail::tagged_address_checks {

namespace core = ::foundation::core;

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};
struct[[= ::foundation::brand::arena_member_brand{}]] Member final {};

using Cookie = Tagged<void*, tags::source::External>;
static_assert(core::detail::is_stated_address_(core::detail::type_parts_v<Cookie>));
static_assert(
    core::detail::is_stated_address_(core::detail::type_parts_v<Tagged<void const*, tags::source::External>>));
static_assert(!core::detail::is_stated_address_(core::detail::type_parts_v<Tagged<int*, tags::source::External>>));
static_assert(core::ArenaKeeps<Cookie, Family> && !core::ArenaKeeps<Tagged<int*, tags::source::External>, Family>);

using MemberEpoch = ::foundation::alloc::Epoch<::foundation::alloc::EpochOf<Member>>;
using KeptCookie = core::Option<Cookie>;
using CookieBody = decltype([](KeptCookie& kept) noexcept {
    return [&kept](MemberEpoch&) noexcept { kept = core::none; };
}(std::declval<KeptCookie&>()));
static_assert(core::StoresNoEpochBorrowOutside<CookieBody> && !core::StoresNoBorrowOutside<CookieBody>);
using KeptAddress = core::Option<void*>;
using AddressBody = decltype([](KeptAddress& kept) noexcept {
    return [&kept](MemberEpoch&) noexcept { kept = core::none; };
}(std::declval<KeptAddress&>()));
static_assert(!core::StoresNoEpochBorrowOutside<AddressBody>);

}  // namespace detail::tagged_address_checks

}  // namespace fixy

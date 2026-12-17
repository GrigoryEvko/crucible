#pragma once

// The claim of the one live holder of a tag in the process, which an owner
// holds for its whole life, such as the one broker of huge pages of the
// process.
//
//   mint_singleton_claim<Tag>()   the claim, or no value while another claim
//                                 of the tag lives
//
// The claim is a member of its owner.  It moves into the owner, and it does
// not copy.  Its end frees the tag, so a later mint of the tag claims it
// again.  A claim that moved out holds no tag, and its end frees nothing.
//
// The claim keeps its live count in the registry of the singleton roots of
// foundation/permissions/Permission.h, one cell for the process, also when
// two shared libraries hold the door.  Its key is the key of
// singleton_claim_key<Tag>, so the claim of a tag and the singleton root of
// the same tag take two slots and do not meet.  A tag with no stable
// identity, such as a class with internal linkage, has no key, so the door
// refuses it.
//
// The mint is one exchange of the live count, with acq_rel order, and the end
// is one release store.  So the end of a holder happens before each access of
// the next holder.  The first mint of a tag also claims its slot in the
// registry, a cold walk of the slots.
//
// A child of fork() holds a copy of each claim of its parent in the copy of
// its owner.  The owner of the child decides whether the claim still serves.

#include <foundation/core/Choice.h>
#include <foundation/permissions/Permission.h>
#include <foundation/reflect/Hash.h>

namespace foundation::permissions {

// A tag of a singleton claim: a class with a stable identity, so the
// registry can key its live count.
template <class Tag>
concept SingletonClaimTag = ::foundation::reflect::HasStableIdentity<Tag>;

template <class Tag>
    requires SingletonClaimTag<Tag>
class SingletonClaim;

template <class Tag>
    requires SingletonClaimTag<Tag>
[[nodiscard]] ::foundation::core::Option<SingletonClaim<Tag>> mint_singleton_claim() noexcept;

namespace detail {

// The key of the claim of Tag in the registry, apart from the key of the
// singleton root of Tag.  It has no object.
template <class Tag>
struct singleton_claim_key {};

}  // namespace detail

// The claim of the one live holder of Tag (the claim).
template <class Tag>
    requires SingletonClaimTag<Tag>
class [[nodiscard]] SingletonClaim final {
public:
    SingletonClaim(SingletonClaim&& other) noexcept : is_held_{other.is_held_} { other.is_held_ = false; }
    SingletonClaim(SingletonClaim const&) = delete("a claim names the one live holder of its tag");
    SingletonClaim& operator=(SingletonClaim const&) = delete("a claim names the one live holder of its tag");
    SingletonClaim& operator=(SingletonClaim&&) =
        delete("an assignment would end the claim of the target in the middle of the life of its owner");

    ~SingletonClaim() {
        if (is_held_) detail::singleton_live_of_<detail::singleton_claim_key<Tag>>().store_release(false);
    }

private:
    SingletonClaim() noexcept = default;

    template <class Other>
        requires SingletonClaimTag<Other>
    friend ::foundation::core::Option<SingletonClaim<Other>> mint_singleton_claim() noexcept;

    bool is_held_ = true;
};

template <class Tag>
    requires SingletonClaimTag<Tag>
[[nodiscard]] ::foundation::core::Option<SingletonClaim<Tag>> mint_singleton_claim() noexcept {
    if (detail::singleton_live_of_<detail::singleton_claim_key<Tag>>().exchange_acq_rel(true)) {
        return ::foundation::core::none;
    }
    return ::foundation::core::some(SingletonClaim<Tag>{});
}

}  // namespace foundation::permissions

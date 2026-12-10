// The compile-time checks of fixy/session/Stepping.h.

#include <fixy/session/Stepping.h>
#include <fixy/session/Watch.h>

#include <cstdint>
#include <meta>

namespace fixy::session {

namespace check {

static_assert(std::is_empty_v<Off>, "check::Off must be empty, or [[no_unique_address]] cannot collapse it and a "
                                    "handle under the unchecked policy stops costing exactly its Resource.");

static_assert(!std::is_empty_v<Enforced>, "check::Enforced must carry state.  An empty Enforced would be Off wearing "
                                          "the enforcing name: every handle would report itself consumed and the "
                                          "destructor check would pass for a leaked protocol.");

static_assert(!std::is_empty_v<Cancel>, "check::Cancel must carry state.  An empty Cancel cannot tell a live handle "
                                        "from a consumed one, so it cannot know when to send the cancellation.");

static_assert(!std::is_same_v<Enforced, Cancel>, "check::Enforced and check::Cancel must be different types, "
                                                 "because the policy is part of the handle type.");

static_assert(sizeof(HandleSite) == 2 * sizeof(void*),
              "the site of a handle is the pointer of its file and its line, so a move copies two words.");

// The layout of a checking policy.  The site leaves its tail bytes to the flag
// and the holder slot (no_unique_address), and the key of fixy/session/Watch.h
// fills the word after the site.  The members of policy_record are private, so
// the check reads their offsets through reflection, in the order of their
// declaration: site_, flag_, holder_ and endpoint_.  The pins stand for the
// record of each checking policy, and HandleSite has one form in each build: a
// site that names a file and the empty site are the same two words.  If a
// change of HandleSite takes its tail bytes, the flag and the key move and the
// build fails here.  Then grow the policy and move these pins.  Do not make
// the generation of the key smaller.  The members come as a constant array,
// so the loop reads no container.
template <std::meta::info Record>
inline constexpr std::meta::info record_members_ = std::meta::reflect_constant_array(
    std::meta::nonstatic_data_members_of(Record, std::meta::access_context::unchecked()));

// True when the policy record holds its flag (the second member) in the tail
// bytes of its site, after the pointer of the file and the line, and its key
// (the fourth member) in the word after the site.  The platform has words of
// 8 bytes, so the site ends at 16.
template <std::meta::info Record>
[[nodiscard]] consteval bool has_pinned_layout() {
    unsigned position = 0;
    bool is_flag_pinned = false;
    bool is_key_pinned = false;
    for (std::meta::info const member : [:record_members_<Record>:]) {
        if (position == 1) is_flag_pinned = std::meta::offset_of(member).bytes == 12;
        if (position == 3) is_key_pinned = std::meta::offset_of(member).bytes == 16;
        ++position;
    }
    return position == 4 && is_flag_pinned && is_key_pinned;
}

static_assert(sizeof(watch::endpoint_id) == sizeof(std::uint64_t),
              "the key of a session is one word: the index of its record and the word of its generation");

static_assert(has_pinned_layout<^^detail::policy_record<AbandonAction::Abort, detail::HolderCheck::EachStep>>()
                  && has_pinned_layout<^^detail::policy_record<AbandonAction::Cancel, detail::HolderCheck::EachStep>>()
                  && has_pinned_layout<^^detail::policy_record<AbandonAction::Abort, detail::HolderCheck::AtThePin>>()
                  && has_pinned_layout<^^detail::policy_record<AbandonAction::Cancel, detail::HolderCheck::AtThePin>>(),
              "the flag of a checking policy sits in the tail bytes of its site, and the key of fixy/session/Watch.h "
              "fills the word after the site");

// The brand of a thread of the checks below.
struct ProbeThread final {};

static_assert(sizeof(Enforced) == sizeof(void*) + sizeof(HandleSite) && sizeof(Cancel) == sizeof(Enforced)
                  && sizeof(Pinned<ProbeThread>) == sizeof(Enforced)
                  && sizeof(PinnedCancel<ProbeThread>) == sizeof(Enforced),
              "a checking policy holds its site, its flag, its holder slot and the key of its session in three "
              "words, and it keeps no count of steps: a handle in a loop keeps that count (fixy/session/Handle.h).");

// An owning entry point opens a tracked policy as the pinned policy of the
// same action on the thread of its context, and keeps each other policy.
static_assert(std::is_same_v<detail::owned_policy_t<Enforced, ProbeThread>, Pinned<ProbeThread>>,
              "with_session and a forked side must open check::Enforced as check::Pinned.");
static_assert(std::is_same_v<detail::owned_policy_t<Cancel, ProbeThread>, PinnedCancel<ProbeThread>>,
              "with_session and a forked side must open check::Cancel as check::PinnedCancel.");
static_assert(
    std::is_same_v<detail::owned_policy_t<Pinned<ProbeThread>, ProbeThread>, Pinned<ProbeThread>>
        && std::is_same_v<detail::owned_policy_t<PinnedCancel<ProbeThread>, ProbeThread>, PinnedCancel<ProbeThread>>
        && std::is_same_v<detail::owned_policy_t<Off, ProbeThread>, Off>,
    "an owning entry point must keep a pinned policy and check::Off as they are.");

// A brand that names no thread pins nothing: under it, an owning entry point
// keeps the tracked policy, with its holder check at each step.
static_assert(std::is_same_v<detail::owned_policy_t<Enforced, ::foundation::effects::calling_thread>, Enforced>
                  && std::is_same_v<detail::owned_policy_t<Cancel, ::foundation::effects::calling_thread>, Cancel>,
              "an owning entry point under calling_thread must keep the tracked policy.");

// The two turns of a pin keep the brand of the thread.
static_assert(std::is_same_v<detail::policy_turn<Enforced, ProbeThread>::type, Pinned<ProbeThread>>
                  && std::is_same_v<detail::policy_turn<Pinned<ProbeThread>, ProbeThread>::type, Enforced>,
              "a pin turns check::Enforced into check::Pinned of the brand of its thread, and back.");
static_assert(detail::is_pinned_policy(^^Pinned<ProbeThread>) && detail::is_pinned_policy(^^PinnedCancel<ProbeThread>)
                  && !detail::is_pinned_policy(^^Enforced) && !detail::is_pinned_policy(^^Off),
              "is_pinned_policy must answer true for a pinned policy and false for each other policy.");

}  // namespace check

static_assert(AbandonmentPolicy<check::Enforced>);
static_assert(AbandonmentPolicy<check::Cancel>);
static_assert(AbandonmentPolicy<check::Off>);

}  // namespace fixy::session

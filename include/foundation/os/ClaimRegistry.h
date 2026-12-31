#pragma once

// The registry of keyed slots that a process claims one time each: the first
// use of a key claims the first free slot, and each later use of the key
// finds that slot.
//
//   RegistryIds{type_id, name_hash}   the key of a slot: two words of 64 bits
//   registry.index_of(key)            the slot of the key, which the first
//                                     use claims and publishes, or a refusal
//   registry.find(key)                the slot of a published key, with no
//                                     claim, or none
//   registry.claim_holding(key, hold) index_of, with a call of hold between
//                                     the claim of a free slot and the
//                                     publish, for a test of the wait
//   registry.has_waiters(index, nondet)
//                                     true when a thread parks on the claim
//                                     of the slot
//
// Slots
//   A slot holds a state word and the two words of its key.  A claim takes
//   the first slot that is not published, so a claim of slot I + 1 starts
//   only after slot I is published.  So the published slots come first, and
//   find stops at the first slot that is not published.  A slot is never
//   free again in the process that published it.
//
// State
//   free              0, a slot that no thread claims
//   published         1, a slot whose key a reader with acquire sees
//   claiming(M)       M + 1, a claim of the process whose mark is M
//   The mark M of a process is its fork epoch (foundation/os/Fork.h), folded
//   to 30 bits, plus one.  So M is never zero, a claiming word is 2 or more,
//   and it leaves the top bit free.  The word is a SleeperWord
//   (foundation/os/SleeperWord.h), whose top bit says that a thread sleeps.
//
// Claim
//   A claimer takes a free slot with a compare-and-swap to claiming(M),
//   stores the two words of the key with release, and publishes the slot
//   with change_to of the word.  A claim with no thread that sleeps makes no
//   system call.
//
// Wait
//   A thread that meets claiming(M) of its own process runs the wait of the
//   word: a spin for kShortSpin (foundation/os/WaitBudget.h), which is about
//   one park and its wake, and then sleeps.  The spin also ends at the sign of
//   a lost core.  The window of a claim is three stores, so a claimer that
//   holds its core publishes in the spin.  A claim before the start-up hook of
//   the facts meets a budget with no spin, so its waiter parks at once by
//   design.  The thread keeps the open envelopes of its outbox, because the
//   allocator lies above this door and the window is short.
//
// Fork
//   A fork in the middle of a claim copies claiming(M) of the parent into
//   the child, where no thread ends it.  The child has another mark, because
//   the registry arms the fork epoch before its first claim, so each later
//   fork raises the epoch of its child.  A thread that reads a claiming word
//   of another mark takes the slot over with a compare-and-swap and claims
//   it again, for its own key.  The claim of the parent published nothing,
//   so no reader of the child holds its slot.  Two processes 2^30 forks
//   apart share a mark.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/IoTag.h>
#include <foundation/os/SleeperWord.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::os {

// The key of a slot: a stable type id and a second hash of the same name.  A
// key that meets the type id of a published slot with another second word
// is a collision of two names.
struct RegistryIds {
    std::uint64_t type_id = 0;
    std::uint64_t name_hash = 0;
};

// Why index_of gives no slot.
enum class RegistryRefusal : std::uint8_t {
    // A published slot holds the type id of the key with another second word.
    key_collision,
    // Each slot holds another key.
    full,
};

namespace detail {

inline constexpr std::uint32_t kClaimFree = 0;
inline constexpr std::uint32_t kClaimPublished = 1;

// The claiming word of the mark (state).
[[nodiscard]] constexpr std::uint32_t claiming_word(std::uint32_t mark) noexcept { return mark + 1U; }

// True when the word is a claim of the mark.
[[nodiscard]] constexpr bool is_claim_of(std::uint32_t word, std::uint32_t mark) noexcept {
    return word > kClaimPublished && word == claiming_word(mark);
}

// The state of a slot for the word that its waiters sleep on (SleeperWord of
// foundation/os/SleeperWord.h).
struct ClaimState final {
    std::uint32_t raw = kClaimFree;

    [[nodiscard]] constexpr bool is_waited_on() const noexcept { return raw > kClaimPublished; }
};

// The parts that do not depend on the count of a registry are in the door
// file src/foundation/os/ClaimRegistry.cpp, so this header stays light for
// each unit that includes it.

// Arms the fork epoch, and gives the mark of the calling process: its fork
// epoch folded to 30 bits, plus one (state, fork).  The fold keeps each claiming
// word below 2^31.  A refusal of the C library to arm ends the process,
// because a fork could then leave a child that waits for a claim for ever.
// Complexity: one load after the first arm.
[[nodiscard]] std::uint32_t claim_mark_after_arm() noexcept;

// The wait of a thread that meets a claim of its own process on the state
// word (wait): a spin of kShortSpin, then a park on the word until it leaves the
// claim.  The park never gives up.
void wait_for_claim_publish(SleeperWord<ClaimState>& state) noexcept;

// The hold of index_of: no call between the claim and the publish.
struct NoHold {
    void operator()() const noexcept {}
};

}  // namespace detail

// The registry (slots, state, claim, wait, fork).  It does not copy or move,
// because a waiter sleeps on the address of a state word.  A constinit
// registry of the process needs no constructor at run time.
template <std::size_t Count>
    requires ::foundation::core::IndexCount<Count>
class ClaimRegistry final : ::foundation::Pinned<ClaimRegistry<Count>> {
public:
    using Slot = ::foundation::core::Index<Count>;
    using IndexResult = ::foundation::core::Result<Slot, RegistryRefusal>;

    constexpr ClaimRegistry() noexcept = default;

    [[nodiscard]] static constexpr std::size_t size() noexcept { return Count; }

    // The slot of the key: the published slot that holds it, or the first
    // free slot, which the call claims and publishes (claim).  Complexity:
    // linear in Count, and one wait for each slot that a claim of another
    // thread holds.
    [[nodiscard, gnu::cold, gnu::noinline]] IndexResult index_of(RegistryIds key) noexcept {
        detail::NoHold hold{};
        return index_of_(key, hold);
    }

    // index_of, with a call of hold after the claim of a free slot and
    // before the stores of its key and its publish, for a test that keeps a
    // slot in the middle of its claim.  Complexity: the complexity of
    // index_of, and the cost of hold.
    template <class Hold>
        requires ::foundation::linear::LentNothrowCall<Hold&>
    [[nodiscard, gnu::cold, gnu::noinline]] IndexResult claim_holding(RegistryIds key, Hold& hold) noexcept {
        return index_of_(key, hold);
    }

    // The published slot of the key, or none, with no claim and no wait
    // (slots).  A key whose type id meets another second word gives none.
    // Complexity: linear in the published slots.
    [[nodiscard]] ::foundation::core::Option<Slot> find(RegistryIds key) const noexcept {
        for (Slot const slot : ::foundation::core::IndexRange<Count>{}) {
            if (states_.at(slot).load_acquire().raw != detail::kClaimPublished) return ::foundation::core::none;
            if (type_ids_.at(slot).load_acquire() != key.type_id) continue;
            if (name_hashes_.at(slot).load_acquire() != key.name_hash) return ::foundation::core::none;
            return ::foundation::core::Option<Slot>::some(slot);
        }
        return ::foundation::core::none;
    }

    // True when a thread parks on the claim of the slot (wait).  The answer
    // changes with the threads, so the read takes the bare tag of Nondet.
    [[nodiscard]] bool has_waiters(Slot slot, ::foundation::core::Nondet /*nondet*/) const noexcept {
        return states_.at(slot).is_marked();
    }

private:
    using StateWord = SleeperWord<detail::ClaimState>;
    using KeyWord = ::foundation::core::Atomic<std::uint64_t>;

    template <class Hold>
    [[nodiscard]] IndexResult index_of_(RegistryIds key, Hold& hold) noexcept {
        std::uint32_t const mark = detail::claim_mark_after_arm();
        for (Slot const slot : ::foundation::core::IndexRange<Count>{}) {
            for (;;) {
                detail::ClaimState const seen = states_.at(slot).load_acquire();
                if (seen.raw == detail::kClaimPublished) break;
                if (detail::is_claim_of(seen.raw, mark)) {
                    states_.with_element(slot, [](StateWord& word) noexcept { detail::wait_for_claim_publish(word); });
                    continue;
                }
                // A free slot, or a claim of a parent that a fork stopped,
                // which no thread of this process ends (fork).
                bool const is_claimed = states_.with_element(slot, [seen, mark](StateWord& word) noexcept {
                    return word.try_take_over(seen, detail::ClaimState{detail::claiming_word(mark)});
                });
                if (!is_claimed) continue;
                hold();
                publish_(slot, key);
                return IndexResult{slot};
            }
            if (type_ids_.at(slot).load_acquire() != key.type_id) continue;
            if (name_hashes_.at(slot).load_acquire() != key.name_hash) {
                return ::foundation::core::err(RegistryRefusal::key_collision);
            }
            return IndexResult{slot};
        }
        return ::foundation::core::err(RegistryRefusal::full);
    }

    // The stores of the key and the publish of a claimed slot (claim).
    void publish_(Slot slot, RegistryIds key) noexcept {
        type_ids_.with_element(slot, [&key](KeyWord& word) noexcept { word.store_release(key.type_id); });
        name_hashes_.with_element(slot, [&key](KeyWord& word) noexcept { word.store_release(key.name_hash); });
        states_.with_element(slot, [](StateWord& word) noexcept {
            word.template change_to<detail::ClaimState{detail::kClaimPublished}>();
        });
    }

    ::foundation::core::FixedArray<StateWord, Count> states_{};
    ::foundation::core::FixedArray<KeyWord, Count> type_ids_{};
    ::foundation::core::FixedArray<KeyWord, Count> name_hashes_{};
};

}  // namespace foundation::os

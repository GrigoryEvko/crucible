#pragma once

// One iteration is one transaction. It records, then commits once its region
// is built and hashed, then becomes the live one. The transaction it displaced
// is kept rather than discarded, so a regression can restore it.
//
// One thread owns the log, and every state read here is a plain read for that
// reason. The type holds that rule instead of a comment: each member takes a
// proof of type Owner, and only the owning thread can hold one. A second
// thread that wants a change sends it to the owner as a message.

#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/CyclicBuffer.h>
#include <fixy/Mutation.h>
#include <fixy/session/StepId.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Identity.h>
#include <foundation/core/Oracle.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible {

enum class TxStatus : uint8_t {
    RECORDING,  // the ring is accepting operations for this transaction
    CLOSED,  // an iteration boundary was reached and the ring is sealed
    COMMITTED,  // the region is built and its hashes are computed
    ACTIVE,  // this region is the live one
    SUPERSEDED,  // a newer transaction took over, but this one is kept
    ROLLED_BACK,  // quality regressed and the previous transaction was restored
};

struct Transaction {
    // Replay determinism rests on this, so the type rejects a write that goes
    // backwards or wraps. Recycling a slot deliberately returns it to zero
    // before the new value is set: per-transaction monotonicity restarts with
    // the slot, and it is the log's own fill counter that keeps the sequence
    // of slots ordered.
    ::fixy::Monotonic<uint64_t> step_id = ::fixy::mint_monotonic<uint64_t>(0);
    // The place of the last displacement of this transaction in the order of
    // the displacements of its log, or zero when no activation displaced it.
    // A rollback restores the superseded transaction with the largest place,
    // so the order of the claims does not choose the rollback target.  A
    // restored transaction that the log displaces again gets a later place.
    ::fixy::Monotonic<uint64_t> displacement_order = ::fixy::mint_monotonic<uint64_t>(0);
    ContentHash content_hash;  // zero until the transaction commits
    MerkleHash merkle_root;  // zero until the transaction commits
    // The place of the last event of this transaction in the order of the
    // events of its log: a claim, a commit, an activation, a displacement or
    // a rollback.  Zero until the log stamps the transaction.  The log keeps
    // the count, so two runs of one computation give the same stamps.  A time
    // for a person goes to the sink of fixy/os/TimingSink.h, which only a
    // context whose row holds Nondet reads.
    ::fixy::Monotonic<uint64_t> event_order = ::fixy::mint_monotonic<uint64_t>(0);
    // The place of the claim of this transaction in the order of the claims
    // of its log.  A CommittedTx holds it, so the log tells a transaction from
    // a later one in the same slot.
    ::fixy::Monotonic<uint64_t> claim_order = ::fixy::mint_monotonic<uint64_t>(0);
    TxStatus status = TxStatus::RECORDING;
    ::fixy::FixedArray<uint8_t, 15> pad{};
};

// A proof that the caller is the one thread that owns some state. It is
// empty, so it costs nothing at a call. It cannot be copied or moved, so a
// thread cannot hand it to another thread by value. It has no public default
// constructor, so only its owner can build one. It is not trivially copyable
// and not an implicit-lifetime type, so no bit_cast and no lifetime start over
// bytes can build one either.
//
// This is the ownership half of concurrent separation logic (O'Hearn,
// Resources, Concurrency and Local Reasoning, 2007): one thread owns the
// resource, and the frame rule keeps every other thread out of it.
//
// GCC counts a class whose copy and move are all deleted as trivially
// copyable, so an owner type also needs a destructor that is not trivial.
// An empty user-provided destructor is enough and costs nothing.
template <typename P>
concept OwnerProof =
    std::is_empty_v<P> && !std::is_copy_constructible_v<P> && !std::is_move_constructible_v<P>
    && !std::is_default_constructible_v<P> && !std::is_trivially_copyable_v<P> && !std::is_implicit_lifetime_v<P>;

// The refusal of an activation.
enum class TxRefusal : uint8_t {
    stale = 1,  // a later claim reused the slot of the transaction, or the token names a different log
    not_committed = 2,  // the transaction is not in the committed state
    not_recording = 3,  // the transaction of the draft is not in the recording state
};

// The key of the region of a transaction: a key of the store that owns the
// region, such as a key of a SlotMap, which gives no value after the store
// releases the region.  The log copies it and compares it, and holds no
// borrow of the region.
template <class Key>
concept TxRegionKey = std::is_nothrow_copy_constructible_v<Key> && std::is_nothrow_destructible_v<Key>
                   && std::equality_comparable<Key> && (!std::is_reference_v<Key>) && (!std::is_pointer_v<Key>);

template <uint32_t N, OwnerProof Owner, TxRegionKey RegionKey, ::foundation::brand::IsBrand HolderBrand>
class TransactionLog;

// The body of a read of a transaction: it takes the transaction as const, and
// it gives a value that holds no borrow.
template <class Body>
concept TxReadBody =
    ::fixy::CyclicBody<Body, Transaction const> && !std::is_void_v<std::invoke_result_t<Body&&, Transaction const&>>;

// The body of a read of a transaction of a held log: a read body that reaches
// no key of the brand of the log and no erased object (the gate of the holder
// key of foundation/core/KeyedMint.h).  So it reaches no door of the log.
template <class Body, class KeyBrand>
concept HeldTxReadBody = TxReadBody<Body> && ::foundation::core::ReachesNoLoanKey<Body, KeyBrand>
                      && ::foundation::core::ReachesNoErasedObject<Body>;

// A committed transaction of a log: the slot of the transaction, the place of
// its claim and the Identity of its log.  It holds no reference, so it
// outlives each later claim, and the log refuses it once a later claim reused
// its slot.  Only the log builds one, so no code builds one from integers.
//
// The brand of a held log is in its type, so a CommittedTx of one log does
// not reach a log of a different brand.  But a brand names the mint site of a
// log, and not one log: two runs of one site, such as two turns of a loop,
// give two logs of one brand, and each log of Unkeyed has the one brand
// Unkeyed.  The slot and the claim of a token then name a transaction of the
// second log too.  So the token carries the Identity of its log, and each door
// of the log compares it at run time with the claim.
template <uint32_t N, class Brand>
class CommittedTx final {
public:
    [[nodiscard]] friend constexpr bool operator==(CommittedTx const&, CommittedTx const&) noexcept = default;

private:
    template <uint32_t, OwnerProof, TxRegionKey, ::foundation::brand::IsBrand>
    friend class TransactionLog;

    constexpr CommittedTx(::fixy::Index<N> slot, uint64_t claim, ::foundation::core::Identity log) noexcept
        : slot_{slot}, claim_{claim}, log_{log} {}

    ::fixy::Index<N> slot_;
    uint64_t claim_ = 0;
    ::foundation::core::Identity log_;
};

// The draft of the transaction of the last claim of a log.  Only a draft
// writes its transaction, and a draft ends only through the commit or the
// abandon of its log, which take it by reference.  It does not move, so no
// code makes a second draft of one claim.  begin_tx gives it as a prvalue.
// A later claim can run while a draft lives, and N claims reuse the slot of the
// draft, so the commit and the read of a draft compare its claim and refuse a
// stale draft.  A draft carries the Identity of its log, for the reason of a
// CommittedTx, and each door that takes a draft requires the Identity of its
// own log.
template <uint32_t N, class Brand>
class [[nodiscard]][[= ::foundation::linear::linear{}]] TxDraft final {
public:
    TxDraft(TxDraft const&) = delete("a draft is the one writer of its transaction");
    TxDraft& operator=(TxDraft const&) = delete("a draft is the one writer of its transaction");
    TxDraft(TxDraft&&) = delete("a draft is the one writer of its transaction: it stays where begin_tx built it, and "
                                "commit or abandon takes it by reference");
    TxDraft& operator=(TxDraft&&) = delete("a draft names one transaction for its life");
    ~TxDraft() = default;

private:
    template <uint32_t, OwnerProof, TxRegionKey, ::foundation::brand::IsBrand>
    friend class TransactionLog;

    [[nodiscard]] constexpr TxDraft(::fixy::Index<N> slot, uint64_t claim, ::foundation::core::Identity log) noexcept
        : slot_{slot}, claim_{claim}, log_{log} {}

    // The end of the draft.  Only the log calls it.
    constexpr void end_() && noexcept {}

    ::fixy::Index<N> slot_;
    uint64_t claim_ = 0;
    ::foundation::core::Identity log_;
};

// The log stamps each event of a transaction with the next place of its own
// count, and it reads no clock.  A clock time in a log makes two runs of one
// computation give two logs.  So no method of the log takes the tag of
// Nondet, and a body whose context holds no Nondet can roll the log back.
//
// Doors
//   begin_tx claims a slot and gives a TxDraft.  commit consumes the draft and
//   gives a CommittedTx, which activate takes, also after later claims and in
//   any order.  A claim never recycles the slot of the active transaction or
//   the slot of the rollback target.  active and previous give the CommittedTx
//   of their transaction, and with_tx lends a transaction as const to a body.
//   No door gives a reference to a transaction out.  region_of gives the key
//   of the region of a committed transaction, which the log keeps beside the
//   ring.
//
// Regions
//   A transaction holds plain values.  The log keeps the key of the region of
//   each slot in its own array, and a fresh claim clears the key of its slot.
//   So a body of a door of the ring reaches no borrow, and no body can keep a
//   borrow of a slot.  The key names the region in the store that owns it,
//   with a generation, so a key of a region that the store released gives no
//   value at a lookup of the store.
//
// Identity
//   Each log holds an Identity that its constructor mints, so no caller gives
//   a log the Identity of a different log.  Each CommittedTx and each draft
//   carries the Identity of its log, and each door that takes one compares
//   it.  A stored CommittedTx can go stale in correct code, so activate,
//   with_tx and region_of refuse a token of a different log as stale.  A draft
//   is linear, and only the door of its own log makes one, so a draft of a
//   different log at commit, abandon or with_draft ends the process.  That
//   check holds in each build, because a precondition is only an assumption
//   under the ignore semantic, and the log would write or read the
//   transaction of another claim.
//
// Holder
//   A log of a brand is a held log: the holder of its own key (the holder key
//   of foundation/core/KeyedMint.h), as a holder Keyed of
//   foundation/core/Keyed.h is.  A local held log comes from
//   mint_keyed(transaction_log_owner<N, Owner>), with the fresh brand of its
//   call, and a member names a brand of its class.  No door takes a key, and
//   the gate of each read door refuses a body that reaches the log, so no code
//   of a body claims the slot that the body reads.  A log of Unkeyed, such as
//   the log of a Vigil, has the same doors, and its read doors have no gate.
//
// Transfer fact.  The log states sendable{} (foundation/Transfer.h).  Each
// member of the log takes the proof of its owner, and the proof stays on the
// thread that owns the log (OwnerProof).  So a borrow of the log that a job
// uses on the thread of its owner while the caller waits has one user at a
// time.  No field is bound to one thread: the log holds no claim and no cell
// of a thread, and no reference into itself.
// The brand parameter has the name HolderBrand, and not the name Brand of Keyed,
// because its default Unkeyed is the plain log and no erased identity.
template <uint32_t N, OwnerProof Owner, TxRegionKey RegionKey,
          ::foundation::brand::IsBrand HolderBrand = ::foundation::core::Unkeyed>
class[[= ::foundation::transfer::sendable{}]]
     [[= ::foundation::core::loan_key_mark_when<::foundation::core::IsKeyBrand<HolderBrand>>]] TransactionLog {
    static_assert((N & (N - 1)) == 0, "N must be a power of 2");
    // A claim in a full ring keeps two slots: the slot of the active
    // transaction and the slot of the rollback target.  The ring must hold
    // a third slot for the claim.  N is a power of 2, and the smallest such
    // ring holds 4 slots.  With the fourth slot, a claim also never recycles
    // the slot of the last claim.
    static_assert(N >= 4,
                  "N must be at least 4: a claim keeps the slots of the active transaction and the rollback target, "
                  "and N is a power of 2");

    static constexpr bool is_held_ = ::foundation::core::IsKeyBrand<HolderBrand>;

    // The brand of the key of a held log (the holder key of
    // foundation/core/KeyedMint.h).  It is private, so no code outside the
    // log names the type of the key.
    using key_brand = typename ::foundation::core::HolderKey<TransactionLog>::brand;

public:
    // The slots, the write cursor and the fill counter as one composition, so
    // the wrap masking and the saturating fill live in the type rather than
    // being open-coded at each use. The fill saturates at the capacity instead
    // of failing, and never moves backwards.  Only the log reaches its ring,
    // and no body of a read door of a held log reaches the log, so the ring
    // has no key of its own.
    using Ring = ::fixy::CyclicBuffer<Transaction, N>;
    using Committed = CommittedTx<N, HolderBrand>;
    using Draft = TxDraft<N, HolderBrand>;
    using Slot = ::fixy::Index<N>;

    TransactionLog() noexcept = default;

    TransactionLog(const TransactionLog&) = delete("TransactionLog holds the one active transaction of its ring");
    TransactionLog&
    operator=(const TransactionLog&) = delete("TransactionLog holds the one active transaction of its ring");
    TransactionLog(TransactionLog&&) = delete("a draft and a CommittedTx name a slot of this log");
    TransactionLog& operator=(TransactionLog&&) = delete("a draft and a CommittedTx name a slot of this log");

    [[nodiscard, gnu::cold]] Draft begin_tx(Owner const& /*owner*/, ::fixy::session::StepId step) noexcept {
        Slot const slot = claim_(step);
        return Draft{slot, claim_of_(slot), identity_};
    }

    // Commits the transaction of the draft.  A zero root is refused. Zero is
    // what a subtree hash reads before it is computed, and it is also what a
    // freshly recycled slot holds, so a committed entry carrying zero is
    // indistinguishable from an uncommitted one and any search over the log
    // becomes ambiguous. Refusing it here also catches the case where the
    // commit runs before the hash was recomputed.
    //
    // A later begin_tx can run while a draft lives, and N claims reuse the
    // slot of the draft.  So the commit compares the claim and the recording
    // state, and refuses a stale draft.
    [[nodiscard]] ::fixy::Result<Committed, TxRefusal> commit(Owner const& /*owner*/, Draft&& draft, RegionKey region,
                                                              ContentHash content_hash,
                                                              MerkleHash merkle_root) noexcept {
        require_own_draft_(draft);
        Committed const committed{draft.slot_, draft.claim_, draft.log_};
        std::move(draft).end_();
        if (!names_live_(committed)) return ::fixy::err(TxRefusal::stale);
        if (!is_recording_(committed.slot_)) return ::fixy::err(TxRefusal::not_recording);
        commit_(committed, region, content_hash, merkle_root);
        return committed;
    }

    // Ends the draft with no commit.  The transaction stays in its slot in the
    // recording state, and a later claim reuses the slot.
    void abandon(Owner const& /*owner*/, Draft&& draft) noexcept {
        require_own_draft_(draft);
        std::move(draft).end_();
    }

    // Makes a committed transaction the active one, and gives the transaction
    // that it displaces, the target of a rollback, or no value.
    [[nodiscard]] ::fixy::Result<::fixy::Option<Committed>, TxRefusal> activate(Owner const& /*owner*/,
                                                                                Committed committed) noexcept {
        return activate_(committed);
    }

    // Restores the most recently displaced transaction and marks the current
    // one rolled back. Returns false when there is nothing to restore.
    [[nodiscard]] bool rollback(Owner const& /*owner*/) noexcept { return rollback_(); }

    // The active transaction, or no value when no transaction is active.
    [[nodiscard]] ::fixy::Option<Committed> active(Owner const& /*owner*/) const noexcept {
        return committed_of_(active_);
    }

    // The rollback target, or no value (the target).
    [[nodiscard]] ::fixy::Option<Committed> previous(Owner const& /*owner*/) const noexcept {
        return committed_of_(previous_slot_());
    }

    // Lends a committed transaction as const to body, or refuses a transaction
    // whose slot a later claim reused.  The body of a held log reaches no
    // key of the log and no erased object (the holder).
    template <class Body>
        requires TxReadBody<Body> && ((!is_held_) || HeldTxReadBody<Body, key_brand>)
    [[nodiscard]] ::fixy::Result<std::invoke_result_t<Body&&, Transaction const&>, TxRefusal>
    with_tx(Owner const& /*owner*/, Committed committed, Body&& body) const noexcept {
        return with_tx_(committed, static_cast<Body&&>(body));
    }

    // Lends the transaction of a draft as const to body, or refuses a draft
    // whose slot a later claim reused, for the reason of the commit above.
    template <class Body>
        requires TxReadBody<Body> && ((!is_held_) || HeldTxReadBody<Body, key_brand>)
    [[nodiscard]] ::fixy::Result<std::invoke_result_t<Body&&, Transaction const&>, TxRefusal>
    with_draft(Owner const& /*owner*/, Draft const& draft, Body&& body) const noexcept {
        require_own_draft_(draft);
        return with_tx_(Committed{draft.slot_, draft.claim_, draft.log_}, static_cast<Body&&>(body));
    }

    // A body of a read door of a held log that reaches the log, or that
    // reaches an erased object, binds to these overloads, so the refusal gives
    // its reason.
    template <class Body>
        requires is_held_ && TxReadBody<Body> && (!::foundation::core::ReachesNoLoanKey<Body, key_brand>)
    void with_tx(Owner const& owner, Committed committed,
                 Body&& body) const noexcept = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class Body>
        requires is_held_ && TxReadBody<Body> && ::foundation::core::ReachesNoLoanKey<Body, key_brand>
                  && (!::foundation::core::ReachesNoErasedObject<Body>)
    void with_tx(Owner const& owner, Committed committed,
                 Body&& body) const noexcept = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class Body>
        requires is_held_ && TxReadBody<Body> && (!::foundation::core::ReachesNoLoanKey<Body, key_brand>)
    void with_draft(Owner const& owner, Draft const& draft,
                    Body&& body) const noexcept = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class Body>
        requires is_held_ && TxReadBody<Body> && ::foundation::core::ReachesNoLoanKey<Body, key_brand>
                  && (!::foundation::core::ReachesNoErasedObject<Body>)
    void with_draft(Owner const& owner, Draft const& draft,
                    Body&& body) const noexcept = delete(CRUCIBLE_ERASED_BODY_REFUSAL);

    // The key of the region of a committed transaction, or a refusal of a
    // token that names a different log or a slot that a later claim reused
    // (the regions, the Identity).
    [[nodiscard]] ::fixy::Result<::fixy::Option<RegionKey>, TxRefusal> region_of(Owner const& /*owner*/,
                                                                                 Committed committed) const noexcept {
        return region_of_(committed);
    }

    // The key of the region of each transaction in the ring, from the newest.
    // A rollback can make each such transaction active again, so the owner
    // keeps each of these regions.  The ring holds at most N transactions, so
    // the list of the capacity N holds each key with no check.  Complexity:
    // O(N) in the ring capacity.
    [[nodiscard]] ::fixy::FixedList<RegionKey, N> region_keys(Owner const& /*owner*/) const noexcept {
        return ::fixy::fill_list<N>([this](Slot back) noexcept -> ::fixy::Option<RegionKey> {
            if (back.raw() >= ring_.size()) return ::fixy::none;
            return regions_.at(ring_.slot_back(back));
        });
    }

    [[nodiscard]] uint32_t size(Owner const&) const {
        // The fill saturates at the capacity, which is far below what the
        // narrower type holds, so the conversion loses nothing.
        return static_cast<uint32_t>(ring_.size());
    }

private:
    // True when the slot holds the transaction of the given slot, if any.
    [[nodiscard]] static constexpr bool is_slot_of_(::fixy::Option<Slot> const& held, Slot slot) noexcept {
        return held.is_some_and([slot](Slot const& kept) noexcept { return kept == slot; });
    }

    // The read of the transaction of a slot, through the const door of the
    // ring, which takes no key.
    template <class Body>
    [[nodiscard]] auto read_slot_(Slot slot, Body&& body) const noexcept {
        return ring_.with_slot(slot, static_cast<Body&&>(body));
    }

    // The write of the transaction of a slot, and the write of a fresh claim,
    // through the value doors of the ring.  Body changes a copy of the
    // transaction of the slot, or a new value-initialized transaction, whose
    // padding bytes are zero.
    template <class Body>
    void write_slot_(Slot slot, Body&& body) noexcept {
        ring_.update(slot, static_cast<Body&&>(body));
    }
    template <class Body>
    void write_fresh_claim_(Body&& body) noexcept {
        Transaction fresh{};
        static_cast<Body&&>(body)(fresh);
        ring_.push_new(std::move(fresh));
    }

    // The place of the claim of the transaction in a slot.
    [[nodiscard]] uint64_t claim_of_(Slot slot) const noexcept {
        return read_slot_(slot, [](Transaction const& tx) noexcept { return tx.claim_order.get(); });
    }

    // True when the transaction in a slot is in the recording state.
    [[nodiscard]] bool is_recording_(Slot slot) const noexcept {
        return read_slot_(slot, [](Transaction const& tx) noexcept { return tx.status == TxStatus::RECORDING; });
    }

    // Ends the process for a draft of a different log.
    void require_own_draft_(Draft const& draft) const noexcept { CRUCIBLE_FATAL_INVARIANT(draft.log_ == identity_); }

    // True when the token names a transaction of this log that no later claim
    // replaced: the Identity of this log and the claim of the transaction in
    // its slot.
    [[nodiscard]] bool names_live_(Committed const& committed) const noexcept {
        return committed.log_ == identity_ && claim_of_(committed.slot_) == committed.claim_;
    }

    // The CommittedTx of the transaction in a slot, or no value.
    [[nodiscard]] ::fixy::Option<Committed> committed_of_(::fixy::Option<Slot> const& held) const noexcept {
        for (Slot const& slot : held)
            return ::fixy::some(Committed{slot, claim_of_(slot), identity_});
        return ::fixy::none;
    }

    // The next place of the count of the events, for the transaction of one
    // event.  The count only grows, so a later event of one transaction gets
    // a larger place.  A slot that a claim recycles starts again at zero.  The
    // door takes the place before it lends the slot, so the body of the slot
    // captures the place by value and reaches no member of the log.
    [[nodiscard]] uint64_t next_stamp_() noexcept {
        events_.bump();
        return events_.get();
    }

    // The body of region_of: the region of the transaction that the token
    // names, or a refusal of a token that names a different log or a slot
    // that a later claim reused.
    [[nodiscard]] ::fixy::Result<::fixy::Option<RegionKey>, TxRefusal> region_of_(Committed committed) const noexcept {
        if (!names_live_(committed)) return ::fixy::err(TxRefusal::stale);
        return regions_.at(committed.slot_);
    }

    // The key of the region of a slot: no key, for a fresh claim, or the key
    // of a commit.  Each takes the place of the old key with no read of it.
    [[nodiscard]] static ::fixy::Option<RegionKey> no_region_() noexcept { return ::fixy::Option<RegionKey>{}; }
    [[nodiscard]] static ::fixy::Option<RegionKey> region_key_(RegionKey region) noexcept {
        return ::fixy::Option<RegionKey>::some(region);
    }

    // Claims a slot for a new transaction of the step, and gives the slot.
    // A full ring claims its oldest slot, but two slots must stay.  A
    // rollback can make a transaction of any age the active one.  If a claim
    // recycles that slot, the live transaction ends.  Then activate finds the
    // new transaction in the active slot.  An activation out of order, or a
    // rollback before an activation, can put the rollback target in any slot.
    // If a claim recycles that slot, a rollback restores an older
    // transaction.
    [[nodiscard]] Slot claim_(::fixy::session::StepId step) noexcept {
        uint64_t const step_id = step.raw();
        ::fixy::Option<Slot> const target = previous_slot_();
        // A pass that finds a kept slot as the oldest claims that slot, which
        // makes it the newest entry.  The claim keeps two slots, and the ring
        // holds at least 4.  After two passes, the oldest slot holds neither.
        for (uint32_t pass = 0; pass < 2 && ring_.full(); ++pass) {
            Slot const oldest = ring_.slot_back(::fixy::index<N - 1>());
            if (!is_slot_of_(active_, oldest) && !is_slot_of_(target, oldest)) break;
            ring_.pass_slot();
        }
        Slot const slot = ring_.next_slot();
        claims_.bump();
        uint64_t const claim = claims_.get();
        // The fresh claim ends the life of the old transaction and starts a
        // new one in the slot.  An assignment would write step_id backward,
        // and its Monotonic refuses an assignment.  The value initialization
        // also sets each padding byte to zero.
        uint64_t const stamp = next_stamp_();
        write_fresh_claim_([step_id, claim, stamp](Transaction& tx) noexcept {
            tx.step_id.advance(step_id);
            tx.claim_order.advance(claim);
            tx.event_order.advance(stamp);
        });
        regions_.build_at(slot, no_region_);
        CRUCIBLE_POST(slot, !is_slot_of_(active_, slot));
        CRUCIBLE_POST(slot, !is_slot_of_(target, slot));
        // The fresh claim and the build of the region above state the slot,
        // so the check is an oracle of the test builds.
        static constexpr ::foundation::core::Site here{};
        ::foundation::core::require_oracle(
            [&] noexcept {
                bool const is_fresh = read_slot_(slot, [step_id, stamp](Transaction const& tx) noexcept {
                    return tx.status == TxStatus::RECORDING && tx.step_id.get() == step_id
                        && tx.event_order.get() == stamp;
                });
                return is_fresh && regions_.at(slot).is_none();
            },
            ::foundation::core::OracleKind::restated_write, here);
        return slot;
    }

    // Writes the commit of the transaction of a draft.  Only a draft reaches
    // this, and a draft names the transaction of its own claim in the
    // recording state.
    void commit_(Committed committed, RegionKey region, ContentHash content_hash, MerkleHash merkle_root) noexcept {
        CRUCIBLE_PRE(::foundation::decide::is_non_zero(merkle_root));
        uint64_t const stamp = next_stamp_();
        write_slot_(committed.slot_, [content_hash, merkle_root, stamp](Transaction& tx) noexcept {
            tx.content_hash = content_hash;
            tx.merkle_root = merkle_root;
            tx.status = TxStatus::COMMITTED;
            tx.event_order.advance(stamp);
        });
        regions_.build_at(committed.slot_, region_key_, region);
        // The writes above state the two hashes and the region.  A dropped
        // assignment leaves the field at the value of the reset slot, which
        // reads as an uncommitted transaction.  The check is an oracle of the
        // test builds.
        static constexpr ::foundation::core::Site here{};
        ::foundation::core::require_oracle(
            [&] noexcept {
                bool const is_written =
                    read_slot_(committed.slot_, [content_hash, merkle_root](Transaction const& tx) noexcept {
                        return tx.content_hash == content_hash && tx.merkle_root == merkle_root;
                    });
                return is_written && regions_.at(committed.slot_).is_some_and([region](RegionKey held) noexcept {
                    return held == region;
                });
            },
            ::foundation::core::OracleKind::restated_write, here);
    }

    // The activation of activate.  The compare of the claim is a run-time
    // check, because a later claim reuses a slot after a count of claims
    // that no type of a CommittedTx can hold.  The compare of the Identity is
    // a run-time check, because a brand names a mint site and not one log.
    [[nodiscard]] ::fixy::Result<::fixy::Option<Committed>, TxRefusal> activate_(Committed committed) noexcept {
        if (!names_live_(committed)) return ::fixy::err(TxRefusal::stale);
        bool const is_committed = read_slot_(
            committed.slot_, [](Transaction const& tx) noexcept { return tx.status == TxStatus::COMMITTED; });
        if (!is_committed) return ::fixy::err(TxRefusal::not_committed);

        ::fixy::Option<Committed> const displaced = committed_of_(active_);
        for (Slot const& previous : active_) {
            displacements_.bump();
            uint64_t const displacement = displacements_.get();
            uint64_t const stamp = next_stamp_();
            write_slot_(previous, [displacement, stamp](Transaction& tx) noexcept {
                tx.status = TxStatus::SUPERSEDED;
                tx.displacement_order.advance(displacement);
                tx.event_order.advance(stamp);
            });
        }
        uint64_t const stamp = next_stamp_();
        write_slot_(committed.slot_, [stamp](Transaction& tx) noexcept {
            tx.status = TxStatus::ACTIVE;
            tx.event_order.advance(stamp);
        });
        active_ = ::fixy::some(committed.slot_);
        // The displaced transaction must end up in the superseded state, since
        // that is what a rollback searches for.  It must also hold the newest
        // place in the order of displacements, because a rollback restores
        // the superseded transaction with the largest place.
        // The write of active_ and the writes of the loop above state the two
        // facts, so the check is an oracle of the test builds.
        uint64_t const displacements = displacements_.get();
        static constexpr ::foundation::core::Site here{};
        ::foundation::core::require_oracle(
            [&] noexcept {
                return is_slot_of_(active_, committed.slot_)
                    && displaced.is_none_or([this, displacements](Committed previous) noexcept {
                           return read_slot_(previous.slot_, [displacements](Transaction const& tx) noexcept {
                               return tx.status == TxStatus::SUPERSEDED && tx.displacement_order.get() == displacements;
                           });
                       });
            },
            ::foundation::core::OracleKind::restated_write, here);
        return displaced;
    }

    // The rollback of rollback.
    [[nodiscard]] bool rollback_() noexcept {
        ::fixy::Option<Slot> const target = previous_slot_();
        if (target.is_none()) return false;
        for (Slot const& current : active_) {
            uint64_t const stamp = next_stamp_();
            write_slot_(current, [stamp](Transaction& tx) noexcept {
                tx.status = TxStatus::ROLLED_BACK;
                tx.event_order.advance(stamp);
            });
        }
        for (Slot const& restored : target) {
            uint64_t const stamp = next_stamp_();
            write_slot_(restored, [stamp](Transaction& tx) noexcept {
                tx.status = TxStatus::ACTIVE;
                tx.event_order.advance(stamp);
            });
        }
        active_ = target;
        return true;
    }

    // Target: the slot of the superseded transaction with the newest
    // displacement, or no value when no transaction in the ring is
    // superseded.  A caller can activate an older transaction after a newer
    // one, so the order of the claims does not give the target.  The scan is
    // O(N) in the ring capacity.
    [[nodiscard]] ::fixy::Option<Slot> previous_slot_() const noexcept {
        ::fixy::Option<Slot> target{};
        uint64_t target_order = 0;
        for (Slot const back : ::fixy::IndexRange<N>{}) {
            if (back.raw() >= ring_.size()) break;
            Slot const slot = ring_.slot_back(back);
            uint64_t const order = read_slot_(slot, [](Transaction const& entry) noexcept {
                return entry.status == TxStatus::SUPERSEDED ? entry.displacement_order.get() : uint64_t{0};
            });
            // A superseded transaction holds a place above zero, and each
            // displacement takes a new place, so no two superseded
            // transactions share a place, and the scan order cannot change
            // the result.
            if (order <= target_order) continue;
            target = ::fixy::some(slot);
            target_order = order;
            // No place is larger than the count of displacements.  When no
            // rollback undid the last displacement, the scan stops at its
            // transaction.
            if (order == displacements_.get()) break;
        }
        return target;
    }

    // The body of with_tx: the CommittedTx names the transaction of the slot
    // of this log, or it names a different log, or a later claim reused the
    // slot.
    template <class Body>
    [[nodiscard]] ::fixy::Result<std::invoke_result_t<Body&&, Transaction const&>, TxRefusal>
    with_tx_(Committed committed, Body&& body) const noexcept {
        if (!names_live_(committed)) return ::fixy::err(TxRefusal::stale);
        return read_slot_(committed.slot_, static_cast<Body&&>(body));
    }

    Ring ring_{};
    // The key of the region of the transaction of each slot (the regions).
    ::fixy::FixedArray<::fixy::Option<RegionKey>, N> regions_{};
    // The slot of the active transaction, or no value.  A claim never recycles
    // it.  The empty Option is the niche of the Index, so the slot takes the
    // bytes of one Index.
    ::fixy::Option<Slot> active_{};
    // The count of the claims.  Each claim advances it and gives the new value
    // to the transaction of the claim as its place.
    ::fixy::Monotonic<uint64_t> claims_ = ::fixy::mint_monotonic<uint64_t>(0);
    // The count of displacements.  Each activation that displaces a
    // transaction advances it and gives the new value to the displaced
    // transaction as its place.
    ::fixy::Monotonic<uint64_t> displacements_ = ::fixy::mint_monotonic<uint64_t>(0);
    // The count of the events of the log.  Each stamp advances it and gives
    // the new value to the transaction of the event.
    ::fixy::Monotonic<uint64_t> events_ = ::fixy::mint_monotonic<uint64_t>(0);
    // The Identity of this log, which each constructor mints.  Each token and
    // each draft of the log carries it.  Its value depends on the order of the
    // mints of the process, so the log only compares it, and no stamp, no
    // order and no hash reads it.
    ::foundation::core::Identity identity_ = ::foundation::core::mint_identity();
    // The one key of a held log (the holder key), and nothing for a log of
    // Unkeyed.  It is empty, so it takes no byte.
    [[no_unique_address]] std::conditional_t<is_held_, ::foundation::core::HolderKey<TransactionLog>,
                                             ::foundation::core::Unit> key_{};
};

// The maker of a held TransactionLog of N slots, for the mint of a holder of
// its own key of foundation/core/KeyedMint.h (the holder):
//   auto log = ::fixy::mint_keyed(transaction_log_owner<16, Owner>);
// The log does not move, so it comes back as a prvalue, the object that the
// mint initializes.
template <uint32_t N, OwnerProof Owner, TxRegionKey RegionKey>
struct TransactionLogOwner final {
    template <::foundation::core::IsKeyBrand Brand>
    [[nodiscard]] TransactionLog<N, Owner, RegionKey, Brand>
    operator()(::foundation::core::MintedBrand<Brand> /*proof*/) const noexcept {
        return TransactionLog<N, Owner, RegionKey, Brand>{};
    }
};

template <uint32_t N, OwnerProof Owner, TxRegionKey RegionKey>
inline constexpr TransactionLogOwner<N, Owner, RegionKey> transaction_log_owner{};

}  // namespace crucible

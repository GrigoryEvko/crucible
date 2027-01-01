#pragma once

// The slots of the table of the handles of the Vigils, and the lookup of one op.
//
// Each recording kernel gets the recorder of its thread from the table
// (with_recorder), so this header holds the classes and that door, and it
// includes no part of a Vigil other than its recorder
// (crucible/VigilRecorder.h).  vigil_handles.h states the protocol of a slot, and
// it holds the body of each cold door: the create, the lend, the release and the
// end of a Vigil.  A unit that calls a cold door includes vigil_handles.h.

#include "vessel_api.h"

#include <crucible/VigilRecorder.h>
#include <fixy/Core.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/Transfer.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/ThreadClaim.h>
#include <foundation/reflect/TypeComponents.h>

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace crucible::vessel {

// The word of a handle of a Vigil.
using VigilHandle = ::fixy::Id<struct VigilHandleTag, std::uint64_t>;

// The refusal of a door of the table, as the C entries give it
// (CRUCIBLE_HANDLE_* of vessel_api.h).
enum class HandleRefusal : std::uint8_t {
    // No live Vigil has the handle: it ended, it never lived, or it is forged.
    stale,
    // Another thread holds the Vigil, or holds the producer role of another
    // live Vigil.
    wrong_thread,
    // An op of the Vigil runs on this thread, so the Vigil cannot end or let
    // its thread go.
    busy,
    // Each slot of the table holds a live Vigil or retired.
    full,
};

// The most live Vigils of the process, and the bits of a word below.
inline constexpr std::size_t kVigilSlots = CRUCIBLE_VIGIL_SLOTS;
inline constexpr std::uint64_t kSlotIndexMask = kVigilSlots - 1U;
inline constexpr std::uint32_t kGenerationShift = 32;

using VigilSlotIndex = ::fixy::Index<kVigilSlots>;

// The generation of a slot of the table, and of a Vigil in it: the rule of
// foundation/core/Generation.h with a word of 32 bits.
using VigilSlotGeneration = ::fixy::SlotGeneration<std::uint32_t>;
using FreeVigilGeneration = ::fixy::FreeGeneration<std::uint32_t>;
using LiveVigilGeneration = ::fixy::LiveGeneration<std::uint32_t>;

// True for a type that names a part of a Vigil: the Vigil or its recorder, a reference
// or an address of one at each depth, and a class with such a type argument, such as an
// Option of a Ref.  The walk reads only type arguments and no member, so it reads each
// class of PyTorch.  Thus it does not see a plain class with a member that borrows the
// Vigil.  Linear in the type arguments.
[[nodiscard]] consteval bool names_vigil(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    std::meta::info const bare = refl::bare_type(type);
    if (std::meta::is_pointer_type(bare)) return names_vigil(std::meta::remove_pointer(bare));
    if (bare == ^^Vigil || bare == ^^VigilRecorder) return true;
    if (!std::meta::has_template_arguments(bare)) return false;
    for (refl::TypeNode const& argument : refl::argument_components_of(refl::TypeNode{bare, true})) {
        if (!argument.is_value_argument && names_vigil(argument.type)) return true;
    }
    return false;
}

// A body that the table lends a Vigil to (the lend of a Vigil in vigil_handles.h).  It is
// noexcept, it gives a value that holds no borrow of the Vigil, and it stores none outside
// of the call.  The Vigil itself can keep a borrow, such as the one of its host facts, so the
// gate does not see a body that stores a borrow of its own locals in the Vigil.
template <class Body>
concept TakesVigil = ::foundation::core::BoxWordCallable<Body&, Vigil> && ::foundation::core::FrameGates<Body>
                  && (!std::is_void_v<::foundation::linear::lent_result_t<Body&, Vigil&>>);

// A body of foreign code that the table lends a Vigil to: it writes addresses into the
// records of a C caller, or it holds tensors of PyTorch.  The frame gates of TakesVigil cannot
// tell such a capture from a place for a borrow.  So this concept asks for the result of
// TakesVigil alone, and it does not see a store of a borrow through a capture.
template <class Body>
concept TakesForeignVigil = ::foundation::core::BoxWordCallable<Body&, Vigil>
                         && (!std::is_void_v<::foundation::linear::lent_result_t<Body&, Vigil&>>);

// A body that gives the answer of a door for a refusal of the table, in the type of the other
// body.
template <class Refused, class Body>
concept AnswersRefusal = ::foundation::linear::LentNothrowCallTo<::foundation::linear::lent_result_t<Body&, Vigil&>,
                                                                 Refused&, HandleRefusal>;

// The two bodies of the record of one op: one takes the recorder, and the other one runs
// when the thread records nothing.  Each can run an operator of PyTorch and raise its error.
// They give one type, which names no part of a Vigil.  The type can be a class of PyTorch,
// so the concept reads no member of it (names_vigil).
template <class Body, class Otherwise>
concept TakesRecorder = std::is_invocable_v<Body&&, VigilRecorder&> && std::is_invocable_v<Otherwise&&>
                     && std::same_as<std::invoke_result_t<Body&&, VigilRecorder&>, std::invoke_result_t<Otherwise&&>>
                     && (!names_vigil(^^std::invoke_result_t<Body&&, VigilRecorder&>));

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
class VigilHandleTable;

// One slot of the table (the slot of vigil_handles.h).  Each field is an atomic
// word, so two threads can use one slot, and the protocol of the slot orders the
// writes.  A slot has a cache line of its own, so an op of one Vigil shares no
// line with the ops of another thread.
class alignas(64) VigilSlot {
public:
    // The proof that the calling thread holds the slot, for the time of one
    // call: the handle of the live Vigil, or of the Vigil that a reserved slot
    // takes.  Only a claim door of the slot makes one, and it belongs to the
    // thread of the claim.  A proof that a call drops leaves the slot held:
    // the holder keeps the slot until release or withdraw.
    class[[= ::foundation::transfer::thread_bound{}]] Held {
    public:
        Held(Held&&) noexcept = default;
        Held(const Held&) = delete("a proof of a slot names one claim of one thread");
        Held& operator=(const Held&) = delete("a proof of a slot names one claim of one thread");
        Held& operator=(Held&&) = delete("a proof of a slot names one claim of one thread");
        ~Held() = default;

        [[nodiscard]] constexpr VigilHandle handle() const noexcept { return handle_; }

    private:
        constexpr explicit Held(VigilHandle handle) noexcept : handle_{handle} {}

        VigilHandle handle_;

        friend class VigilSlot;
    };

    // The owner of a Vigil on its way into a slot or out of one: the bits of
    // the cell of a BoxWord of the slot, which hold no borrow.  A move leaves
    // 0 in the source, and only claim_box ends an owner that holds a Vigil.
    class Owner {
    public:
        Owner(Owner&& other) noexcept : bits_{::fixy::exchange(other.bits_, std::uint64_t{0})} {}
        Owner(const Owner&) = delete("an owner names one Vigil");
        Owner& operator=(const Owner&) = delete("an owner names one Vigil");
        Owner& operator=(Owner&&) = delete("an owner names one Vigil");
        ~Owner() { CRUCIBLE_FATAL_INVARIANT(bits_ == 0U); }

    private:
        constexpr explicit Owner(std::uint64_t bits) noexcept : bits_{bits} {}

        std::uint64_t bits_;

        friend class VigilSlot;
    };

    constexpr VigilSlot() noexcept = default;
    VigilSlot(const VigilSlot&) = delete("a slot holds one Vigil at one place");
    VigilSlot& operator=(const VigilSlot&) = delete("a slot holds one Vigil at one place");
    VigilSlot(VigilSlot&&) = delete("a slot holds one Vigil at one place");
    VigilSlot& operator=(VigilSlot&&) = delete("a slot holds one Vigil at one place");
    ~VigilSlot() = default;

    // The owner of a new Vigil, for publish.  The Box gives its object to a
    // BoxWord of the slot, the word goes into its cell, and the owner keeps
    // the bits of the cell.
    [[nodiscard]] static Owner owner_of(::fixy::Box<Vigil>&& vigil) noexcept;

    // The Box of the Vigil of an owner, whose end ends the Vigil.  The owner
    // came from owner_of or from withdraw, so its bits are the bits of the
    // cell of a BoxWord of the slot, and no other owner holds them (the end
    // of a Vigil in vigil_handles.h).
    [[nodiscard]] static ::fixy::Box<Vigil> claim(Owner&& owner) noexcept;

    // The claim door of a live handle.  The proof for the calling thread when
    // the slot holds the Vigil of the handle and the thread holds the slot or
    // claims it, and claims the producer role of the Vigil.  stale when the
    // slot holds no Vigil of the handle, and wrong_thread when another thread
    // holds the slot or the producer role.  A refused claim leaves the slot as
    // it was.  The fast path is two loads and three compares.
    [[nodiscard]] ::fixy::Result<Held, HandleRefusal> try_hold(VigilHandle handle) noexcept;

    // The claim door of a free slot, for a create.  The proof for the calling
    // thread with the handle of the next Vigil of the slot, or no value when
    // the slot holds a Vigil, another thread holds it, or it retired.  The
    // handle has the start of the free generation of the slot.  The slot can
    // be retired, so the check door of the generation reads it, and a retired
    // slot stays as it is.
    [[nodiscard]] ::fixy::Option<Held> try_reserve(VigilSlotIndex index) noexcept;

    // Gives the Vigil of the owner to the slot that the calling thread
    // reserved, claims its producer role, and gives its handle.  The thread
    // keeps the slot.  wrong_thread when another thread holds the producer
    // role of another live Vigil: the slot is then free, and the Vigil ends.
    [[nodiscard]] ::fixy::Result<VigilHandle, HandleRefusal> publish(Held&& reserved, Owner&& owner) noexcept;

    // Takes the owner of the Vigil out of the slot of the calling thread,
    // ends the generation of the slot and frees it (the end of a Vigil in
    // vigil_handles.h).  The caller turns the owner into the Box that ends the
    // Vigil.  After the end of the largest live generation the slot holds the
    // retired generation, and no create takes it again.
    [[nodiscard]] Owner withdraw(Held&& held) noexcept;

    // Frees the slot of the calling thread.  The Vigil stays in the slot, and
    // the next claim of a thread takes it.
    void release(Held&& held) noexcept;

    // True when the slot holds no Vigil and did not retire, so a create can
    // take it.  The answer can be old when the call returns.  A retired slot
    // stays retired, so that part of the answer does not change again.
    [[nodiscard]] bool is_free() const noexcept;

private:
    template <std::size_t SlotCount>
        requires(SlotCount > 0 && SlotCount <= kVigilSlots)
    friend class VigilHandleTable;

    // The Vigil of the slot of the proof.  Nothing ties the Ref to the slot, so
    // only the table reads it, for one call of a body (the lend of a Vigil in
    // vigil_handles.h).
    [[nodiscard]] ::fixy::Ref<Vigil> vigil_of_(Held const& held) const noexcept;

    // The recorder of the Vigil of the handle when the calling thread holds the
    // slot, or no value.  It claims nothing: the cold path of a caller claims
    // through try_hold.  Two loads and three compares, as in try_hold.  Nothing
    // ties the Ref to the slot, as the one of vigil_of_.
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Option<::fixy::Ref<VigilRecorder>>
    held_recorder_(VigilHandle handle) const noexcept {
        if (handle.raw() == 0U || live_.load_acquire() != handle.raw() || !holder_.is_held_by_caller())
            return ::fixy::none;
        // publish stored the address before it stored the handle into live, and
        // only withdraw on this thread takes it back.  So the bits are the
        // address of the recorder of a live Vigil here.
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[holder-borrows-recorder]: the C caller owns the Vigil, so a static slot keeps the address of its recorder as bits")
        VigilRecorder& recorder = *std::bit_cast<VigilRecorder*>(recorder_.load_acquire());
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        return ::fixy::Option<::fixy::Ref<VigilRecorder>>::some(::fixy::erase_brand(::fixy::to(recorder)));
    }

    // Gives the slot the free generation first, for a table that no thread
    // uses yet (the constructor of VigilHandleTable).
    void start_at_(FreeVigilGeneration first) noexcept { generation_.store_release(first.raw()); }

    // The generation of the slot.  The cell holds the word of a generation
    // that a door of this slot stored, so the read is a read of own data.
    [[nodiscard]] VigilSlotGeneration generation_of_cell_() const noexcept;

    // The Vigil of the owner of the slot.  The caller read the word of the
    // handle in live and holds the slot, or published the owner itself, so the
    // owner holds the Vigil, and no other thread ends it (the threads of
    // vigil_handles.h).
    [[nodiscard]] ::fixy::Ref<Vigil> vigil_() const noexcept;

    // The word of the live Vigil, or 0.
    ::fixy::Atomic<std::uint64_t> live_{std::uint64_t{0}};
    // The thread that holds the slot.
    ::foundation::effects::ThreadClaimCell holder_{};
    // The word of the generation of the slot: the free generation that the
    // next Vigil starts from, also while that Vigil lives, or the retired
    // generation.  A slot that no Vigil took has the free generation of no
    // value.  Only the holder of the slot writes it.
    ::fixy::Atomic<std::uint32_t> generation_{FreeVigilGeneration{}.raw()};
    // The four bytes after the generation, named so that a slot holds no
    // padding byte: the table holds 64 slots (PaddedListFits of
    // foundation/core/Scalar.h).  The member is const, so each part of the
    // slot stays Synchronized or const (foundation/Transfer.h).
    const unsigned int pad_after_generation_ = 0;
    // The bits of the cell of the BoxWord of the Vigil of the slot, or 0.
    ::fixy::Atomic<std::uint64_t> owner_{std::uint64_t{0}};
    // The address of the recorder of that Vigil as bits, or 0 (held_recorder_).
    // The word keeps no type, for the reason of the owner (vigil_handles.h).
    ::fixy::Atomic<std::uint64_t> recorder_{std::uint64_t{0}};
    // The rest of the cache line, named and const for the same two reasons.
    const ::fixy::FixedArray<std::uint64_t, 3> pad_after_recorder_{};
};

// The proof that the calling thread holds the Vigil of a handle.
using HeldVigil = VigilSlot::Held;

// The count of the foreign ops of the Vigil of one slot (VigilHandleTable::foreign_ops).  Each foreign
// thread writes it, so it has a line of its own, and the thread that records reads no line that another
// one writes.
//
// A foreign thread can read a handle before the end of its Vigil and count after the next Vigil took the
// slot.  So the word holds the generation of its Vigil too, in the bits of the handle.  The generations of
// a slot only grow: a newer one starts a count, and an older one changes nothing.
class alignas(64) ForeignOpCount final {
public:
    // Counts one op of a foreign thread for the Vigil of the handle.  Complexity: one exchange of the word,
    // and one more for each thread that counts at the same time.
    void add(VigilHandle handle) noexcept {
        const std::uint64_t own = handle.raw() & kGenerationBits;
        while (true) {
            const std::uint64_t seen = word_.load_acquire();
            const std::uint64_t counted = seen & kGenerationBits;
            if (counted > own || seen == (own | kMostOps)) return;
            const std::uint64_t next = counted == own ? seen + 1 : own + 1;
            if (word_.cas_weak_acq_rel(seen, next).is_ok()) return;
        }
    }

    // The ops of the Vigil of the handle, at most 2^32 - 1.  Zero for a handle of another Vigil.
    [[nodiscard]] std::uint64_t count_of(VigilHandle handle) const noexcept {
        const std::uint64_t seen = word_.load_acquire();
        return (seen & kGenerationBits) == (handle.raw() & kGenerationBits) ? seen & kMostOps : 0;
    }

private:
    static constexpr std::uint64_t kMostOps = (std::uint64_t{1} << kGenerationShift) - 1;
    static constexpr std::uint64_t kGenerationBits = ~kMostOps;

    ::fixy::Atomic<std::uint64_t> word_{std::uint64_t{0}};
    // The rest of the line, named and const as in the slot.
    const ::fixy::FixedArray<std::uint64_t, 7> pad_{};
};

// The table of SlotCount slots.  The process holds one table of kVigilSlots
// slots (vigil_handles below), and a test makes a small one.
template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
class VigilHandleTable {
public:
    using SlotIndex = ::fixy::Index<SlotCount>;

    constexpr VigilHandleTable() noexcept = default;

    // The table whose slots start at the free generation first, for a test
    // of the last generations of a slot.  The table of the process starts at
    // the generation of no value (the default constructor).  Linear in the
    // slots.
    explicit VigilHandleTable(FreeVigilGeneration first) noexcept;

    VigilHandleTable(const VigilHandleTable&) = delete("the handles name the slots of one table");
    VigilHandleTable& operator=(const VigilHandleTable&) = delete("the handles name the slots of one table");
    VigilHandleTable(VigilHandleTable&&) = delete("the handles name the slots of one table");
    VigilHandleTable& operator=(VigilHandleTable&&) = delete("the handles name the slots of one table");
    ~VigilHandleTable() = default;

    // True when a slot is free: it holds no Vigil and did not retire.  The
    // answer can be old when the call returns, so a create asks it only to
    // skip the start of a Vigil that admit would end.  Linear in the slots.
    [[nodiscard]] bool has_free_slot() const noexcept;

    // Puts the Vigil into the first free slot, claims the slot and the
    // producer role of the Vigil for the calling thread, and gives its handle.
    // full when each slot holds a Vigil or retired, and wrong_thread when another thread
    // holds the producer role of another live Vigil.  The Vigil then ends
    // here.  Linear in the slots.
    [[nodiscard]] ::fixy::Result<VigilHandle, HandleRefusal> admit(::fixy::Box<Vigil>&& vigil) noexcept;

    // Lends the Vigil of the handle to body for one call, and gives its result (the
    // lend of a Vigil in vigil_handles.h).  The calling thread holds the slot, or
    // the call claims it, and it keeps the slot after the call (VigilSlot::try_hold).
    // Else body does not run, and the door gives the result of refused: refused gets
    // stale for a handle that names no live Vigil, and wrong_thread when another
    // thread holds the Vigil.
    template <class Body, class Refused>
        requires TakesVigil<Body> && AnswersRefusal<Refused, Body>
    [[nodiscard]] auto with_held_vigil(VigilHandle handle, Body&& body, Refused&& refused) noexcept
        -> ::foundation::linear::lent_result_t<Body&, Vigil&>;

    // The same door for a body of foreign code (TakesForeignVigil).  The result holds no
    // borrow of the Vigil here too.  The one fact that the door does not check is a store
    // of a borrow through a capture of the body, so each body that passes the gates of
    // with_held_vigil goes there.
    template <class Body, class Refused>
        requires TakesForeignVigil<Body> && AnswersRefusal<Refused, Body>
    [[nodiscard]] auto with_foreign_held_vigil(VigilHandle handle, Body&& body, Refused&& refused) noexcept
        -> ::foundation::linear::lent_result_t<Body&, Vigil&>;

    // Ends the hold of the calling thread on the Vigil of the handle, and gives
    // the Box of the Vigil, whose end ends the Vigil.  busy while an op of the
    // Vigil runs on this thread, and the slot then stays as it was.  The refusals
    // of with_held_vigil too.
    [[nodiscard]] ::fixy::Result<::fixy::Box<Vigil>, HandleRefusal> withdraw(VigilHandle handle) noexcept;

    // Frees the slot of the handle, and gives up the producer role of its
    // Vigil, so the next call on any thread claims the two.  busy while an op
    // of the Vigil runs on this thread, and the slot then stays as it was.  The
    // refusals of with_held_vigil too.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, HandleRefusal> release(VigilHandle handle) noexcept;

    // Lends the recorder of the Vigil of the handle to body, or calls otherwise:
    // the handle names no live Vigil, or another thread holds it.  The first call on
    // a free slot claims it.  with_recorder below is this door for the table of the
    // process.
    template <class Body, class Otherwise>
        requires TakesRecorder<Body, Otherwise>
    decltype(auto) with_recorder(VigilHandle handle, Body&& body, Otherwise&& otherwise);

    // True when the calling thread holds the slot of the handle, so the record of an
    // op gets the recorder with no claim.
    [[nodiscard]] bool has_held_recorder(VigilHandle handle) const noexcept { return held_recorder_(handle).is_some(); }

    // The ops that with_recorder gave to no recording, because a thread other than the
    // holder of the live Vigil of the handle ran them.  The recording does not hold these ops,
    // so its trace is short by them.  0 for a handle that names no slot.
    [[nodiscard]] std::uint64_t foreign_ops(VigilHandle handle) const noexcept {
        return SlotIndex::check(handle.raw() & kSlotIndexMask)
            .match([this, handle](SlotIndex at) noexcept { return foreign_ops_.at(at).count_of(handle); },
                   [] noexcept { return std::uint64_t{0}; });
    }

private:
    friend class RecorderDoor;

    // The claim door of the slot of the handle (VigilSlot::try_hold).  stale for a
    // handle that names no slot of the table.
    [[nodiscard]] ::fixy::Result<HeldVigil, HandleRefusal> hold_(VigilHandle handle) noexcept;

    // The body of with_held_vigil and of with_foreign_held_vigil, which ask for the gates.
    template <class Body, class Refused>
    [[nodiscard]] auto lend_(VigilHandle handle, Body& body, Refused& refused) noexcept
        -> ::foundation::linear::lent_result_t<Body&, Vigil&>;

    // The Vigil of the proof, for one call of a body (VigilSlot::vigil_of_).
    [[nodiscard]] ::fixy::Ref<Vigil> vigil_of_(HeldVigil const& held) const noexcept;

    // The recorder of the Vigil of the handle when the calling thread holds the
    // slot of the handle, or no value.  It claims nothing (VigilSlot::held_recorder_).
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Option<::fixy::Ref<VigilRecorder>>
    held_recorder_(VigilHandle handle) const noexcept {
        // The result holds a Ref, so the match reads a named Option.
        const ::fixy::Option<SlotIndex> slot = SlotIndex::check(handle.raw() & kSlotIndexMask);
        return slot.match([this, handle](SlotIndex at) noexcept { return slots_.at(at).held_recorder_(handle); },
                          [] noexcept { return ::fixy::Option<::fixy::Ref<VigilRecorder>>{::fixy::none}; });
    }

    // The recorder of the Vigil of the handle for the record of one op, by the claim of a
    // free slot, or no value: the handle names no live Vigil, or another thread holds it.
    // No value never ends the process, so the op then runs eagerly and the Vigil records
    // nothing.
    CRUCIBLE_COLD ::fixy::Option<::fixy::Ref<VigilRecorder>> claim_recorder_(VigilHandle handle) noexcept;

    // Gives the first reservation of a free slot to body by move, with the
    // index of its slot, and gives the result of body.  No value when each
    // slot holds a Vigil, another thread holds it, or it retired.  The walk
    // stops at the first reservation, so body runs at most one time.  Linear
    // in the slots.
    template <class Body>
    [[nodiscard]] ::fixy::Option<::fixy::Result<VigilHandle, HandleRefusal>> first_reserved_(Body const& body) noexcept;

    // The index of the slot of a proof.  Each caller gives a proof that a door
    // of this table made (hold_ or first_reserved_), so its index is
    // below SlotCount.  The table of the process has kVigilSlots slots, so
    // there the mask proves the index too, and the optimizer removes the
    // check.
    [[nodiscard]] static constexpr SlotIndex slot_of_(HeldVigil const& held) noexcept;

    ::fixy::FixedArray<VigilSlot, SlotCount> slots_{};
    ::fixy::FixedArray<ForeignOpCount, SlotCount> foreign_ops_{};
};

// The table of the process (the table of the process in vigil_handles.h).
CRUCIBLE_PROCESS_WIDE inline constinit VigilHandleTable<kVigilSlots> vigil_handles{};

// The thread of an op, as with_recorder takes it: whether PyTorch records on it, and the
// handle of its Vigil.  The handle of a thread that records nothing says nothing.  An
// Option of a handle has no value in one word of the handle, so each op would test for it.
enum class ThreadRecording : std::uint8_t {
    off,
    on,
};
struct ThreadOfOp final {
    ThreadRecording recording = ThreadRecording::off;
    VigilHandle handle{0};
};

template <class Body, class Otherwise>
    requires TakesRecorder<Body, Otherwise>
decltype(auto) with_recorder(ThreadOfOp thread, Body&& body, Otherwise&& otherwise);

// The lookup of the recorder of one op in the table of the process.  Its members
// are private, and its one friend is with_recorder, so the Ref that they give does
// not leave that call.  No object of the class exists.
class RecorderDoor final : ::foundation::NoObject<RecorderDoor> {
    // The recorder for the record of one op, or no value: a thread that records nothing, a
    // handle that names no live Vigil, and a Vigil that another thread holds.
    [[nodiscard]] CRUCIBLE_INLINE static ::fixy::Option<::fixy::Ref<VigilRecorder>> find_(ThreadOfOp thread) noexcept {
        if (thread.recording == ThreadRecording::off) [[likely]]
            return ::fixy::none;
        ::fixy::Option<::fixy::Ref<VigilRecorder>> held = vigil_handles.held_recorder_(thread.handle);
        if (held.is_some()) [[likely]]
            return held;
        return claim_(thread.handle);
    }

    // The cold path, which claims a free slot.  crucible_fallback.cpp holds the body, so
    // a kernel compiles no claim.
    [[nodiscard, gnu::visibility("hidden")]] CRUCIBLE_COLD static ::fixy::Option<::fixy::Ref<VigilRecorder>>
    claim_(VigilHandle handle) noexcept;

    template <class Body, class Otherwise>
        requires TakesRecorder<Body, Otherwise>
    friend decltype(auto) with_recorder(ThreadOfOp thread, Body&& body, Otherwise&& otherwise);
};

// Lends the recorder of the Vigil of the thread to body for the record of one op, or
// calls otherwise when no Vigil records the op: the thread records nothing, its handle
// names no live Vigil, or another thread holds that Vigil.  The first op on a free slot
// claims it.  Gives the result of the one that ran, which names no part of a Vigil.
//
// A kernel gives its arguments of PyTorch to body by reference, and no gate of the
// base can read a class of CPython.  So the door does not see a body that stores the
// address of the recorder in an object outside of the call.  It does not see a body that
// gives back a plain class with a member that borrows the recorder or its Vigil.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[op-result-pytorch]: the record of an op gives the result of an operator of PyTorch")
template <class Body, class Otherwise>
    requires TakesRecorder<Body, Otherwise>
CRUCIBLE_INLINE decltype(auto) with_recorder(ThreadOfOp thread, Body&& body, Otherwise&& otherwise) {
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    // One return for each of the two bodies: a conditional in one return costs each op a second test.
    CRUCIBLE_LET_ELSE(recorder, RecorderDoor::find_(thread), static_cast<Otherwise&&>(otherwise)());
    return static_cast<Body&&>(body)(*recorder);
}

}  // namespace crucible::vessel

#pragma once

// The runtime watch over live session endpoints.
//
// A handle under a checking policy is linear while it lives, but two
// failures stay outside the type system:
//
//   - A handle that is never destroyed leaks its protocol.  Heap storage
//     that is never freed, a released owner, a coroutine frame that is
//     never destroyed and a static object skipped by quick_exit all hold
//     a live endpoint that no destructor reaches.
//   - Endpoints that escape through shared memory can form a cycle of
//     waits across sessions.  The forest condition of LinearActris
//     (Jacobs, Hinrichsen and Krebbers, POPL 2024) then does not hold,
//     and the threads deadlock.
//
// The watch reports the first at exit and at each fatal signal.  It
// prevents the second: a wait that could close a cycle is refused before
// the thread waits, by a priority order on sessions.  A cycle detector
// stays as a second line.
//
// ── The endpoint table ──────────────────────────────────────────────
//
// Each session that a mint starts under a checking policy claims one
// record.  The record holds the protocol at the start, the site of the
// mint, the peer endpoint when the mint made a channel, and the thread
// that holds the handle now.  The session releases the record when it
// reaches End, detaches, or cancels.  A handle carries the key of its
// record in the padding of its policy and in the tail bytes of its site,
// so a handle keeps its size.
//
// ── The hooks ───────────────────────────────────────────────────────
//
// The reports at exit and at a fatal signal run in hooks of the process,
// and mint_watch_hooks installs them.  The mint takes a context that owns
// Effect::Init, because each hook changes the process for the rest of its
// life (rule R20 of misc/01_10_2026_quarantine.md).  A program calls it one
// time, from its main.  A claim installs no hook, so a program that mints no
// hooks gets no report at exit or at a fatal signal.  src/fixy/session/
// Watch.cpp holds the cold code of the hooks and of the reports, and it
// installs the hooks through the doors of fixy/os.
//
// ── The report at exit ──────────────────────────────────────────────
//
// std::exit and std::quick_exit run a hook that walks the table.  A live
// record is a protocol that nothing will finish, so the hook prints each
// one and aborts.
//
// std::abort and the fatal signals SIGSEGV, SIGBUS, SIGILL and SIGFPE run
// no exit hook, so the hooks also install a handler for each of them
// through the signal door of fixy/os/Signal.h.  The handler writes the live
// records through the sink write of the Report family, which is safe in a
// signal handler.  Then the door gives the signal to the action that was
// installed before.  The handler runs on the alternate signal stack of the
// thread, so it runs also after a stack overflow on the thread that
// installs the hooks and on each thread that the thread door starts.
// std::_Exit and SIGKILL run no code at all, so the watch sees nothing
// there.  A child of a fork forgets each record of its parent.
//
// ── Every wait goes through the watch ───────────────────────────────
//
// A transport of fixy/session/Transport.h never waits in secret.  A read
// either polls, and returns no value while no message is there, or it
// takes a wait_scope that the handle opened before the call.  A write
// either tries, and returns false while it cannot take the value, or it
// takes a wait_scope.  So each wait of a thread on an endpoint opens a
// wait_scope first, and the scope publishes the endpoint that the thread
// waits on.
//
// ── The priority order ──────────────────────────────────────────────
//
// Each session has a priority, which its Resource states as a static
// member session_priority, and which is 0 when the Resource states none.
// The two ends of a channel have one priority.  When a thread opens a
// wait on an endpoint of priority p, every other live endpoint that the
// thread holds must have a priority below p, and the thread must not
// hold the peer of the endpoint it waits on.  A wait that breaks the
// order is refused before the thread waits.
//
// This is the lock order of Kobayashi's deadlock-free processes, which
// Dardha and Gay (Prioritised GV, 2022) and van den Heuvel and Pérez
// (APCP, LMCS 2024) give to sessions.  In a cycle of waits, each thread
// waits on an endpoint and holds the peer of the endpoint that the thread
// before it waits on.  The order would need each priority on the cycle to
// be above the one before it, which no cycle allows.  Priority 0 is the
// lowest, so a thread that waits at priority 0 holds no other endpoint:
// the forest condition of LinearActris, checked when the thread waits.
//
// The check runs when a thread starts to wait, and not at each step.  A
// step that finds its message there, or room for its value, does not
// wait, and a thread that does not wait is on no cycle of waits.  So a
// program that breaks the order is refused on the run where it waits,
// and one thread can drive the two ends of a test channel in an order
// that never waits.
//
// One priority for each session cannot order a thread that waits on
// session A while it holds B, and later waits on B while it holds A.  The
// priorities of Dardha and Gay are on each action and grow along the
// protocol, so they can.  This watch keeps one number for each session,
// and such a thread is refused at its second wait.
//
// ── The deadlock detector ───────────────────────────────────────────
//
// A polling wait also follows the wait-for chain: the peer of the
// endpoint, the thread that holds the peer, the endpoint that thread
// waits on, and so on.  A chain that comes back to the waiting thread is
// a cycle.  When the same cycle, with the same wait of each thread,
// holds at two traces confirm_after_trace_points apart, the scope prints
// the cycle and aborts.  A step that does not wait never touches the watch.
//
// The watch reads no clock.  The pauses and the sleeps of a wait decide when it
// traces (the polls of wait_scope).  A sleep whose time passed counts as the pauses
// that it stands for, and a sleep that a wake or a signal ended early counts as none.
// So the count of a doze never runs ahead of the time, and a verdict of the watch
// needs the same cycle at two points of that count.
//
// ── The holder of an endpoint ───────────────────────────────────────
//
// The holder is the thread that last stepped or moved the handle.  A
// channel mint claims the records of its two ends on the thread that
// forks, and names no holder: each end's thread becomes the holder when
// it opens its end.
//
// Limits, stated rather than implied:
//
//   - A handle that reaches a thread without a move or a step on that
//     thread, inside a lambda capture or through a pointer, counts for
//     the thread that moved or stepped it last, until the new thread
//     steps it.  A wait of the new thread in that window is not checked
//     against that endpoint.  No C++ event marks the first moment that a
//     thread can reach an object, so no check can run there.
//   - The table has a fixed capacity.  A session minted when it is full
//     is not tracked.  The mint of a test channel and the rewind of a
//     channel give a refusal with the two Resources then (UntrackedChannel
//     of fixy/session/Handle.h), because a rewind reads the records of the
//     two ends of a channel.  Each thread has a slot: the watch names a
//     thread by its dense slot of foundation/ThreadSlot.h, whose full table
//     ends the process.
//   - A record holds at most 2^31 - 1 sessions, the generations of a word
//     of 32 bits (foundation/core/Generation.h).  The end of the last one
//     retires the record, and a claim then takes another record.  So no key
//     of an ended session matches a later session, and the capacity of the
//     table falls by one record for each record that retires.
//   - The holder stamp of a thread keeps 5 bits of the count of the owners
//     of its slot.  It tells a thread from an earlier owner of the same slot
//     until the slot has 32 more owners.  A handle that moves between two
//     such threads then tells the watch nothing, until a step on a third
//     thread.
//
// ── The key of a session ────────────────────────────────────────────
//
// A handle keeps the key of its session: the index of its record and the
// generation of the session in that record.  Each door that takes a key
// compares the generation with the record first, so a key of an ended
// session touches no record.  A child of a fork forgets the records of its
// parent: the hook ends each live generation.  A handle that the child took
// from its parent then keeps a key that no record matches, and its steps,
// moves, waits and release change no record of a session of the child.
//
// Every field of the endpoint table and the thread table is an atomic of the
// Atomic family, so a reader on another thread never races a writer.  The
// suspect of a thread (detail::suspect_cycle) is plain, because only that
// thread reads or writes it.  Every "none" is zero, so the tables are in
// .bss and cost no page until a session touches them.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/ThreadSlot.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Generation.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Text.h>
#include <foundation/core/StaticText.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/DozeRight.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/ThreadExit.h>
#include <foundation/os/WaitEngine.h>
#include <foundation/reflect/Mix.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy::session::watch {

// The generation of a session in its record: SlotGeneration of
// foundation/core/Generation.h over a word of 32 bits.  A claim starts it,
// so a live session has an odd word, and the release of the session ends
// it.  A record whose generation retires takes no session again.
using record_state = ::foundation::core::SlotGeneration<std::uint32_t>;
using live_generation = ::foundation::core::LiveGeneration<std::uint32_t>;

// The key of a session in the watch, one word: the index of its record,
// plus one, in the low 32 bits, and the live generation that the claim gave
// the record in the high 32 bits, as SlotWord of foundation/core/SlotMap.h.
// none names no record, so a handle that no mint tracks carries it.  Each
// door of the watch that takes a key compares its generation with the
// record first.  So a key of an ended session, such as the key of a handle
// that a child of a fork took from its parent, touches no record of a later
// session.
//
// The claim builds the key of a new session (detail::id_of_claim).  A key
// is a word, so the steady step of a handle copies it in one register, as
// it copies a number.  A class with members would make GCC keep the
// temporary handle of each step in memory, and the steady loop of a send
// would write that handle at each turn.  A cast can build a key, but a key
// of a cast matches a record only with the exact live generation of its
// session, so a door that reads it changes no record.
enum class endpoint_id : std::uint64_t {
    none = 0
};

// The index of the record of `key`, plus one, or zero for none.
[[nodiscard]] constexpr std::uint32_t record_index(endpoint_id key) noexcept {
    return static_cast<std::uint32_t>(std::to_underlying(key) & 0xFFFFFFFFU);
}

// True when `key` names a record.
[[nodiscard]] constexpr bool names_a_record(endpoint_id key) noexcept { return record_index(key) != 0; }

// The word of the live generation of the session of `key`, or zero for
// none.  A live word is odd, so no session has the word zero.
[[nodiscard]] constexpr std::uint32_t generation_word(endpoint_id key) noexcept {
    return static_cast<std::uint32_t>(std::to_underlying(key) >> 32);
}

// The priority of a session in the order that the watch keeps.  A
// Resource states it as a static constexpr member session_priority of
// this type.  lowest is the priority of a Resource that states none.  Each
// number is a priority (open_values of foundation/ByteSeal.h).
enum class[[= ::foundation::core::open_values{}]] priority : std::uint32_t {
    lowest = 0
};

inline constexpr std::uint32_t endpoint_capacity = 4096;
// The thread records of the watch: one for each dense slot of a thread
// (foundation/ThreadSlot.h).
inline constexpr std::uint32_t thread_capacity = ::foundation::kMaxThreadSlots;

// The pauses of a wait from one trace point to the next.  A sleep counts as
// one pause for each kDozePauseNanos of foundation/os/WaitEngine.h, and a turn
// of the spin of a doze counts nothing.
inline constexpr std::uint32_t pauses_per_trace_point = 1024;

// A wait that passes this many trace points starts to trace its chain.  The
// count is 2^20 pauses.  A doze sleeps about 34 ms for them, and the timer slack of
// the kernel adds its part to each sleep.  A wait that only spins takes 32 ms on an
// EPYC 9754, where a pause and a load take 30 ns, and about 50 ms on a core whose
// pause takes 140 cycles at 3 GHz.
inline constexpr std::uint64_t suspect_after_trace_points = 1024;

// The same cycle must hold at two traces this many trace points apart.
inline constexpr std::uint64_t confirm_after_trace_points = 1024;

// The longest chain the detector follows.
inline constexpr std::size_t max_chain = 64;

class WatchHooks;

namespace detail {

inline constexpr std::uint64_t low_half = 0xFFFFFFFFu;

// Packs a one-based index with a word of 32 bits above it, as the word of
// an endpoint_id.  Zero is none.  The owner token of a thread holds its
// slot and the live generation of the slot, and the head of the free list
// holds its top record and a tag.
[[nodiscard]] constexpr std::uint64_t pack(std::uint32_t index, std::uint32_t high) noexcept {
    return (std::uint64_t{high} << 32) | index;
}

[[nodiscard]] constexpr std::uint32_t index_of(std::uint64_t packed) noexcept {
    return static_cast<std::uint32_t>(packed & low_half);
}

[[nodiscard]] constexpr std::uint32_t generation_of(std::uint64_t packed) noexcept {
    return static_cast<std::uint32_t>(packed >> 32);
}

// The key of the session that a claim started at the record `index`.
[[nodiscard]] constexpr endpoint_id id_of_claim(std::uint32_t index, live_generation generation) noexcept {
    return static_cast<endpoint_id>(pack(index, generation.raw()));
}

// The key of a word that the watch stored from a key, such as the peer of a
// record, or none for the word zero.  The word is own data, so the door
// tests nothing.
[[nodiscard]] constexpr endpoint_id id_of_own_word(std::uint64_t word) noexcept {
    return static_cast<endpoint_id>(word);
}

// One endpoint.  The state is the generation of the record (record_state):
// odd while a session holds the record.  A claim stores it last, so a
// reader that finds a live state finds the other fields of that session.
// A key matches its record when the state is the generation of the key,
// so a key of an ended session never matches a later one.
struct alignas(64) endpoint_record {
    ::foundation::core::Atomic<std::uint32_t> state{};
    // The next free record, one-based, while the record is free.
    ::foundation::core::Atomic<std::uint32_t> next_free{};
    // The priority of the session, from its Resource.  0 is the lowest.
    ::foundation::core::Atomic<std::uint32_t> priority{};
    // The line of the site of the mint.
    ::foundation::core::Atomic<std::uint32_t> site_line{};
    // The word of the key of the peer endpoint, or zero for none.
    ::foundation::core::Atomic<std::uint64_t> peer{};
    // The owner token of the thread that holds the handle: its slot and the
    // live generation of the slot.
    ::foundation::core::Atomic<std::uint64_t> owner{};
    // The text of the protocol at the mint, an object of static storage that a
    // claim names as its template argument.  The cell holds one pointer, and an
    // empty cell names no text.
    ::foundation::core::Atomic<::foundation::core::Option<
        ::foundation::core::Ref<::foundation::core::TextView const, ::foundation::core::StaticStorageBrand>>>
        protocol_text{};
    // The file of the site of the mint, a static text.  The cell holds one
    // pointer, and an empty cell names no site.
    ::foundation::core::Atomic<::foundation::core::Option<::foundation::core::StaticText>> site_file{};
};

// One thread that has touched the watch, at the index of its dense slot
// (foundation/ThreadSlot.h).  The generation of the slot in the table of the
// slots tells which thread holds the slot: the claim of the slot starts it,
// and the end of the thread ends it.
struct alignas(64) thread_record {
    // The word of the key of the endpoint that the thread waits on, or zero.
    ::foundation::core::Atomic<std::uint64_t> blocked_on{};
    // Counts the waits of the thread, so that a detector can tell one
    // wait from the next.
    ::foundation::core::Atomic<std::uint64_t> wait_epoch{};
};

// The two tables lend a record only to a body, through with_record_ and
// with_thread_ below, so no reference to a record outlives its call.  Each
// table is a C array, as the cells of foundation/ThreadSlot.h are.  A
// FixedArray of foundation/core/Array.h refuses both records: their tail
// bytes are padding with no name, and the transfer walk of
// foundation/Transfer.h takes no Ref of static storage, as protocol_text
// holds, as Synchronized.
struct registry {
    endpoint_record endpoints[endpoint_capacity]{};
    thread_record threads[thread_capacity]{};
    // The free list of released records: a one-based index packed with a
    // tag that changes at each push and pop, which removes the ABA case.
    ::foundation::core::Atomic<std::uint64_t> free_head{};
    // The records never claimed start here, zero-based.  The count stops at
    // endpoint_capacity (take_unused).
    ::foundation::core::Atomic<std::uint32_t> next_unused{};
    // Set by the first mint of the hooks.
    ::foundation::core::Atomic<std::uint32_t> hooks_installed{};
    // Set by the first thread that reports a deadlock.  Every thread on a
    // cycle detects it, and one report is enough.
    ::foundation::core::Atomic<std::uint32_t> is_reporting{};
    // Set by the first report of the live records, so that the abort that
    // ends the exit report does not print them again.
    ::foundation::core::Atomic<std::uint32_t> has_reported_live{};
};

// The registry and the per-thread state below are one per process,
// whatever shared library steps a session.  A thread with two slots, one in
// each library, would look like two threads to the detector.
CRUCIBLE_PROCESS_WIDE inline constinit registry g_registry{};

// The owner token of this thread, or zero before its first use.  Each thread
// cell of the watch takes the initial-exec model, as the thread slot of
// foundation/ThreadSlot.h does, so a read is one load from the thread
// pointer, and constinit, so a thread runs no code to start it.
CRUCIBLE_PROCESS_WIDE [[gnu::tls_model("initial-exec")]] inline constinit thread_local std::uint64_t tls_owner_token =
    0;

// The holder stamp of this thread: its one-based slot index, with the
// low bits of the count of the owners of the slot above it.  Zero until
// the first use of the watch on the thread.  The
// check file of this header checks that the one-based slot index fits the
// low bits.  The stamp has 5 bits of the count, so it tells a thread from
// an earlier owner of its slot until the slot has 32 more owners.  This is
// a limit of 16 bits: no generation word of a slot of 1024 slots fits.
inline constexpr unsigned stamp_index_bits = 11;
CRUCIBLE_PROCESS_WIDE [[gnu::tls_model("initial-exec")]] inline constinit thread_local std::uint16_t tls_holder_stamp =
    0;

// The records that this thread took as holder, each the word of a key.  An
// entry is only a candidate: the order check keeps the entries whose
// record has the generation of the key and names this thread as its owner.
// Only this thread reads or writes the list.  When every entry is taken by
// a record this thread still holds, the check reads the whole table
// instead.
inline constexpr std::size_t held_capacity = 16;
CRUCIBLE_PROCESS_WIDE
[[gnu::tls_model("initial-exec")]] inline constinit thread_local std::uint64_t tls_held[held_capacity]{};
CRUCIBLE_PROCESS_WIDE [[gnu::tls_model("initial-exec")]] inline constinit thread_local bool tls_held_overflowed = false;

// The stamp of a thread in the slot `slot` with the live generation
// `generation`.  A live word is odd and the start and the end of each owner
// add one each, so the word divided by two counts the owners of the slot.
[[nodiscard]] constexpr std::uint16_t holder_stamp_of(std::uint32_t slot, live_generation generation) noexcept {
    return static_cast<std::uint16_t>((slot | ((generation.raw() >> 1) << stamp_index_bits)) & 0xFFFFU);
}

// Lends the record at the one-based index to body for the time of the call,
// and gives the result of body.  Each field of a record is an Atomic, which
// two threads can write at the same time, so the table lends the record in
// place.  The body runs through the lent door call_lent of
// foundation/Linear.h, which refuses a body that holds a linear value, and
// its result borrows no part of the record, so no reference to the record
// leaves the call.  An index outside [1, endpoint_capacity] ends the process
// in each build.
template <class Body>
    requires ::foundation::core::BorrowsNoPart<::foundation::linear::lent_result_t<Body&&, endpoint_record&>,
                                               endpoint_record>
inline auto with_record_(std::uint32_t one_based, Body&& body) noexcept {
    const ::foundation::core::Index<endpoint_capacity> index =
        ::foundation::core::Index<endpoint_capacity>::check(one_based - 1U)
            .expect("an index of a record of the watch lies inside its table");
    return ::foundation::linear::call_lent(static_cast<Body&&>(body), g_registry.endpoints[index.raw()]);
}

// Lends the thread record at the one-based slot to body, as with_record_
// lends an endpoint record.  A slot outside [1, thread_capacity] ends the
// process in each build.
template <class Body>
    requires ::foundation::core::BorrowsNoPart<::foundation::linear::lent_result_t<Body&&, thread_record&>,
                                               thread_record>
inline auto with_thread_(std::uint32_t one_based, Body&& body) noexcept {
    const ::foundation::core::Index<thread_capacity> index =
        ::foundation::core::Index<thread_capacity>::check(one_based - 1U)
            .expect("a slot of a thread record of the watch lies inside its table");
    return ::foundation::linear::call_lent(static_cast<Body&&>(body), g_registry.threads[index.raw()]);
}

// The state word of the record at the one-based index.  One load.
[[nodiscard]] inline std::uint32_t read_state_word_(std::uint32_t one_based) noexcept {
    return with_record_(one_based, [](endpoint_record const& record) noexcept { return record.state.load_acquire(); });
}

// The word of the key of the peer of the record at the one-based index, or
// zero for none.  One load.
[[nodiscard]] inline std::uint64_t read_peer_word_(std::uint32_t one_based) noexcept {
    return with_record_(one_based, [](endpoint_record const& record) noexcept { return record.peer.load_acquire(); });
}

// The owner token of the record at the one-based index, or zero for no
// holder.  One load.
[[nodiscard]] inline std::uint64_t read_owner_(std::uint32_t one_based) noexcept {
    return with_record_(one_based, [](endpoint_record const& record) noexcept { return record.owner.load_acquire(); });
}

// The priority of the session of the record at the one-based index.  One
// load.
[[nodiscard]] inline std::uint32_t read_priority_(std::uint32_t one_based) noexcept {
    return with_record_(one_based,
                        [](endpoint_record const& record) noexcept { return record.priority.load_acquire(); });
}

// Names the thread of the owner token `owner` the holder of the record at
// the one-based index, or no thread for zero.  One store.
inline void store_owner_(std::uint32_t one_based, std::uint64_t owner) noexcept {
    with_record_(one_based, [owner](endpoint_record& record) noexcept { record.owner.store_release(owner); });
}

// The word of the key of the endpoint that the thread of the one-based slot
// waits on, or zero.  One load.
[[nodiscard]] inline std::uint64_t read_blocked_on_(std::uint32_t one_based) noexcept {
    return with_thread_(one_based,
                        [](thread_record const& thread) noexcept { return thread.blocked_on.load_acquire(); });
}

// Publishes that the thread of the one-based slot waits on the key word
// `word`, or on nothing for zero.  One store.
inline void store_blocked_on_(std::uint32_t one_based, std::uint64_t word) noexcept {
    with_thread_(one_based, [word](thread_record& thread) noexcept { thread.blocked_on.store_release(word); });
}

// The count of the waits of the thread of the one-based slot.  One load.
[[nodiscard]] inline std::uint64_t read_wait_epoch_(std::uint32_t one_based) noexcept {
    return with_thread_(one_based,
                        [](thread_record const& thread) noexcept { return thread.wait_epoch.load_acquire(); });
}

// Gives the thread of the one-based slot the count of waits `epoch`, as a
// test of the detector writes a wait of a thread that no thread runs.  One
// store.
inline void store_wait_epoch_(std::uint32_t one_based, std::uint64_t epoch) noexcept {
    with_thread_(one_based, [epoch](thread_record& thread) noexcept { thread.wait_epoch.store_release(epoch); });
}

// True when the record of `key` holds the session of the key: the state of
// the record is the generation of the key.  A live word is odd, so none and
// a free or retired record never match.  The index test is one unsigned
// compare: it refuses none, whose index is zero, and an index above the
// table, which a key that a cast built can hold.  So no door reads outside
// the table.  One load.
[[nodiscard]] inline bool is_current(endpoint_id key) noexcept {
    const bool is_in_table = record_index(key) - 1U < endpoint_capacity;
    return is_in_table && read_state_word_(record_index(key)) == generation_word(key);
}

// The key of the session that the record at `index` holds, or none for a
// record that holds no session.  One load of the state.
[[nodiscard]] inline endpoint_id key_at_(std::uint32_t index) noexcept {
    const record_state state = record_state::of_own_word(read_state_word_(index));
    if (!state.is_live()) return endpoint_id::none;
    return id_of_claim(index, state.live_of_own_slot());
}

// True when the thread slot of the owner token `owner` still holds the
// thread of the token: the generation of the slot in the table of the slots
// is the generation of the token.  A token with no slot, whose one-based
// index is zero or past the table, holds no thread.  One load.
[[nodiscard]] inline bool is_owner_current(std::uint64_t owner) noexcept {
    return ::foundation::core::Index<thread_capacity>::check(index_of(owner) - 1U)
        .match(
            [owner](::foundation::core::Index<thread_capacity> slot) noexcept {
                return ::foundation::slot_generation_at(slot).raw() == generation_of(owner);
            },
            [] noexcept { return false; });
}

// The count of the records that a claim ever took: a bound of each walk
// of the table.  A claim stops the count at the capacity (take_unused), and
// the bound also clamps a count that a test door put above it.
[[nodiscard]] inline std::uint32_t claimed_bound() noexcept {
    const std::uint32_t claimed = g_registry.next_unused.load_acquire();
    return claimed < endpoint_capacity ? claimed : endpoint_capacity;
}

// Clears the record and the thread storage of the watch when the thread
// ends: it publishes that the thread waits on nothing, and it clears the
// owner token and the holder stamp, so a later use on the thread claims
// again.  The end of the dense slot of the thread (foundation/ThreadSlot.h)
// ends its generation, so no stale owner token matches it.  The place of this
// hook is before the place of the slot (foundation/os/ThreadExit.h).  So it runs
// while the slot still holds the generation of the token.
//
// The C library can refuse this hook only together with the one of the slot (the
// end of a thread of foundation/ThreadSlot.h).  The slot then stays held, and the
// ended thread reads as a live one: its records keep a current owner.  The
// record of the thread names no wait, because the end of each wait_scope clears
// it.  So a trace of the wait-for chain ends at that thread, and it finds no
// cycle there.  Only a thread that ended inside a wait_scope, such as through
// pthread_exit, still names its wait, and a trace follows it.  Such a thread
// holds the peer of a waiter for good, so a cycle through it is a wait with no
// end.
inline void release_record_at_thread_exit() noexcept {
    const std::uint64_t token = tls_owner_token;
    if (token == 0) return;
    store_blocked_on_(index_of(token), 0);
    tls_owner_token = 0;
    tls_holder_stamp = 0;
}

/// Names the dense slot of the calling thread in the thread storage of the
/// watch, and returns its owner token: the one-based slot and the live
/// generation of the slot.  The claim registers the end of the record of the
/// thread (release_record_at_thread_exit), and it goes on when the C library
/// refuses the hook.  Complexity: the claim of the dense slot, linear in the
/// slots, once for each thread.
[[gnu::cold, gnu::noinline]] inline std::uint64_t claim_thread_slot() noexcept {
    const ::foundation::ThreadSlotKey key = ::foundation::current_thread_slot_key();
    const std::uint32_t slot = key.slot().raw() + 1;
    const live_generation started = key.generation();
    // The count of the refused hooks of the slots tells of a refusal
    // (refused_slot_ends of foundation/ThreadSlot.h).
    ::foundation::os::run_at_thread_exit(::foundation::os::ThreadExitPlace::session_watch,
                                         &release_record_at_thread_exit)
        .match([](::foundation::core::Unit) noexcept {}, [](::foundation::os::Errno) noexcept {});
    tls_owner_token = pack(slot, started.raw());
    tls_holder_stamp = holder_stamp_of(slot, started);
    return tls_owner_token;
}

/// The owner token of the calling thread.  The first call claims a slot.
[[nodiscard]] inline std::uint64_t owner_token() noexcept {
    const std::uint64_t token = tls_owner_token;
    if (token != 0) [[likely]]
        return token;
    return claim_thread_slot();
}

/// Pops a released record, one-based, or returns zero.
[[nodiscard]] inline std::uint32_t pop_free() noexcept {
    for (;;) {
        const std::uint64_t head = g_registry.free_head.load_acquire();
        const std::uint32_t top = index_of(head);
        if (top == 0) return 0;
        const std::uint32_t next =
            with_record_(top, [](endpoint_record const& record) noexcept { return record.next_free.load_acquire(); });
        const std::uint64_t replacement = pack(next, generation_of(head) + 1);
        if (g_registry.free_head.cas_acq_rel(head, replacement).is_ok()) return top;
    }
}

/// Takes the next record that no claim took, one-based, or gives zero when
/// the claims took each record of the table.  The count stops at the
/// capacity, so it never wraps, and a claim never takes a record that a
/// session holds.  Complexity: O(1), and one more compare-and-swap for each
/// claim that takes a record at the same time.
[[nodiscard]] inline std::uint32_t take_unused() noexcept {
    std::uint32_t taken = g_registry.next_unused.load_acquire();
    while (taken < endpoint_capacity) {
        if (g_registry.next_unused.cas_weak_acq_rel(taken, taken + 1).is_ok()) return taken + 1;
        taken = g_registry.next_unused.load_acquire();
    }
    return 0;
}

/// Pushes a record, one-based, onto the free list.
inline void push_free(std::uint32_t index) noexcept {
    for (;;) {
        const std::uint64_t head = g_registry.free_head.load_acquire();
        with_record_(index,
                     [head](endpoint_record& record) noexcept { record.next_free.store_release(index_of(head)); });
        const std::uint64_t replacement = pack(index, generation_of(head) + 1);
        if (g_registry.free_head.cas_acq_rel(head, replacement).is_ok()) return;
    }
}

/// The number of live records.  Complexity: linear in the records ever
/// claimed.
[[nodiscard]] inline std::uint32_t count_live() noexcept {
    const std::uint32_t bound = claimed_bound();
    std::uint32_t live = 0;
    for (std::uint32_t index = 1; index <= bound; ++index) {
        if (names_a_record(key_at_(index))) ++live;
    }
    return live;
}

// One link of a wait-for chain: a thread waits on an endpoint, and the
// peer of that endpoint is held by the next thread.
//
// pad holds the four bytes after the peer, so a link has no padding byte.
// With -ftrivial-auto-var-init=zero, GCC writes zero to each padding hole of
// each link of the chain that trace_chain returns, one store for each hole.
// test/fixy/test_session_handle.cpp makes sure that the link has no padding
// byte.
struct chain_link {
    std::uint32_t endpoint = 0;
    std::uint32_t endpoint_generation = 0;
    std::uint32_t peer = 0;
    std::uint32_t pad = 0;
    std::uint64_t holder = 0;
    std::uint64_t holder_epoch = 0;

    friend constexpr bool operator==(const chain_link&, const chain_link&) noexcept = default;
};

// The report of a deadlock in src/fixy/session/Watch.cpp reads each link of a
// cycle.
//
// pad_byte, pad_half and pad_word hold the seven bytes after is_cycle, so a
// chain has no padding byte.  g_suspects below is a large list of chains,
// and the rule padded-list refuses such a list when its element has a
// padding bit.
struct wait_chain {
    chain_link links[max_chain]{};
    std::size_t count = 0;
    bool is_cycle = false;
    std::uint8_t pad_byte = 0;
    std::uint16_t pad_half = 0;
    std::uint32_t pad_word = 0;

    /// Two chains are the same when they are cycles over the same links.
    [[nodiscard]] bool same_cycle_as(const wait_chain& other) const noexcept {
        if (!is_cycle || !other.is_cycle || count != other.count) return false;
        for (std::size_t index = 0; index < count; ++index) {
            if (!(links[index] == other.links[index])) return false;
        }
        return true;
    }
};

/// Follows the wait-for chain from the calling thread, which waits on
/// `start`.  Each record of the chain must still hold the session of its
/// key, and each thread slot the thread of its token.  The result is a
/// cycle only when the chain comes back to the caller.  Complexity: linear
/// in max_chain.
[[nodiscard]] inline wait_chain trace_chain(std::uint64_t self, endpoint_id start) noexcept {
    wait_chain chain{};
    endpoint_id current = start;
    for (std::size_t step = 0; step < max_chain; ++step) {
        if (!is_current(current)) return chain;
        const endpoint_id peer = id_of_own_word(read_peer_word_(record_index(current)));
        if (!is_current(peer)) return chain;
        const std::uint64_t holder = read_owner_(record_index(peer));
        // A record with no holder has the token zero, which names no slot.
        if (!is_owner_current(holder)) return chain;
        chain.links[chain.count++] = chain_link{
            .endpoint = record_index(current),
            .endpoint_generation = generation_word(current),
            .peer = record_index(peer),
            .holder = holder,
            .holder_epoch = read_wait_epoch_(index_of(holder)),
        };
        if (holder == self) {
            chain.is_cycle = true;
            return chain;
        }
        const endpoint_id next = id_of_own_word(read_blocked_on_(index_of(holder)));
        if (!names_a_record(next)) return chain;
        for (std::size_t seen = 0; seen + 1 < chain.count; ++seen) {
            // A cycle that does not pass through the caller belongs to the
            // threads on it, and each of them detects it.
            if (chain.links[seen].holder == holder) return chain;
        }
        current = next;
    }
    return chain;
}

/// Prints a confirmed cycle that starts at the thread `self`, and aborts.
/// src/fixy/session/Watch.cpp holds the body.
[[noreturn, gnu::cold]] void report_deadlock(const wait_chain& chain, std::uint64_t self) noexcept;

/// The digest of a cycle of waits, or zero for a chain that is no cycle.
/// Each step is combine_ids of foundation/reflect/Mix.h, whose finalizer is
/// a permutation of the 64-bit words.  Two traces of one cycle give one
/// digest.  Two different cycles can also give one digest, so a digest only
/// filters: repeats_suspect compares two chains of one digest link for link.
/// Complexity: linear in the links of the chain.
[[nodiscard]] inline std::uint64_t cycle_digest(const wait_chain& chain) noexcept {
    using ::foundation::reflect::combine_ids;
    if (!chain.is_cycle) return 0;
    std::uint64_t digest = combine_ids(0, chain.count);
    for (std::size_t index = 0; index < chain.count; ++index) {
        const chain_link& link = chain.links[index];
        digest = combine_ids(digest, (std::uint64_t{link.endpoint} << 32) | link.endpoint_generation);
        digest = combine_ids(digest, link.peer);
        digest = combine_ids(digest, link.holder);
        digest = combine_ids(digest, link.holder_epoch);
    }
    return digest | 1;
}

// The cycle that the last trace of a wait found, kept in the slot of the
// thread of the wait.  A wait scope holds no chain, so that a scope of no
// endpoint costs a few stores.  Only the thread of the slot reads or writes
// its suspect, inside a trace of one of its waits.  A thread that claims a
// released slot reads no suspect of the thread before it, because each of
// its waits has a new epoch.
struct suspect_cycle {
    // The epoch of the wait that traced the chain (thread_record::wait_epoch
    // after the wait opened), or zero for no suspect.
    std::uint64_t wait_epoch = 0;
    // The digest of the chain (cycle_digest).
    std::uint64_t digest = 0;
    wait_chain chain{};
};

// One suspect for each thread slot.  Every "none" is zero, so the list is in
// .bss, and a page of it costs memory only after a trace finds a cycle there.
// The list is a C array: a suspect is a plain value that only the thread of
// its slot writes, and a fixed array of the base lends such an element only
// through a holder Keyed (foundation/core/Keyed.h).
CRUCIBLE_PROCESS_WIDE inline constinit suspect_cycle g_suspects[thread_capacity]{};

// The suspect of the one-based slot, as with_thread_ lends its record.  A
// tracked wait scope has a slot in [1, thread_capacity].
[[nodiscard]] inline suspect_cycle& suspect_at_(std::uint32_t one_based) noexcept { return g_suspects[one_based - 1]; }

/// True when `chain` repeats, link for link, the cycle that the last trace of
/// the wait `wait_epoch` found.  Otherwise `chain` becomes the suspect of the
/// next trace of that wait, and a chain that is no cycle clears the suspect.
/// The digest only filters: chains of two digests differ, and chains of one
/// digest are compared link for link.  Complexity: linear in the links of
/// the chain.
[[nodiscard]] inline bool repeats_suspect(suspect_cycle& suspect, std::uint64_t wait_epoch,
                                          const wait_chain& chain) noexcept {
    const std::uint64_t digest = cycle_digest(chain);
    const bool is_own_suspect = suspect.wait_epoch == wait_epoch;
    if (digest == 0) {
        // Only a write touches a page of the list, so a wait that finds no
        // cycle writes nothing.
        if (is_own_suspect) suspect.wait_epoch = 0;
        return false;
    }
    if (is_own_suspect && suspect.digest == digest && suspect.chain.same_cycle_as(chain)) return true;
    suspect.wait_epoch = wait_epoch;
    suspect.digest = digest;
    suspect.chain = chain;
    return false;
}

// ── The priority order ───────────────────────────────────────────────

/// True when the record of `key` holds the session of the key and has
/// `self` as its owner.
[[nodiscard]] inline bool holds_record(std::uint64_t self, endpoint_id key) noexcept {
    return is_current(key) && read_owner_(record_index(key)) == self;
}

/// Adds a record that this thread just took as holder to its list.  It
/// takes an entry whose record this thread no longer holds, and marks the
/// list overflowed when every entry is still held.  Complexity: linear in
/// held_capacity, on the cold path of a claim or a change of holder.
inline void remember_held(std::uint64_t self, endpoint_id key) noexcept {
    const std::uint64_t entry = std::to_underlying(key);
    std::size_t free_slot = held_capacity;
    for (std::size_t slot = 0; slot < held_capacity; ++slot) {
        const std::uint64_t held = tls_held[slot];
        if (held == entry) return;
        if (free_slot == held_capacity && (held == 0 || !holds_record(self, id_of_own_word(held)))) {
            free_slot = slot;
        }
    }
    if (free_slot == held_capacity) {
        tls_held_overflowed = true;
        return;
    }
    tls_held[free_slot] = entry;
}

// The two checks that can refuse a wait.  The enumerator gives the tag of
// the diagnostic.
enum class wait_refusal : std::uint8_t {
    held_peer,
    breaks_priority_order
};

/// Prints why a wait of the calling thread on `waited` is refused, with
/// the record `held` that breaks the order, and aborts.
/// src/fixy/session/Watch.cpp holds the body.
[[noreturn, gnu::cold]] void refuse_wait(wait_refusal refusal, std::uint32_t waited, std::uint32_t held) noexcept;

/// Refuses a wait of the calling thread on `waited` that breaks the
/// priority order: the thread holds the peer of `waited`, or it holds
/// another live endpoint whose priority is not below the priority of
/// `waited`.  Complexity: linear in held_capacity, or in the records ever
/// claimed after the list overflowed.
inline void check_wait_order(std::uint64_t self, endpoint_id waited) noexcept {
    const std::uint32_t priority = read_priority_(record_index(waited));
    const endpoint_id peer = id_of_own_word(read_peer_word_(record_index(waited)));
    const auto check_one = [&](endpoint_id held) noexcept {
        if (record_index(held) == record_index(waited)) return;
        if (names_a_record(peer) && held == peer) {
            refuse_wait(wait_refusal::held_peer, record_index(waited), record_index(held));
        }
        if (read_priority_(record_index(held)) >= priority) {
            refuse_wait(wait_refusal::breaks_priority_order, record_index(waited), record_index(held));
        }
    };
    if (!tls_held_overflowed) {
        for (const std::uint64_t entry : tls_held) {
            const endpoint_id held = id_of_own_word(entry);
            if (!holds_record(self, held)) continue;
            check_one(held);
        }
        return;
    }
    const std::uint32_t bound = claimed_bound();
    for (std::uint32_t index = 1; index <= bound; ++index) {
        const endpoint_id held = key_at_(index);
        if (!names_a_record(held)) continue;
        if (read_owner_(index) != self) continue;
        check_one(held);
    }
}

/// Installs the hooks of the watch one time for the process, and gives the
/// proof of them.  mint_watch_hooks holds its gate.
/// src/fixy/session/Watch.cpp holds the body.
[[nodiscard]] WatchHooks install_hooks_() noexcept;

}  // namespace detail

// Whether a claim names the calling thread as the holder.  A mint that
// opens the session on the calling thread names it.  A channel mint
// claims on the thread that forks, and each end's own thread becomes the
// holder when it opens its end.
enum class holder_on_claim : std::uint8_t {
    calling_thread,
    none_yet
};

namespace detail {

// The key and the owner token of a record that a claim took.  The key is none
// when the record held no free generation, and the token is zero when the
// claim named no holder.
struct claimed_record {
    endpoint_id key{};
    std::uint64_t owner = 0;
};

// Claims a record with the protocol text `protocol`.  claim below is the one
// caller, and the brand of the Ref proves a text of static storage.  The site
// is a constant Site of foundation/core/Fatal.h, so the file that the record
// keeps is a static text.
[[nodiscard]] inline endpoint_id claim_with_text(
    ::foundation::core::Ref<::foundation::core::TextView const, ::foundation::core::StaticStorageBrand> protocol,
    ::foundation::core::Site site, priority order, holder_on_claim holder) noexcept {
    for (;;) {
        std::uint32_t index = pop_free();
        if (index == 0) index = take_unused();
        if (index == 0) return endpoint_id::none;
        // The free list holds only free records, and a record that no claim
        // took is free, so the claimant is the only writer of its state.  A
        // child of a fork takes the records of its parent again in order,
        // and the end of a live generation of the parent can retire one.  A
        // retired record takes no session, so the claim takes the next one.
        const claimed_record claimed =
            with_record_(index, [index, protocol, site, order, holder](endpoint_record& record) noexcept {
                const record_state state = record_state::of_own_word(record.state.load_acquire());
                if (!state.is_free()) return claimed_record{};
                const live_generation started = state.free_of_own_slot().started();
                record.peer.store_release(0);
                record.protocol_text.store_release(::foundation::core::Option<decltype(protocol)>::some(protocol));
                record.site_file.store_release(::foundation::core::Option<::foundation::core::StaticText>::some(
                    ::foundation::core::StaticText{site}));
                record.site_line.store_release(::foundation::core::detail::site_line_(site));
                record.priority.store_release(std::to_underlying(order));
                const std::uint64_t owner = holder == holder_on_claim::calling_thread ? owner_token() : 0;
                record.owner.store_release(owner);
                record.state.store_release(started.raw());
                return claimed_record{.key = id_of_claim(index, started), .owner = owner};
            });
        if (!names_a_record(claimed.key)) continue;
        if (claimed.owner != 0) remember_held(claimed.owner, claimed.key);
        return claimed.key;
    }
}

}  // namespace detail

/// Claims a record for a session that starts at the protocol whose text is
/// Protocol, minted at `site`, with the priority of its Resource.  Protocol is
/// the reflection of a TextView that lives as long as the process, so the
/// record never names a text that ends before it.  ref_of_static of
/// foundation/core/Ref.h proves that, and it gives the Ref with the brand of
/// static storage.  The site is a constant Site, so the file of the record is a
/// static text too.  The body is one function for each text.  A full table gives
/// endpoint_id::none, and the session is then not tracked.
template <std::meta::info Protocol>
    requires(std::meta::is_variable(Protocol)
             && std::meta::dealias(std::meta::type_of(Protocol)) == ^^::foundation::core::TextView const)
[[nodiscard]] inline endpoint_id claim(::foundation::core::Site site, priority order, holder_on_claim holder) noexcept {
    return detail::claim_with_text(::foundation::core::ref_of_static<Protocol>(), site, order, holder);
}

/// Makes `first` and `second` the two ends of one channel.  A key whose
/// record holds no session of it links nothing.
inline void link(endpoint_id first, endpoint_id second) noexcept {
    if (!detail::is_current(first) || !detail::is_current(second)) return;
    detail::with_record_(record_index(first), [second](detail::endpoint_record& record) noexcept {
        record.peer.store_release(std::to_underlying(second));
    });
    detail::with_record_(record_index(second), [first](detail::endpoint_record& record) noexcept {
        record.peer.store_release(std::to_underlying(first));
    });
}

// What a handle at End keeps of the record that the step into End
// released: the key of the end and the key of its peer, or none.  The two
// ends of one channel keep two marks that name each
// other, also when one end releases its record before the other.  A claim
// gives a record a new generation, so a mark does not name the session of
// a later claim of the same record.
struct channel_mark {
    endpoint_id self{};
    endpoint_id peer{};
};

/// True when the two marks are the marks of the two ends of one channel:
/// each names a record, and each names the record of the other as its peer.
/// Each end of a channel whose ends can rewind names its record, because the
/// mint of such a channel refuses a full table (has_records_of_a_channel).
[[nodiscard]] constexpr bool are_ends_of_one_channel(channel_mark first, channel_mark second) noexcept {
    return names_a_record(first.self) && names_a_record(second.self) && first.peer == second.self
        && second.peer == first.self;
}

/// True when the mark names no peer, so its end is the end of no channel.
/// An end that the watch did not track names no record and no peer.  The
/// gate of a rewind of one end refuses each end of a channel by the brand in
/// its type, so the rewind reads no mark.
[[nodiscard]] constexpr bool is_end_of_no_channel(channel_mark mark) noexcept { return !names_a_record(mark.peer); }

/// True when the watch gave a record to each end of a channel whose ends can
/// rewind: a test channel or a rewound channel.  The precondition of a
/// rewind reads the records of the two ends, so the mint of such a channel
/// refuses the channel when this is false, and such a channel never starts
/// untracked.  The table is a resource of the process, so the mint asks on
/// each mint of such a channel.
[[nodiscard]] constexpr bool has_records_of_a_channel(endpoint_id first, endpoint_id second) noexcept {
    return names_a_record(first) && names_a_record(second);
}

namespace detail {

// Ends the session of a key whose record holds it: is_current(endpoint)
// holds.  The end of the generation frees the record, or retires it after
// its last generation, and a retired record goes on no free list.
inline void end_session_(endpoint_id endpoint) noexcept {
    // The state of the record is the generation of the key, so the word is
    // a live generation of own data.
    const live_generation live = record_state::of_own_word(generation_word(endpoint)).live_of_own_slot();
    with_record_(record_index(endpoint), [live](endpoint_record& record) noexcept {
        record.owner.store_release(0);
        record.peer.store_release(0);
        record.state.store_release(live.ended().raw());
    });
    if (live.freed().is_some()) push_free(record_index(endpoint));
}

}  // namespace detail

/// Ends the session of `endpoint`: it reached End, detached or cancelled.
/// A key whose record holds no session of it releases nothing: the record
/// belongs to a later session, as after the fork of a child that took the
/// handle from its parent.  Only the holder of the handle of a session
/// releases its record, so the test and the stores are not two writers.
inline void release(endpoint_id endpoint) noexcept {
    if (detail::is_current(endpoint)) detail::end_session_(endpoint);
}

/// Ends the session of `endpoint` as release does, and gives its mark: the
/// key and the key of its peer, which a handle at End keeps.  The end clears
/// the peer of the record, so the door reads the peer first.  A key whose
/// record holds no session of it releases nothing and gives the empty mark.
[[nodiscard]] inline channel_mark release_marked(endpoint_id endpoint) noexcept {
    if (!detail::is_current(endpoint)) return {};
    const channel_mark mark{endpoint, detail::id_of_own_word(detail::read_peer_word_(record_index(endpoint)))};
    detail::end_session_(endpoint);
    return mark;
}

// The slot of a thread in the thread table, one-based, in the low bits,
// and the low bits of the slot generation above them.  Zero is a thread
// with no slot.  A handle keeps the value of the thread that holds it, so
// a move or a step compares two small integers and touches no shared line
// unless the handle crossed threads.  The generation bits tell a thread
// from an earlier thread that had the same slot, until the slot has 32
// more owners.
enum class thread_slot : std::uint16_t {
    none = 0
};

/// The slot of the calling thread, or none before the thread first
/// touches the watch.  It reads one thread-local value.
[[nodiscard]] inline thread_slot current_thread_slot() noexcept {
    return static_cast<thread_slot>(detail::tls_holder_stamp);
}

// What a handle keeps of the watch: the key of the session's record, and
// the thread that the watch names as its holder.  The count of the
// iterations of a handle in a loop is no part of the watch
// (fixy/session/Handle.h keeps it).
struct session_ref {
    endpoint_id endpoint{};
    thread_slot holder = thread_slot::none;
};

/// Records that the calling thread holds the handle of `endpoint` now,
/// and returns the slot of the thread.  A key whose record holds no session
/// of it changes no record.  Each side of a forked channel calls it one time,
/// when it opens its session.
///
/// The function has no cold mark.  GCC takes a function that always calls a
/// cold function for a cold function too.  With the mark, GCC would compile
/// the body of each side of a forked channel for size, with all its loops.
[[gnu::noinline]] inline thread_slot note_holder(endpoint_id endpoint) noexcept {
    const std::uint64_t token = detail::owner_token();
    if (detail::is_current(endpoint)) {
        detail::store_owner_(record_index(endpoint), token);
        detail::remember_held(token, endpoint);
    }
    return current_thread_slot();
}

/// The cold note of a holder change: the same for a handle that finds itself
/// on a thread other than the one it last saw.  Each step tests for that, and
/// it is rare.  The cold mark keeps the call out of the loop of the steps.
[[gnu::cold, gnu::noinline]] inline thread_slot note_holder_change(endpoint_id endpoint) noexcept {
    return note_holder(endpoint);
}

/// True while the record of `endpoint` holds the session of the key.
[[nodiscard]] inline bool is_live(endpoint_id endpoint) noexcept { return detail::is_current(endpoint); }

// The site of the mint of a session, as its record keeps it: the file, or
// none, and the line.
struct record_site {
    ::foundation::core::Option<::foundation::core::StaticText> file{};
    std::uint32_t line = 0;
};

/// The site of the mint of the session of `endpoint`, for the report of a
/// dropped protocol of a handle that names no site.  A key whose record
/// holds no session of it gives no file.
[[nodiscard]] inline record_site site_of(endpoint_id endpoint) noexcept {
    if (!detail::is_current(endpoint)) return {};
    // The file is a static text, which names no part of the record.  The
    // body copies the two fields into the result.
    record_site site{};
    detail::with_record_(record_index(endpoint), [&site](detail::endpoint_record const& record) noexcept {
        site = record_site{record.site_file.load_acquire(), record.site_line.load_acquire()};
    });
    return site;
}

/// The number of records live now, for tests.  Complexity: linear in the
/// records ever claimed.
[[nodiscard]] inline std::uint32_t live_count() noexcept { return detail::count_live(); }

// The proof that the hooks of the watch run in this process (The hooks).
// Only mint_watch_hooks makes one.  Each constructor is user-provided, so
// the proof is neither trivially copyable nor an implicit-lifetime type,
// and std::bit_cast and std::start_lifetime_as build none.  The copy stays
// public, so a holder can pass the proof along.
class WatchHooks final {
    WatchHooks() noexcept {}

    friend auto detail::install_hooks_() noexcept -> WatchHooks;

public:
    WatchHooks(const WatchHooks&) noexcept {}
};

// A context that can install the hooks: one that owns Effect::Init.
template <class Ctx>
concept CtxFitsWatchHooks = ::foundation::effects::IsCtx<Ctx>
                         && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Init>;

/// Installs the report at exit, the report at each fatal signal and the
/// reset of the table in the child of a fork, one time for the process
/// (The hooks).  A second call installs nothing and gives the proof again.
/// A second call on a different thread can return before the first call
/// completes the install, so call the mint from main before main starts a
/// thread.  The hooks and the alternate signal stack of the calling thread
/// stay until the process ends.  A refused install ends the process.
template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsWatchHooks<Ctx>
[[nodiscard]] WatchHooks mint_watch_hooks(Ctx const& /*init*/) noexcept {
    return detail::install_hooks_();
}

// The reason of the refused twin of each poll that can sleep.  The thread of a wait of a
// session can sleep when its context has the right to doze (CtxMayDoze of
// foundation/effects/DozeRight.h).  The foreground thread that records, a kernel and a replay
// own no Div, so their waits only spin, and the call that sleeps does not compile for them.
#define CRUCIBLE_WAIT_SLEEP_REFUSAL                                                                                \
    "[Wait_Sleeps_Without_Right] this poll can sleep in the kernel, so it takes a context that owns Effect::Div "  \
    "and Effect::Alloc (CtxMayDoze).  The wait has no bound, and the thread posts its outbox before each sleep.  " \
    "The foreground thread owns no Div, and it calls poll() with no argument, which spins."

// The wait of one thread on one endpoint.  A handle opens it before a
// declared blocking call of its transport, and when a polling or trying
// transport first finds nothing to do.  A poll runs between the retries.
// The scope lives on the stack of the waiting thread only.
//
// Three polls differ in what the thread does:
//   poll()             pauses once, for a thread with each context
//   poll(ctx)          dozes for a context that owns Div and Alloc (Doze of
//                      foundation/os/WaitEngine.h): one turn of a spin for kDozeSpin, and
//                      then one short sleep
//   poll_on(ctx, word) the same for a Resource whose peer notifies the word, which ends
//                      the sleep
// The type of the context decides, and no value of the run.  A step over a pole of a
// channel has a context, and a crash transport has the one of its mint.  A step over a
// transport of the caller names no context, so it spins, and a declared transport
// can give a context of its own to poll.
//
// A pause counts as one, and a sleep counts as the pauses that it stands for.  A turn of
// the spin of a doze counts nothing, because the counter of the core decides how many
// turns it has.  So waits with the same pauses and sleeps have the same trace points, and
// the watch reads no clock.
//
// A scope of no endpoint, as under check::Off, does no work for the watch:
// the constructor stores its first words and returns, and poll() only pauses
// or sleeps.  A tracked scope counts its trace points, and the count decides
// when it traces.  The chain of its last trace lives in the suspect of its
// thread (detail::g_suspects), not in the scope, so no scope carries a chain
// to clear.
class wait_scope {
    endpoint_id endpoint_{};
    ::foundation::os::Doze doze_{};
    // The pauses since the last trace point, and the bytes that fill their word, so the
    // scope has no padding byte.
    std::uint32_t pauses_ = 0;
    std::uint32_t pad_ = 0;
    std::uint64_t self_ = 0;
    // The trace points that this wait passed, and the trace point of its
    // last trace.  Each is zero before its first event.
    std::uint64_t trace_points_ = 0;
    std::uint64_t last_trace_point_ = 0;
    // The epoch of this wait on its thread, which names the suspect that
    // its traces write.  Zero for a scope of no endpoint.
    std::uint64_t wait_epoch_ = 0;

    // Posts the open envelopes of the heap of the thread before a sleep.
    template <::foundation::effects::CtxMayDoze Ctx>
    [[nodiscard]] static ::foundation::alloc::OutboxFlushed post_outbox_(Ctx const& ctx) noexcept {
        return ::foundation::alloc::flush_thread_outbox(
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx));
    }

    // Adds the pauses of one poll of a tracked scope.
    void count_pauses_(::foundation::os::SpinPauses pauses) noexcept {
        if (!names_a_record(endpoint_)) return;
        pauses_ += pauses.raw();
        if (pauses_ >= pauses_per_trace_point) trace_when_due_();
    }

    // Counts the trace points of the pauses since the last one.  A long sleep
    // passes some of them at once.  From suspect_after_trace_points on, it
    // traces the wait-for chain at most once for each
    // confirm_after_trace_points.  The same cycle at two traces of this wait,
    // link for link, is a deadlock: it prints the cycle and aborts.  Only the
    // count decides, so the polls of a wait give each decision.
    [[gnu::cold, gnu::noinline]] void trace_when_due_() noexcept {
        // A wait does not pass 2^64 trace points, so the count does not wrap.
        trace_points_ += pauses_ / pauses_per_trace_point;
        pauses_ %= pauses_per_trace_point;
        if (trace_points_ < suspect_after_trace_points
            || trace_points_ - last_trace_point_ < confirm_after_trace_points)
            return;
        last_trace_point_ = trace_points_;
        const detail::wait_chain chain = detail::trace_chain(self_, endpoint_);
        if (detail::repeats_suspect(detail::suspect_at_(detail::index_of(self_)), wait_epoch_, chain)) [[unlikely]]
            detail::report_deadlock(chain, self_);
    }

public:
    /// Refuses the wait when it breaks the priority order, and otherwise
    /// publishes that the calling thread waits on `endpoint`.  A key whose
    /// record holds no session of it opens no tracked wait: the order and
    /// the chain of that record belong to a later session.
    explicit wait_scope(endpoint_id endpoint) noexcept {
        if (!detail::is_current(endpoint)) return;
        const std::uint64_t self = detail::owner_token();
        endpoint_ = endpoint;
        self_ = self;
        detail::check_wait_order(self, endpoint_);
        wait_epoch_ = detail::with_thread_(detail::index_of(self), [endpoint](detail::thread_record& me) noexcept {
            const std::uint64_t epoch = me.wait_epoch.fetch_add_acq_rel(1) + 1;
            me.blocked_on.store_release(std::to_underlying(endpoint));
            return epoch;
        });
    }

    wait_scope(const wait_scope&) = delete("a wait belongs to one frame of one thread");
    wait_scope& operator=(const wait_scope&) = delete("a wait belongs to one frame of one thread");
    static void* operator new(std::size_t) = delete("a wait_scope lives on the stack of the waiting thread");
    static void* operator new[](std::size_t) = delete("a wait_scope lives on the stack of the waiting thread");

    /// Publishes that the thread waits no more.
    ~wait_scope() {
        if (!names_a_record(endpoint_)) return;
        detail::store_blocked_on_(detail::index_of(self_), 0);
    }

    /// Pauses once, and never sleeps.  A tracked scope passes a trace point after
    /// each pauses_per_trace_point pauses.  From suspect_after_trace_points on, it
    /// traces the wait-for chain at most once for each
    /// confirm_after_trace_points.  The same cycle at two traces of this wait is a
    /// deadlock: it prints the cycle and aborts.
    void poll() noexcept {
        CRUCIBLE_SPIN_PAUSE;
        count_pauses_(::foundation::os::SpinPauses{std::uint32_t{1}});
    }

    /// Pauses once, or sleeps once after the spin of the wait.  The thread posts its outbox
    /// before each sleep (foundation/alloc/Outbox.h).  Only a sleep counts for the trace
    /// points, as the pauses that it stands for.
    template <::foundation::effects::CtxMayDoze Ctx>
    void poll(Ctx const& sleeps) noexcept {
        count_pauses_(doze_.step([&sleeps]() noexcept { return post_outbox_(sleeps); }));
    }

    /// The same for a wait whose peer notifies the word after each step that can
    /// end the wait (NapWord of foundation/os/WakeWord.h).  The sleep is a nap on
    /// the word, so the peer ends it at once.  A cause that notifies no word, such
    /// as a stop test or the report of a crash, reaches the waiting side at the end
    /// of a nap, which takes at most 16 milliseconds (Nap::longest()) and the delay
    /// of the kernel.  The caller calls end_on when its wait ends.
    template <::foundation::effects::CtxMayDoze Ctx>
    void poll_on(Ctx const& sleeps, ::foundation::os::NapWord const& word) noexcept {
        count_pauses_(doze_.step_on(word, [&sleeps]() noexcept { return post_outbox_(sleeps); }));
    }

    /// Ends a wait whose polls were on the word: takes the mark of the word back, and notes
    /// in the word whether the next wait should spin (Doze of foundation/os/WaitEngine.h).
    void end_on(::foundation::os::NapWord const& word) noexcept { doze_.end_on(word); }

    template <::foundation::effects::IsCtx Ctx>
        requires(!::foundation::effects::CtxMayDoze<Ctx>)
    void poll(Ctx const&) noexcept = delete(CRUCIBLE_WAIT_SLEEP_REFUSAL);
    template <::foundation::effects::IsCtx Ctx>
        requires(!::foundation::effects::CtxMayDoze<Ctx>)
    void poll_on(Ctx const&, ::foundation::os::NapWord const&) noexcept = delete(CRUCIBLE_WAIT_SLEEP_REFUSAL);

    /// The sleeps of this wait whose whole time passed, for a test.
    [[nodiscard]] std::uint32_t sleeps() const noexcept { return doze_.count_sleeps(); }

    /// The trace points that this wait passed.  A scope of no endpoint
    /// counts none.
    [[nodiscard]] std::uint64_t trace_points() const noexcept { return trace_points_; }

    /// The trace point of the last trace of this wait, or zero before its
    /// first trace.
    [[nodiscard]] std::uint64_t last_trace_point() const noexcept { return last_trace_point_; }
};

}  // namespace fixy::session::watch

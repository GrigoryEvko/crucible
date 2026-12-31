#pragma once

// The phase of a table that is filled, then sealed, then read with no lock.
//
// A registration writes the table.  After the seal, readers on other threads
// read the table with a plain load.  A registration mints its view first and
// writes later, and a seal on a different thread can land between the two.
// The view cannot see that seal.  A write that the phase did not admit again
// at the write itself would race every lock-free reader.
//
// One atomic word holds the phase, and each write runs inside a section that
// the phase admits:
//
//   Open       --writer enters (CAS, acq_rel)-->   Writing
//   Writing    --writer leaves (exchange, acq_rel)--> Open
//   Open       --seal (CAS, acq_rel)-->            Sealed
//   Open       --a fork begins (CAS, acq_rel)-->   HeldByFork
//   HeldByFork --the fork ends (exchange, acq_rel)--> Open
//
// The ordering argument, with acquire and release only:
//
//   1. Every transition is a read-modify-write of the one word, so all
//      transitions have one modification order.  A waiter also marks the word
//      with a compare-exchange before it sleeps, and the mark keeps the phase.
//   2. A writer changes the table only between its acquire CAS that leaves
//      Open and its exchange that returns to Open, which has release order.
//   3. The seal CAS reads Open.  That value is the initial value or the
//      exchange of the last writer, so every finished write happens before the
//      seal.
//   4. A reader that loads Sealed with acquire synchronizes with the release
//      half of the seal CAS, so it sees every write that the table got.
//   5. Sealed never returns to Open (a test context can reopen a table, see
//      reopen), so no CAS from Open succeeds after the seal and no write
//      starts.  A write that races the seal either finishes before the seal
//      or finds Sealed and writes nothing.
//
// A writer holds the section as a WriteSection of its table.  The claim door
// try_enter_write_section makes the acquire CAS, and the end of the section
// makes the exchange.  Each writer door of a table takes the section, so
// no write runs outside the section.  The section names its table type, so a
// section of one table type reaches no writer door of another type.  A
// section moves, and a move leaves the source with no binding.  The guard
// rule use-after-move refuses a use of a moved local section in the source,
// before any run, and the precondition of each writer door refuses a
// moved-from section that reaches the door by another route.
//
// The seal waits while a writer holds the section, and a writer waits while
// another writer holds it.  One registration is a bounded, short piece of
// work, so both waits spin first, for the time of a doze (DozeSpin of
// foundation/os/SleeperWait.h).  A writer that loses its core inside the section
// keeps it for much longer, and so does a fork, so a long wait sleeps on the phase
// (SleeperWord of foundation/os/SleeperWord.h).  The end of the section and the end
// of a fork are one exchange, and they make a wake only when a thread sleeps.  The
// wake goes to each sleeper, because the seal and the writers want the open table in
// turns.  Each wait has no exit while the holder of the section does not leave it,
// and a wait with no exit carries Div (foundation/effects/Effect.h).  So the seal
// takes a context that owns Div, and a writer takes one of two contexts:
//
//   - a context that owns Div, which waits while another writer holds the
//     section
//   - the context of a Vigil's producer claim (VigilFgCtx), which owns no
//     atom.  Each production registration comes from that thread, and the
//     claim lets one thread hold it at a time, so that writer meets no other
//     writer.  It takes the section with one compare-exchange.  A second writer
//     in the section ends the process.  Only a fork makes this writer wait, and
//     the fork gives the table back in its own process at its end.
//
// Fork
//   A child of a fork has only the thread that called fork.  A copy of a table
//   in the middle of a write would hold a half of the entry, and its section
//   would never end.  So the prepare hook of a fork takes each table of the
//   process from Open to HeldByFork, and it waits for a writer in the section.
//   The parent hook and the child hook give the table back.  A sealed table takes
//   no write, so the fork holds nothing there.  The hooks take the tables in one
//   order, and no writer holds the sections of two tables, so no wait closes a
//   circle.  A thread of the parent that sleeps on a held table leaves its mark in the
//   copy of the child.  The child hook takes the mark off with the hold, and its wake
//   finds nobody.  The start step registration_tables of foundation/StartOrder.h
//   registers the hooks (src/RegistrationTables.cpp).  So they stand before each
//   write, and a first write beside a fork is as safe as a later one.
//
//   The hooks have three limits:
//   - No code in a section forks, and no handler of a signal forks on a thread
//     that is in a section.  The prepare hook then waits for the section of its
//     own thread, and that wait has no end.
//   - A child of _Fork or of a raw clone runs no hook, so its tables can hold a
//     half of a write.  Such a child must start a program or exit with _exit, and
//     it must read and write no table.
//   - A thread can load the first library with these hooks while another thread is
//     in a fork.  That one fork does not know the hooks.
//
// After a failed compare-exchange, a wait only reads the phase, and it makes the
// next compare-exchange when no writer holds the section.  A compare-exchange that
// fails still takes the cache line, so waiters that try it at once delay the exchange
// of the writer that leaves the section.  ThreadSanitizer also takes a read lock for each
// acquire access and a write lock for that exchange, and its lock admits readers
// first.  The sleep of a long wait lets the writer get the write lock there.

#include <crucible/ForegroundCtx.h>
#include <fixy/Core.h>
#include <foundation/ChannelBinding.h>
#include <foundation/Linear.h>
#include <foundation/StartOrder.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/SleeperWord.h>

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible {

// A context that may wait with no exit: it owns Div.
template <class Ctx>
concept CtxMaySpinForSeal = ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Div>;

// A context that may enter the write section of a table: the context of a
// Vigil's producer claim, the one writer of the process, or a context that
// owns Div, which waits while another writer holds the section.
template <class Ctx>
concept CtxMayEnterWriteSection = std::same_as<std::remove_cvref_t<Ctx>, VigilFgCtx> || CtxMaySpinForSeal<Ctx>;

class RegistrationSeal;

// The write section of one table of the type Table, which one writer holds.
// The seal of the table makes a section only when its compare-exchange takes
// the phase from Open to Writing, so the writes through the section happen
// only on the thread that holds it, until the section ends.  The end of the
// section makes the exchange that gives the phase back to Open.  The
// section holds the binding of its seal, so a writer door of the table
// checks that the section names its own seal: two tables of one type have
// two seals.  A move gives the binding to the new section and leaves the
// source with no binding.  The end of a section with no binding stores
// nothing, and a writer door refuses it.  Only RegistrationSeal makes a
// section, so the class is closed, and the section is the proof of a writer
// door of a synchronized table (foundation/Transfer.h).
template <class Table>
class[[= ::foundation::linear::authority{}]] WriteSection {
public:
    WriteSection(WriteSection const&) = delete("a section is the one write section of its table");
    WriteSection& operator=(WriteSection const&) = delete("a section is the one write section of its table");
    WriteSection(WriteSection&&) noexcept = default;
    WriteSection& operator=(WriteSection&&) = delete("a section holds the write section of one seal for its life");

    ~WriteSection();

    // True when the section is the write section of seal.
    [[nodiscard]] bool names(RegistrationSeal const& seal) const noexcept;

private:
    explicit WriteSection(::foundation::ChannelBinding<RegistrationSeal> seal) noexcept : seal_{std::move(seal)} {}

    friend class RegistrationSeal;

    ::foundation::ChannelBinding<RegistrationSeal> seal_;
};

// The proof of a test that empties one table of the type Table and opens it
// again (the clear door of a table).  A sealed table gives no write section,
// so the clear takes this proof in place of a section.  The constructor takes
// the test context, which code that ships cannot mint.  A Test has no public
// constructor other than its copy and its move, so only a holder of the test
// context builds the proof, and the proof is a proof of the clear door of a
// synchronized table (foundation/Transfer.h).
template <class Table>
class[[= ::foundation::linear::authority{}]] TableReopen final {
public:
    explicit TableReopen(::foundation::effects::Test const& /*test*/) noexcept {}

    TableReopen(TableReopen const&) = delete("a proof of a reopen opens one table one time");
    TableReopen& operator=(TableReopen const&) = delete("a proof of a reopen opens one table one time");
    TableReopen(TableReopen&&) noexcept = default;
    TableReopen& operator=(TableReopen&&) = delete("a proof of a reopen opens one table one time");
    ~TableReopen() = default;
};

// The hooks of a fork for the tables of the process (the fork).  The bodies are in
// src/RegistrationTables.cpp, which names each table.
class TableForkHooks final {
public:
    TableForkHooks() = delete("the class holds the hooks of the process and has no object");

private:
    // The start step registration_tables: registers the hooks with the fork door.  The
    // attribute stands on this first declaration, because GCC drops the priority of an
    // attribute on a later one.
    [[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::registration_tables))]] static void
    register_at_start_() noexcept;

    static void hold_tables_() noexcept;
    static void give_tables_() noexcept;
};

// The key of the two doors of a table for a fork.  Only the hooks build it.
class [[nodiscard]] TableForkKey final {
    friend class TableForkHooks;

    constexpr TableForkKey() noexcept {}

public:
    TableForkKey(TableForkKey const&) = delete("only the hooks of a fork hold a table over it");
    TableForkKey& operator=(TableForkKey const&) = delete("only the hooks of a fork hold a table over it");
    ~TableForkKey() = default;
};

class RegistrationSeal {
public:
    RegistrationSeal() = default;

    RegistrationSeal(const RegistrationSeal&) = delete("the phase word is the identity of one table");
    RegistrationSeal& operator=(const RegistrationSeal&) = delete("the phase word is the identity of one table");
    RegistrationSeal(RegistrationSeal&&) = delete("the phase word is the identity of one table");
    RegistrationSeal& operator=(RegistrationSeal&&) = delete("the phase word is the identity of one table");

    // Takes the write section of the table of the type Table that holds this
    // seal, or gives no value when the table is sealed.  The context of the
    // writer picks the entry: one compare-exchange for the writer of a
    // Vigil's producer claim, and a wait for a context that owns Div.
    template <class Table, typename Ctx>
        requires CtxMayEnterWriteSection<Ctx>
    [[nodiscard]] ::fixy::Option<WriteSection<Table>> try_enter_write_section(Ctx const& /*ctx*/) noexcept {
        bool is_open = false;
        if constexpr (std::same_as<Ctx, VigilFgCtx>) {
            is_open = enter_sole_writer_();
        } else {
            is_open = enter_writer_();
        }
        if (!is_open) return ::fixy::none;
        return ::fixy::Option<WriteSection<Table>>::some(WriteSection<Table>{
            ::foundation::ChannelBinding<RegistrationSeal>{*this, ::foundation::BindingKey<RegistrationSeal>{}}});
    }

    // Seals the table.  Waits for a writer that holds the section, and seals
    // one time: a second call finds Sealed and returns.  The wait has no
    // exit while the writer stays in the section, so the context owns Div.
    template <typename Ctx>
        requires CtxMaySpinForSeal<Ctx>
    void seal(Ctx const& /*ctx*/) noexcept {
        static_cast<void>(swap_after_the_holder_(Phase::Sealed));
    }

    // Takes the table for the time of a fork, on the thread that forks (the fork).  Waits
    // for a writer that holds the section, and for a second fork of a different thread.
    // Holds nothing when the table is sealed.
    void hold_for_fork(TableForkKey const& /*key*/) noexcept {
        static_cast<void>(swap_after_the_holder_(Phase::HeldByFork));
    }

    // Ends the hold of the fork, in the parent and in the child, and wakes each thread that
    // sleeps on it.  Only the thread of the fork calls it, so a phase other than HeldByFork
    // is the one of a sealed table.
    void give_after_fork(TableForkKey const& /*key*/) noexcept {
        if (phase_.load_acquire() == Phase::HeldByFork) phase_.change_to<Phase::Open>();
    }

    // Not constexpr: the acquire load of the word is not constexpr, so no constant
    // evaluation can read the phase.
    [[nodiscard]] bool is_sealed() const noexcept { return phase_.holds<Phase::Sealed>(); }

    // Returns a sealed table to the open phase.  Only a test reuses one
    // table across cases, so this takes the proof of a reopen, which only
    // the test context builds.  The caller makes sure that no writer and no
    // reader uses the table at the same time.
    template <class Table>
    void reopen(TableReopen<Table> const& /*reopen*/) noexcept {
        phase_.restart(Phase::Open);
    }

private:
    // The holder of a table ends the two phases on which threads wait: a writer in the
    // section, or a fork.
    enum class Phase : std::uint32_t {
        Open[[= ::foundation::os::ends_waits{}]],
        Writing[[= ::foundation::os::waited_on{}]],
        Sealed[[= ::foundation::os::ends_waits{}]],
        HeldByFork[[= ::foundation::os::waited_on{}]],
    };

    template <class Table>
    friend class WriteSection;

    // Makes the exchange from Open to next, and waits while a writer or a fork holds
    // the table.  Gives Open when the exchange took place, and Sealed for a sealed
    // table.  Each of its callers can sleep in a long wait: it has a context that owns
    // Div, or it is the prepare hook of a fork.  Complexity: the wait for each holder
    // that comes before.  The body and the one of the next wait are in
    // src/RegistrationTables.cpp.
    [[nodiscard]] Phase swap_after_the_holder_(Phase next) noexcept;

    // Waits until no fork holds the table.  The wait can sleep, because the kernel stops
    // the page faults of the process during a fork, so the writer has no fast path then.
    CRUCIBLE_COLD void wait_for_the_fork_() noexcept;

    // Takes the section for the one writer of the process, with one
    // compare-exchange.  Returns false when the table is sealed.  A seal can
    // land between the mint of the view and this call, and the exchange then
    // reads Sealed.  Another writer in the section breaks the claim of one
    // writer, so it ends the process.  A fork of another thread holds the table for
    // its own time, and the writer waits for its end.
    [[nodiscard]] bool enter_sole_writer_() noexcept {
        Phase observed = phase_.swap_from<Phase::Open>(Phase::Writing);
        while (observed == Phase::HeldByFork) [[unlikely]] {
            wait_for_the_fork_();
            observed = phase_.swap_from<Phase::Open>(Phase::Writing);
        }
        if (observed == Phase::Writing) [[unlikely]] {
            ::fixy::fatal("two writers entered the write section of a table, but the writer of a Vigil's "
                          "producer claim is the one writer of the process.  A writer on another thread takes a "
                          "context that owns Div.");
        }
        return observed == Phase::Open;
    }

    // Takes the section, and waits while another writer or a fork holds the table.
    // Returns false when the table is sealed.
    [[nodiscard]] bool enter_writer_() noexcept { return swap_after_the_holder_(Phase::Writing) == Phase::Open; }

    // Gives the section back, with release order for the last write, and wakes each thread
    // that sleeps on it.
    void leave_section_() noexcept { phase_.change_to<Phase::Open>(); }

    // The identity of this seal, which a section compares with the identity
    // of its binding.
    [[nodiscard]] ::foundation::ChannelIdentity<RegistrationSeal> identity_() const noexcept {
        return ::foundation::ChannelIdentity<RegistrationSeal>{this};
    }

    ::foundation::os::SleeperWord<Phase> phase_{Phase::Open};
};

template <class Table>
WriteSection<Table>::~WriteSection() {
    if (seal_.is_bound()) seal_->leave_section_();
}

template <class Table>
bool WriteSection<Table>::names(RegistrationSeal const& seal) const noexcept {
    return seal_.identity() == seal.identity_();
}

}  // namespace crucible

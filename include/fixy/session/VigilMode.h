#pragma once

// The Vigil runtime's mode, as a session an observer drives over the cell
// of fixy/session/VigilModeCell.h.
//
// The mode machinery sits outside the class that owns the Vigil
// runtime, so that observing a mode costs nothing but this header.
// Nested in that class the names would read more naturally, which is
// the alternative rejected here: the returned handle type would then be
// a nested type, and every consumer of the mode bridge would compile
// the whole runtime hub and its dependency closure to name it.

#include <fixy/session/MachineBridge.h>
#include <fixy/session/VigilModeCell.h>

#include <foundation/ByteSeal.h>
#include <foundation/diag/FailClosed.h>

#include <concepts>
#include <type_traits>
#include <utility>

namespace fixy::session::vigil_mode {

// A mode as a type, so the legal transitions can be a fail-closed
// relation rather than a hand-written disjunction.  A disjunction such as
//
//     (from == RECORDING && to == COMPILED) || (from == COMPILED && to == RECORDING)
//
// is closed but not enumerable: a reader cannot ask it what it admits,
// and a fourth Mode is silently absent from every clause of it rather
// than visibly missing an edge.
template <Mode M>
struct mode_tag {
    static constexpr Mode value = M;
};

// The relation.  Every legal mode transition in the tree is one line
// here, and a grep for `edge<mode_tag` finds all of them.  DIVERGED
// appears in neither direction because it is a replay status rather
// than a persistent mode — that is now a fact about this namespace's
// contents instead of an omission from a boolean expression.
namespace admitted_mode_transitions {

inline constexpr ::foundation::fail_closed::edge<mode_tag<Mode::RECORDING>, mode_tag<Mode::COMPILED>>
    recording_to_compiled{};

inline constexpr ::foundation::fail_closed::edge<mode_tag<Mode::COMPILED>, mode_tag<Mode::RECORDING>>
    compiled_to_recording{};

// Every read counts the members against this seal, so a member that
// another file adds stops the build rather than widening the relation.
inline constexpr ::foundation::fail_closed::seal sealed{.members = 2};
}  // namespace admitted_mode_transitions

template <Mode From, Mode To>
inline constexpr bool mode_transition_allowed_v =
    ::foundation::fail_closed::Admitted<^^admitted_mode_transitions, mode_tag<From>, mode_tag<To>>;

namespace detail {

// The class of the edge From -> To.  The static_assert is what a caller
// sees when it names a pair that the relation does not admit.
template <Mode From, Mode To>
struct mode_transition {
    static_assert(mode_transition_allowed_v<From, To>,
                  "fixy::session::diagnostic [VigilModeBridge_IllegalTransition]: the persistent Vigil mode "
                  "transitions are RECORDING -> COMPILED and COMPILED -> RECORDING, and they are declared as "
                  "edges in fixy::session::vigil_mode::admitted_mode_transitions.  DIVERGED is a replay status "
                  "rather than a persistent mode, so it is neither a source nor a target.  Adding a transition "
                  "means declaring its edge in that namespace, which is also what makes it greppable.");
    using type = std::conditional_t<From == Mode::RECORDING, ModeRecordingToCompiled, ModeCompiledToRecording>;
    static_assert(!mode_transition_allowed_v<From, To> || (type::from == From && type::to == To),
                  "each admitted edge of admitted_mode_transitions has its own transition class");
};

}  // namespace detail

template <Mode From, Mode To>
using ModeTransition = typename detail::mode_transition<From, To>::type;

// The Resource of a session over the mode cell: the cell, and the writer
// that its owner lends for the span of the session.  mint_vigil_mode_bridge
// builds one, and the close of the session gives it back.  It is move-only,
// so it is an owned SessionResource, and the writer in it has one holder.
// The constructor takes the writer, so a lease gives nothing that the writer
// does not give.
//
// A session that detaches drops its lease, and the writer goes with it.  The
// cell then has no writer for the rest of its life, and each write of the
// owner ends the process.  A session that must stop before its end calls
// detach_with_resource() of its handle.  The call gives the lease back, and
// return_writer() of the lease gives the writer back.
class [[nodiscard]] ModeLease {
    ModeCell* cell_ = nullptr;
    ModeWriter writer_;
    [[no_unique_address]] MoveOnlyResource move_only_{};
    // No byte route builds a lease, so no lease reaches a cell with no
    // writer in it.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    // A session over the lease moves the cell and no peer, so each choice
    // puts no label (Local choices in fixy/session/Handle.h).
    static constexpr Network session_network = Network::Local;
    static constexpr SessionReach session_reach = SessionReach::Local;

    // Lends `writer` with the cell that it writes.  The cell checks the id of
    // the writer at each write.
    ModeLease(ModeCell& cell, ModeWriter&& writer) noexcept : cell_{&cell}, writer_{std::move(writer)} {}

    [[nodiscard]] Mode load() const noexcept { return cell_->load(); }

    // The transport of a Send step of the mode protocol: the edge of the
    // transition, written with the lent writer.  The answer is always true,
    // and a cell that is not at the source of the edge ends the process with
    // VigilModeBridge_Edge_Not_At_Source.
    bool publish_from_session(ModeRecordingToCompiled) const noexcept {
        return cell_->take_edge(writer_, Mode::RECORDING, Mode::COMPILED);
    }

    bool publish_from_session(ModeCompiledToRecording) const noexcept {
        return cell_->take_edge(writer_, Mode::COMPILED, Mode::RECORDING);
    }

    // Ends the lease, and gives the writer back to the owner.
    [[nodiscard]] ModeWriter return_writer() && noexcept { return std::move(writer_); }
};

// The observer drives this protocol, not the thread that owns the cell.
// It reads the current mode, selects a branch, and either performs one
// typed transition or ends.
using ModeProtocol =
    Loop<Select<Send<ModeRecordingToCompiled, Continue>, Send<ModeCompiledToRecording, Continue>, End>>;

// The handle holds a ModeLease: the cell, and the one writer of the cell
// that its owner lends for the span of the session.  The transport that a
// Send branch needs is publish_from_session of the lease, which writes the
// edge with that writer.  The close of the session gives the lease back,
// and return_writer() of the lease gives the writer back to the owner.  So
// the cell has one writer at each time: the owner, or the session.  The
// check file of this header checks the Resource type.
//
// Observing the mode does not need a handle and stays const: that is
// atomic_machine_state(cell), which takes a const reference.
//
// The alias is a template, so that only a translation unit that names the
// handle opens the protocol to compute its first type.
template <class Lease = ModeLease>
using ModeSessionHandle = ::fixy::session::detail::first_handle_t<ModeProtocol, Lease, DefaultAbandonmentPolicy>;

// The factory is a constrained template rather than a plain function
// taking the cell directly.  The concept pins the parameter to exactly
// this cell, so a call with some other atomic cell fails at the concept
// by name instead of as a substitution failure deep inside the
// substrate.  It also asks the gate of mint_session of the context over
// the lease.

template <class Ctx, class Cell>
concept CtxFitsVigilModeBridge =
    std::same_as<std::remove_cvref_t<Cell>, ModeCell> && CtxFitsSession<Ctx, ModeProtocol, ModeLease>;

// Opens a session over the cell with the writer that the owner lends.  The
// cell checks the id of the writer at each write, so a writer of a
// different cell ends the process at the first edge.
template <class Ctx, class Cell>
    requires CtxFitsVigilModeBridge<Ctx, Cell>
[[nodiscard]] ModeSessionHandle<> mint_vigil_mode_bridge(Ctx const& ctx, Cell& cell, ModeWriter writer) noexcept {
    return mint_session<ModeProtocol, DefaultAbandonmentPolicy, Ctx, ModeLease>(ctx,
                                                                                ModeLease{cell, std::move(writer)});
}

}  // namespace fixy::session::vigil_mode

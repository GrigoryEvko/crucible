#pragma once

// State leases over the records of a record table, which live in place (the
// leases).
//
//   StateList<Start, States...>    the states of a lease tag.  Start is the
//                                  state of a record that no lease holds
//   Edge<From, To, Proofs...>      one admitted edge: a lease of From becomes
//                                  a lease of To, and the edge takes one
//                                  value of each proof type
//   EdgeList<Edges...>             the edges of a lease tag
//   LeaseTag<Tag>                  a tag with the member aliases states and
//                                  edges
//   LeaseCell<Tag>                 the state word of a record: its generation
//                                  and its state in one atomic word
//   LeasedRecord<T, Tag>           a record whose state() gives its cell
//   RecordLease<T, Tag, State>     the linear lease of one life of a record in
//                                  State
//   mint_record_lease<State>(key, view, built)
//                                  the first edge of a life, from Start
//   std::move(lease).to<Next>(proofs...)
//                                  an admitted edge to a state that a lease
//                                  holds
//   std::move(lease).end(proofs...)
//                                  the admitted edge back to Start, which ends
//                                  the life: the drop door of a life
//   std::move(lease).park(key)     leaves the lease in its record, with no
//                                  holder: the drop door of a holder
//   resume_record_lease<State>(key, view, built)
//                                  the lease that waits parked in the record
//
// States and edges
//   The tag of a record table names the states of its records in the member
//   alias states and the admitted edges in the member alias edges.  A class
//   cannot be opened again after its definition, so the two lists are closed
//   by construction, as a sealed relation of foundation/diag/FailClosed.h is,
//   with no walk of a namespace and no header above the engine: a door of
//   the engine reads them.  Each state appears once in its list, and each
//   edge goes from a state of the list to a state of the list (LeaseTag).
//   A proof is a witness, such as a value of a census, and no proof is
//   linear: the edge drops its proofs, and it ends no resource in silence.
//   Each edge door takes the proofs of its Edge entry by value, so an edge
//   that the list lacks, or an edge with the wrong proofs, does not compile
//   (neg_alloc_record_lease_edge_not_listed).  A life starts only through an
//   edge from Start (neg_alloc_record_lease_mint_past_the_start_edges).
//
// Lives
//   A lease names one life of one record: the view of its table, the Built of
//   the record and the generation of the life.  It does not hold the record.
//   The mint starts a life from Start, and end() closes it: the generation
//   steps and the state goes back to Start.  A lease is linear: each edge
//   takes it by move and gives the lease of the next state, end() and park()
//   are its two drop doors, and it does not copy
//   (neg_alloc_record_lease_copied).  So one lease holds each life.  The
//   lease carries its view, and no door takes a lease with another view, so
//   no lease reaches a record of another table of the same type.
//
// Parked leases
//   A parked lease is the one form in which a record holds a state with no
//   holder, such as a chunk that its owner heap keeps by its address alone,
//   or a record on a lock-free stack.  park() leaves the state and the
//   generation in the record and ends the value.  resume_record_lease gives
//   the lease again from the record: it reads the word, and a record in
//   another state ends the process.  Both doors take the key, so only the
//   base parks a lease.  A resume writes nothing, so a second resume of one
//   parked lease gives a second value, and the edge of the later value finds
//   the word that the first one wrote and ends the process.
//
// State word
//   The record holds its generation and its state in one atomic word of 64
//   bits, the generation in the high half.  Each edge is one compare-and-swap
//   of the pair, from (generation, From) to (generation, To), with acquire
//   and release.  So no new life of the record between a check and a swap
//   passes the edge.  A word that differs ends the process: some door wrote
//   the state behind the lease, or a mint found a record that a lease holds.
//   The cell gives live_generation(), so a leased record counts its lives
//   for the CheckedBuilt of foundation/alloc/Records.h too.  The generation
//   is 32 bits and wraps.  Only the edges of the leases write the word.
//
// Threads
//   The lease states by_arguments<2>{} of foundation/Transfer.h: it crosses
//   threads as its State does.  A state tag that a purge thread takes states
//   sendable{}, and a state that stays on the thread of its owner states
//   not_sendable{}.  A Built alone does not cross threads, but the Built in
//   a lease reaches its record only after the compare-and-swap of an edge,
//   whose acquire and release order the two threads.
//
// This header is in the layer F0_primitives of utils/rule-table.txt, beside
// foundation/alloc/Records.h, so the records of a window hold its cells.

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Records.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// The states of a lease tag.  Start is the state of a record that no lease
// holds, the state of a fresh record and of a record after the end of a life.
template <class Start, class... States>
struct StateList final : ::foundation::NoObject<StateList<Start, States...>> {
    using start = Start;
};

// One admitted edge: a lease of From becomes a lease of To, and the edge
// takes one value of each proof type.
template <class From, class To, class... Proofs>
struct Edge final : ::foundation::NoObject<Edge<From, To, Proofs...>> {};

// The edges of a lease tag.
template <class... Edges>
struct EdgeList final : ::foundation::NoObject<EdgeList<Edges...>> {};

namespace detail {

// The count of the states of the pack that are State.  Complexity: one
// instantiation for each state of the pack, at compile time.
template <class State, class... States>
inline constexpr std::size_t state_count_v =
    (std::size_t{0} + ... + (std::is_same_v<State, States> ? std::size_t{1} : std::size_t{0}));

// The position of State in the pack, or the size of the pack when the pack
// lacks it.
template <class State, class... States>
consteval std::size_t state_position_of() noexcept {
    std::size_t position = 0;
    bool is_found = false;
    ((is_found = is_found || std::is_same_v<State, States>, position += is_found ? std::size_t{0} : std::size_t{1}),
     ...);
    return position;
}

// The facts of a state list: each state appears once, the states that it
// names, and the position of each.
template <class List>
struct state_list_traits {
    static constexpr bool is_list = false;
    static constexpr bool has_distinct_states = false;
    template <class State>
    static constexpr bool names = false;
};
template <class Start, class... States>
struct state_list_traits<StateList<Start, States...>> {
    static constexpr bool is_list = true;
    static constexpr bool has_distinct_states =
        ((state_count_v<Start, Start, States...> == 1) && ... && (state_count_v<States, Start, States...> == 1));
    template <class State>
    static constexpr bool names = state_count_v<State, Start, States...> == 1;
    template <class State>
    static constexpr std::size_t position_of = state_position_of<State, Start, States...>();
};

// True when the edge goes from a state of the list to a state of the list,
// and no proof of the edge is linear.  A proof is a witness that the edge
// reads and drops, such as a value of a census.  A linear value holds a
// resource, and an edge does not end a resource in silence.
template <class States, class EdgeType>
struct edge_fits_states : std::false_type {};
template <class States, class From, class To, class... Proofs>
struct edge_fits_states<States, Edge<From, To, Proofs...>>
    : std::bool_constant<States::template names<From> && States::template names<To>
                         && (!::foundation::linear::is_linear_v<Proofs> && ...)> {};

// True when the list is an edge list whose each edge fits the state list.
template <class States, class List>
struct edges_fit_states : std::false_type {};
template <class States, class... Edges>
struct edges_fit_states<States, EdgeList<Edges...>>
    : std::bool_constant<(edge_fits_states<States, Edges>::value && ...)> {};

// True when the edge list holds Edge<From, To, Proofs...>.
template <class List, class From, class To, class... Proofs>
struct holds_edge : std::false_type {};
template <class... Edges, class From, class To, class... Proofs>
struct holds_edge<EdgeList<Edges...>, From, To, Proofs...>
    : std::bool_constant<(std::is_same_v<Edges, Edge<From, To, Proofs...>> || ...)> {};

}  // namespace detail

// A tag with the member aliases states and edges: a state list whose each
// state appears once, and an edge list whose each edge goes from a state of
// the list to a state of the list and takes no linear proof.
template <class Tag>
concept LeaseTag =
    requires {
        typename Tag::states;
        typename Tag::edges;
    } && detail::state_list_traits<typename Tag::states>::is_list
    && detail::state_list_traits<typename Tag::states>::has_distinct_states
    && detail::edges_fit_states<detail::state_list_traits<typename Tag::states>, typename Tag::edges>::value;

// The state of a record that no lease holds.
template <LeaseTag Tag>
using lease_start_t = typename Tag::states::start;

// True when the states of the tag name the state.
template <LeaseTag Tag, class State>
inline constexpr bool is_lease_state_v = detail::state_list_traits<typename Tag::states>::template names<State>;

// True when the edges of the tag admit the edge with exactly those proofs.
template <LeaseTag Tag, class From, class To, class... Proofs>
inline constexpr bool is_lease_edge_v = detail::holds_edge<typename Tag::edges, From, To, Proofs...>::value;

// The generation and the state of a record in one word (the state word).
class LeaseWord final {
public:
    constexpr LeaseWord() noexcept = default;

    [[nodiscard]] static constexpr LeaseWord of(LiveGeneration generation, std::uint32_t state) noexcept {
        return LeaseWord{(std::uint64_t{generation.raw()} << 32) | std::uint64_t{state}};
    }

    [[nodiscard]] constexpr LiveGeneration generation() const noexcept {
        return LiveGeneration{::foundation::core::wrapping_narrow<std::uint32_t>(word_ >> 32)};
    }
    [[nodiscard]] constexpr std::uint32_t state() const noexcept {
        return ::foundation::core::wrapping_narrow<std::uint32_t>(word_);
    }

    [[nodiscard]] friend constexpr bool operator==(LeaseWord left, LeaseWord right) noexcept {
        return left.word_ == right.word_;
    }

private:
    constexpr explicit LeaseWord(std::uint64_t word) noexcept : word_{word} {}

    std::uint64_t word_ = 0;
};

template <class T, class Tag, class State>
class RecordLease;

namespace detail {

// The key of the mint of a lease (the lives).  Its constructors are
// user-provided, so no bit_cast builds one, and the rule owners admits a use
// of it only at the start of a life of a record, and in the test of this
// header.
class RecordLeaseKey final {
public:
    constexpr RecordLeaseKey() noexcept {}
    constexpr RecordLeaseKey(RecordLeaseKey const& /*other*/) noexcept {}
    RecordLeaseKey& operator=(RecordLeaseKey const&) = delete("a key lives for one call of a door");
};

// The one writer of the word of a cell: the edges of the leases.
struct LeaseCellDoor;

// The position of a state of the tag as the word of the state.
template <class Tag, class State>
inline constexpr std::uint32_t state_word_v = ::foundation::core::wrapping_narrow<std::uint32_t>(
    state_list_traits<typename Tag::states>::template position_of<State>);

}  // namespace detail

// The state word of a record (the state word).  It starts at the generation
// zero and the state Start.  Only the edges of the leases write it.
template <LeaseTag Tag>
class LeaseCell final {
public:
    constexpr LeaseCell() noexcept = default;
    LeaseCell(LeaseCell const&) = delete("a cell is the state word of one record in place");
    LeaseCell& operator=(LeaseCell const&) = delete("a cell is the state word of one record in place");

    // The generation of the life, for CountsLives of foundation/alloc/
    // Records.h.  One acquire load.
    [[nodiscard]] LiveGeneration live_generation() const noexcept { return word_.load_acquire().generation(); }

    // True when the record is in the state, with acquire order.  A read for a
    // census and a test: no edge reads it, so it proves nothing to an edge.
    template <class State>
        requires is_lease_state_v<Tag, State>
    [[nodiscard]] bool is_in() const noexcept {
        return word_.load_acquire().state() == detail::state_word_v<Tag, State>;
    }

private:
    friend struct detail::LeaseCellDoor;

    ::foundation::core::Atomic<LeaseWord> word_{LeaseWord{}};
};

// A record whose state() gives its state word.  The name state is an
// accessor of the rule escape-doors, so a record hands out the reference to
// its cell through a getter of a part of itself, and the cell gives no door
// that writes it.
template <class T, class Tag>
concept LeasedRecord = LeaseTag<Tag> && requires(T& record) {
    { record.state() } noexcept -> std::same_as<LeaseCell<Tag>&>;
};

namespace detail {

[[noreturn]] CRUCIBLE_COLD inline void die_lease_disagrees() noexcept {
    ::foundation::core::fatal("the state word of a record holds another state or another life than its lease: a door "
                              "wrote the state behind the lease");
}

[[noreturn]] CRUCIBLE_COLD inline void die_lease_not_parked() noexcept {
    ::foundation::core::fatal("the state word of a record holds another state than the parked lease that a resume "
                              "names: no lease of that state waits in the record");
}

struct LeaseCellDoor final : ::foundation::NoObject<LeaseCellDoor> {
    // One compare-and-swap of the word of the cell from expected to next.
    // A word that differs ends the process.
    template <class Tag>
    static void swap(LeaseCell<Tag>& cell, LeaseWord expected, LeaseWord next) noexcept {
        bool const is_swapped = cell.word_.cas_acq_rel(expected, next).is_ok();
        if (!is_swapped) [[unlikely]] {
            die_lease_disagrees();
        }
    }

    // The word of the cell, with acquire order.
    template <class Tag>
    [[nodiscard]] static LeaseWord read(LeaseCell<Tag> const& cell) noexcept {
        return cell.word_.load_acquire();
    }
};

}  // namespace detail

// The lease of a record in State, for the first edge of a life (the mint).
template <class State, class T, class Tag>
concept MintsRecordLease =
    LeasedRecord<T, Tag> && is_lease_state_v<Tag, State> && (!std::is_same_v<State, lease_start_t<Tag>>)
    && is_lease_edge_v<Tag, lease_start_t<Tag>, State>;

// The lease of a record in State, which a lease of the state parked (the
// parked leases).  No lease holds Start, so none parks in it.
template <class State, class T, class Tag>
concept ResumesRecordLease =
    LeasedRecord<T, Tag> && is_lease_state_v<Tag, State> && (!std::is_same_v<State, lease_start_t<Tag>>);

// The lease of one life of a record in State (the lives).
template <class T, class Tag, class State>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::transfer::by_arguments<2>{}]]
    RecordLease final {
public:
    RecordLease(RecordLease const&) = delete("a lease is the one name of a life: a copy would take an edge two times");
    RecordLease& operator=(RecordLease const&) = delete("a lease is the one name of a life");
    constexpr RecordLease(RecordLease&&) noexcept = default;
    RecordLease& operator=(RecordLease&&) = delete("a lease names one life for its time");
    ~RecordLease() = default;

    // The record of the lease.
    [[nodiscard]] Built<T, Tag> built() const noexcept { return built_; }

    // The generation of the life of the lease.
    [[nodiscard]] LiveGeneration generation() const noexcept { return generation_; }

    // The admitted edge to Next, a state that a lease holds: one
    // compare-and-swap of the word of the record from (generation, State) to
    // (generation, Next).  The edge takes the proofs of its Edge entry.
    // Complexity: O(1).
    template <class Next, class... Proofs>
        requires is_lease_edge_v<Tag, State, Next, Proofs...> && (!std::is_same_v<Next, lease_start_t<Tag>>)
    [[nodiscard]] RecordLease<T, Tag, Next> to(Proofs... proofs) && noexcept {
        (static_cast<void>(proofs), ...);
        detail::LeaseCellDoor::swap(cell_(), LeaseWord::of(generation_, detail::state_word_v<Tag, State>),
                                    LeaseWord::of(generation_, detail::state_word_v<Tag, Next>));
        return RecordLease<T, Tag, Next>{view_, built_, generation_};
    }

    // The admitted edge back to Start, which ends the life: the generation
    // steps and the record holds no lease.  The drop door of a life.
    // Complexity: O(1).
    template <class... Proofs>
        requires is_lease_edge_v<Tag, State, lease_start_t<Tag>, Proofs...>
    [[= ::foundation::linear::drop_door{}]] void end(Proofs... proofs) && noexcept {
        (static_cast<void>(proofs), ...);
        detail::LeaseCellDoor::swap(
            cell_(), LeaseWord::of(generation_, detail::state_word_v<Tag, State>),
            LeaseWord::of(next_generation(generation_), detail::state_word_v<Tag, lease_start_t<Tag>>));
    }

    // Parks the lease in its record (the parked leases): the record keeps
    // the state and the generation of the lease, and no value holds the
    // lease until resume_record_lease gives it again.  It writes nothing.
    // The drop door of a holder, behind the key.  Complexity: O(1).
    [[= ::foundation::linear::drop_door{}]] void park(detail::RecordLeaseKey /*key*/) && noexcept {}

private:
    template <class, class, class>
    friend class RecordLease;
    template <class MintState, class MintT, class MintTag>
        requires MintsRecordLease<MintState, MintT, MintTag>
    friend RecordLease<MintT, MintTag, MintState> mint_record_lease(detail::RecordLeaseKey key,
                                                                    RecordView<MintT, MintTag> view,
                                                                    Built<MintT, MintTag> built) noexcept;
    template <class ResumeState, class ResumeT, class ResumeTag>
        requires ResumesRecordLease<ResumeState, ResumeT, ResumeTag>
    friend RecordLease<ResumeT, ResumeTag, ResumeState> resume_record_lease(detail::RecordLeaseKey key,
                                                                            RecordView<ResumeT, ResumeTag> view,
                                                                            Built<ResumeT, ResumeTag> built) noexcept;

    constexpr RecordLease(RecordView<T, Tag> view, Built<T, Tag> built, LiveGeneration generation) noexcept
        : view_{view}, built_{built}, generation_{generation} {}

    // The cell of the record.  The deduced type names LeaseCell<Tag> only at
    // a call, so the class of each tag stays complete, for the witness row of
    // utils/rule-table.txt.
    [[nodiscard]] auto& cell_() const noexcept { return (*view_.at(built_)).state(); }

    // The view and the Built each hold a byte seal, so the lease is sealed
    // through them, and a seal of its own would add a byte.
    RecordView<T, Tag> view_{};
    Built<T, Tag> built_;
    LiveGeneration generation_{};
};

// The first edge of a life of the record: from Start to State, with the
// generation that the record holds (the mint).  A record that a lease holds
// ends the process.  Complexity: O(1), one load and one compare-and-swap.
template <class State, class T, class Tag>
    requires MintsRecordLease<State, T, Tag>
[[nodiscard]] RecordLease<T, Tag, State> mint_record_lease(detail::RecordLeaseKey /*key*/, RecordView<T, Tag> view,
                                                           Built<T, Tag> built) noexcept {
    LeaseCell<Tag>& cell = (*view.at(built)).state();
    LiveGeneration const generation = detail::LeaseCellDoor::read(cell).generation();
    detail::LeaseCellDoor::swap(cell, LeaseWord::of(generation, detail::state_word_v<Tag, lease_start_t<Tag>>),
                                LeaseWord::of(generation, detail::state_word_v<Tag, State>));
    return RecordLease<T, Tag, State>{view, built, generation};
}

// The lease that the record holds parked in State, at the generation that
// the record holds (the parked leases).  A record in another state ends the
// process.  It writes nothing: the next edge of the lease swaps the word, so
// a second resume of one parked lease ends the process at the edge of the
// later of the two.  Complexity: O(1), one load.
template <class State, class T, class Tag>
    requires ResumesRecordLease<State, T, Tag>
[[nodiscard]] RecordLease<T, Tag, State> resume_record_lease(detail::RecordLeaseKey /*key*/, RecordView<T, Tag> view,
                                                             Built<T, Tag> built) noexcept {
    LeaseWord const word = detail::LeaseCellDoor::read((*view.at(built)).state());
    if (word.state() != detail::state_word_v<Tag, State>) [[unlikely]] {
        detail::die_lease_not_parked();
    }
    return RecordLease<T, Tag, State>{view, built, word.generation()};
}

}  // namespace foundation::alloc

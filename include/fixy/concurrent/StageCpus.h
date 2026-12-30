#pragma once

// The CPUs of the stages of a threaded pipeline run.
//
// A threaded run claims one CPU of the mask of the caller for each stage.
// The pipeline pins the thread of the stage to that CPU when the deployment
// reserves the CPU for the process, so a stage that spins keeps a CPU of its
// own.  Else the stage begins on the CPUs near that CPU, such as its L3 group,
// and it keeps the CPUs of the node (StageMasks).  So the stages of two processes
// do not pile onto one CPU while the mask of the caller holds a second one
// (place_stages of fixy/concurrent/Pipeline.h).
//
// Order of the candidates
//     The candidates of a run are the CPUs of the mask, in the order of the
//     cache clusters of the host.  Each cluster that holds a CPU of a thread
//     near the run, such as the producer that feeds it, comes first, so the
//     stages and that thread share one last-level cache.  Then come the other
//     clusters on the NUMA nodes of those threads, and the CPUs of those nodes
//     that no cluster names.  Then the cluster
//     with the most CPUs of the mask comes first, so the stages of a small
//     run share one last-level cache.
//     The other clusters come next, by the same count, and a tie keeps the
//     order of the topology.  Each CPU of the mask that no cluster names comes
//     last, in increasing order.  A CPU id past AffinityMask::kMaxCore is no
//     candidate.
//
// Claims
//     Each stage claims its CPU in a table of claimed CPUs.  The claims of one
//     run are a StageCpuClaim, the one owner of those CPUs, and its end gives
//     each CPU back.  The run ends it after its join.  No other code gives a
//     CPU back, so no run gives back a CPU that it did not claim, or a CPU two
//     times.  A stage takes the first candidate that no live stage holds.  So
//     two stages never share a pinned CPU, in one run or in two runs at the
//     same time.  A stage with no free candidate gets no CPU: it runs unpinned
//     and keeps the mask of the caller, and the scheduler places it.
//
//     A claim is an acquire-release fetch-or on the word of its CPU, and a
//     give-back is an acquire-release fetch-and.  A claim that takes a CPU
//     thus sees each write of the run that gave the CPU back.
//
// Other claims
//     The same table holds the CPUs of the other pinned threads: the workers
//     of a pool and the threads that spin.  CpuClaims::claim_each claims
//     them, and the CpuSetClaim that it gives is their one owner.  The threads
//     of run_joined that talk claim a core each too, and they keep a wider mask
//     (fixy/concurrent/ThreadPlaces.h).  A claimer
//     reads claimed() first and takes no core that holds a claimed CPU
//     (one_cpu_of_each_free_core of fixy/os/Topology.h), so no two pinned
//     threads share the two SMT siblings of one core.  Two claimers that read
//     claimed() at the same time can still take the two siblings of one core:
//     the bit of a claim names one CPU, not its core.
//
// Table of the process
//     process_cpu_claims() gives the one table of the process, a
//     ProcessCpuClaims with a brand of its own.  The
//     table is an object of src/fixy/concurrent/StageCpus.cpp with the marker
//     CRUCIBLE_PROCESS_WIDE, so each shared library that links libfixy binds
//     to one table.  A test builds a table of its own, and a planted topology
//     of Topology::probe_tree, to plan runs on a host that it chooses.

#include <foundation/Pinned.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Index.h>
#include <foundation/core/IndexOrder.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

// The CPU of one stage, or no value for a stage that runs unpinned.
using StageCpu = ::foundation::core::Option<::foundation::algebra::lattices::CpuIndex>;

// The CPUs of NUMA nodes.  The type is not AffinityMask, so no caller gives the CPUs
// of a node in place of the CPUs of a cluster or of a thread.
class NodeCpus final {
public:
    constexpr NodeCpus() noexcept = default;
    explicit constexpr NodeCpus(::foundation::algebra::lattices::AffinityMask const& cpus) noexcept : cpus_{cpus} {}

    [[nodiscard]] constexpr ::foundation::algebra::lattices::AffinityMask cpus() const noexcept { return cpus_; }

private:
    ::foundation::algebra::lattices::AffinityMask cpus_{};
};

// The masks of the thread of one stage: the CPUs where it begins, and the CPUs of
// the node beside them that it can also take from then on.  keep() is the union of
// the two, so it holds each CPU of begin.  A thread that took the first mask does
// not move at the second one.  When the kernel refuses the first mask, the second
// one can move the thread.
//
// A stage keeps more than the L3 group where it begins, because a thread with the
// mask of one full group waits there at each wake while other CPUs are idle.  With
// the mask of the node, the scheduler takes it out of a full group.  The scheduler
// can then also move it out of a group that has room.
struct StageMasks final {
    ::foundation::algebra::lattices::AffinityMask begin{};
    NodeCpus beside{};

    // The CPUs that the thread keeps for its life.
    [[nodiscard]] constexpr ::foundation::algebra::lattices::AffinityMask keep() const noexcept {
        return ::foundation::algebra::lattices::AffinityLattice::join(begin, beside.cpus());
    }

    // True when the two give a thread the same two masks.
    [[nodiscard]] friend constexpr bool operator==(StageMasks const& left, StageMasks const& right) noexcept {
        return left.begin == right.begin && left.keep() == right.keep();
    }
};

namespace detail {

class StageCpuOrder;
struct StageCpuGiveBack;

}  // namespace detail

class CpuSetClaim;

// The CPUs that the pinned threads of the process hold: the stages of the
// live pipeline runs, the threads that spin, and the workers of the pools.
// One bit for each CPU id of an AffinityMask.  The owner of a claim
// (StageCpuClaim or CpuSetClaim) is the one writer that gives its bits back.
class CpuClaims : ::foundation::Pinned<CpuClaims> {
public:
    static constexpr std::size_t word_count = ::foundation::algebra::lattices::AffinityMask::kWords;

    constexpr CpuClaims() noexcept = default;

    // True when a claim holds the CPU.  A snapshot, because a different
    // thread can claim or give back the CPU after the read.  A CPU past
    // AffinityMask::kMaxCore is held by no claim.
    [[nodiscard]] bool is_claimed(::foundation::algebra::lattices::CpuIndex cpu) const noexcept;

    // Each CPU that a claim holds, as one snapshot, as is_claimed reads it.
    // Complexity: one load of each word of the table.
    [[nodiscard]] ::foundation::algebra::lattices::AffinityMask claimed() const noexcept;

    // Claims the candidates in their order, up to count of them, and gives the
    // owner of the CPUs that it took.  A candidate that a claim holds already
    // stays with its claim.  Complexity: O(candidates).
    [[nodiscard]] CpuSetClaim
    claim_each(::foundation::core::View<::foundation::algebra::lattices::CpuIndex const> candidates,
               std::size_t count) noexcept;

private:
    // Claims the CPU for one stage.  True when no stage held it.  The order
    // of the candidates gives only a CPU of an AffinityMask.
    [[nodiscard]] bool try_claim_(::foundation::algebra::lattices::CpuIndex cpu) noexcept;

    // Gives back a CPU that try_claim_ gave.  Only the end of a claim calls
    // it, so the test builds hold that a stage held the CPU as an oracle.
    void give_back_(::foundation::algebra::lattices::CpuIndex cpu) noexcept;

    friend class detail::StageCpuOrder;
    friend struct detail::StageCpuGiveBack;
    friend class CpuSetClaim;

    ::foundation::core::FixedArray<::foundation::core::Atomic<std::uint64_t>, word_count> words_{};
};

// The owner of a set of claimed CPUs, such as the cores of a pool or the core
// of a thread that spins.  Only CpuClaims::claim_each builds a claim of a
// CPU, so a claim holds only the CPUs that it claimed.  Its end gives each CPU
// back, and a moved claim gives back nothing.  An assignment gives back the
// CPUs of the target first, so an owner can hold one claim and change it.
//
// The claim names its table, whose words are atomics, and a give-back is one
// atomic step on any thread.  So a claim moves to another thread
// (foundation/Transfer.h).
class [[nodiscard]][[= ::foundation::transfer::sendable{}]] CpuSetClaim final {
public:
    // The claim of no CPU.
    [[nodiscard]] static CpuSetClaim none() noexcept { return CpuSetClaim{}; }

    CpuSetClaim(CpuSetClaim&& other) noexcept : table_{other.table_}, cpus_{other.cpus_} { other.table_ = nullptr; }
    CpuSetClaim(CpuSetClaim const&) = delete("a claim is the one owner of its CPUs, and a copy would give them back "
                                             "two times");
    CpuSetClaim& operator=(CpuSetClaim const&) = delete("a claim is the one owner of its CPUs");
    CpuSetClaim& operator=(CpuSetClaim&& other) noexcept {
        if (this == &other) return *this;
        give_back_each_();
        table_ = other.table_;
        cpus_ = other.cpus_;
        other.table_ = nullptr;
        return *this;
    }
    ~CpuSetClaim() { give_back_each_(); }

    // The CPUs of the claim.
    [[nodiscard]] ::foundation::algebra::lattices::AffinityMask cpus() const noexcept { return cpus_; }

private:
    CpuSetClaim() noexcept = default;
    CpuSetClaim(CpuClaims& table, ::foundation::algebra::lattices::AffinityMask const& cpus) noexcept
        : table_{&table}, cpus_{cpus} {}
    friend class CpuClaims;

    // Gives back each CPU of the claim, unless the claim moved.  Complexity:
    // O(the CPUs of the claim).
    void give_back_each_() noexcept {
        if (table_ == nullptr) return;
        for (::foundation::algebra::lattices::CpuIndex const cpu : cpus_) {
            table_->give_back_(cpu);
        }
    }

    // The table of the CPUs, or null after a move.
    CpuClaims* table_ = nullptr;
    ::foundation::algebra::lattices::AffinityMask cpus_{};
};

// The type of the one table of the process.  Its brand names that one table,
// so each Ref of the table carries the brand.
class ProcessCpuClaims : public CpuClaims {
public:
    struct brand_type {};
};

// The one table of the process (the table of the process).
[[nodiscard]] ::foundation::core::Ref<ProcessCpuClaims, ProcessCpuClaims::brand_type> process_cpu_claims() noexcept;

namespace detail {

// The candidates of one run in their order, each CPU of the mask at most one
// time (the order of the candidates).
//
// The members that read the mask are in this header.  AffinityMask::contains
// has a contract precondition, and a contract in an object of libfixy makes
// that object call std::terminate, which the rule artifact-symbols refuses.
class StageCpuOrder {
    using AffinityMask = ::foundation::algebra::lattices::AffinityMask;
    using CpuIndex = ::foundation::algebra::lattices::CpuIndex;
    using Position = ::foundation::core::Index<AffinityMask::kBits>;

public:
    explicit StageCpuOrder(AffinityMask const& allowed) noexcept : allowed_{allowed} {}

    // Puts the CPU at the end of the order, when the mask holds it and the
    // order does not.  A CPU past kMaxCore is no candidate.  The order holds
    // each position one time, so a CPU that it holds keeps its first place.
    void add(CpuIndex cpu) noexcept {
        if (!allowed_.holds(cpu)) return;
        for (Position const position : Position::check(cpu.raw())) {
            static_cast<void>(order_.insert(position));
        }
    }

    // Puts each CPU of the mask that the order does not hold at the end, in
    // increasing order.  Complexity: O(AffinityMask::kWords + the CPUs of the
    // mask).
    void add_rest_of_mask() noexcept {
        for (CpuIndex const cpu : allowed_) {
            add(cpu);
        }
    }

    // The count of the CPUs of a cluster that the order can still take.
    // Complexity: O(AffinityMask::kWords + the CPUs of the cluster).
    [[nodiscard]] std::size_t count_open(AffinityMask const& cluster) const noexcept {
        std::size_t open = 0;
        for (CpuIndex const cpu : cluster) {
            if (is_open(cpu)) ++open;
        }
        return open;
    }

    // Puts each cluster that holds a CPU of within into the order, the cluster with
    // the most open CPUs first.  A cluster in the order has no open CPU, so the
    // passes end.  A tie keeps the first cluster.  Complexity: O(K * (W + E)) for K
    // clusters of W words and E CPUs in all, for each cluster that it takes.
    template <class Clusters>
    void add_widest_first(Clusters const& clusters, AffinityMask const& within) noexcept {
        for (;;) {
            std::size_t best_open = 0;
            AffinityMask best{};
            for (AffinityMask const& cluster : clusters) {
                if (::foundation::algebra::lattices::AffinityLattice::meet(cluster, within).is_empty()) continue;
                std::size_t const open = count_open(cluster);
                if (open <= best_open) continue;
                best_open = open;
                best = cluster;
            }
            if (best_open == 0) return;
            for (CpuIndex const cpu : best) {
                add(cpu);
            }
        }
    }

    // Writes the first free candidates into cpus, one for each stage, and no
    // value for each stage past the free candidates.  Complexity:
    // O(candidates).
    void claim_into(CpuClaims& claims, ::foundation::core::View<StageCpu> cpus) const noexcept;

private:
    // True when the mask holds the CPU and the order does not.
    [[nodiscard]] bool is_open(CpuIndex cpu) const noexcept {
        if (!allowed_.holds(cpu)) return false;
        for (Position const position : Position::check(cpu.raw())) {
            return !order_.contains(position);
        }
        return false;
    }

    AffinityMask allowed_{};
    // The positions of the candidates, each one time, in the order of the
    // candidates.
    ::foundation::core::IndexOrder<AffinityMask::kBits> order_{};
};

}  // namespace detail

namespace detail {

// The give-backs of the CPUs of a claim.  They are no templates, so each claim
// shares one copy of them in src/fixy/concurrent/StageCpus.cpp.
struct StageCpuGiveBack {
    // Gives back each CPU of cpus.  Complexity: O(cpus.size()).
    static void give_back_each(CpuClaims& claims, ::foundation::core::View<StageCpu const> cpus) noexcept;
    // Gives back the CPU when the stage has one.
    static void give_back_one(CpuClaims& claims, StageCpu cpu) noexcept;
};

}  // namespace detail

template <std::size_t Count>
class StageCpuClaim;

template <std::size_t Count, class Clusters>
[[nodiscard]] StageCpuClaim<Count>
claim_stage_cpus(CpuClaims& claims, ::foundation::algebra::lattices::AffinityMask const& allowed,
                 Clusters const& clusters, ::foundation::algebra::lattices::AffinityMask const& near,
                 NodeCpus const& around = NodeCpus{}) noexcept;

// The CPUs that one run of Count stages claimed in a table (the claims): the
// CPU of each stage, in the order of the stages, or no value for a stage with
// no CPU.  The claim is the one owner of those CPUs.  Its end gives each CPU back
// to its table, and a moved claim gives back nothing.  Only claim_stage_cpus
// builds a claim, so no code gives back a CPU that it did not claim.
template <std::size_t Count>
class [[nodiscard]] StageCpuClaim final {
public:
    StageCpuClaim(StageCpuClaim&& other) noexcept : table_{other.table_}, cpus_{other.cpus_} { other.table_ = nullptr; }
    StageCpuClaim(StageCpuClaim const&) = delete("a claim is the one owner of its CPUs, and a copy would give "
                                                 "them back two times");
    StageCpuClaim& operator=(StageCpuClaim const&) = delete("a claim is the one owner of its CPUs");
    StageCpuClaim& operator=(StageCpuClaim&&) = delete("an assignment would end the CPUs of the target: end it with "
                                                       "give_back_stage_cpus first");
    ~StageCpuClaim() {
        if (table_ != nullptr) detail::StageCpuGiveBack::give_back_each(*table_, cpus_.view());
    }

    // The CPU of the stage, or no value for a stage with no CPU.
    [[nodiscard]] StageCpu cpu_of(::foundation::core::Index<Count> stage) const noexcept { return cpus_.at(stage); }

    // The CPU of each stage, in the order of the stages.
    [[nodiscard]] ::foundation::core::View<StageCpu const, Count> cpus(this StageCpuClaim const& self
                                                                       CRUCIBLE_LIFETIMEBOUND) noexcept {
        return self.cpus_.view();
    }
    void cpus(this StageCpuClaim const&& self) =
        delete("a view of a temporary claim points into CPUs that the full expression gives back: name the claim");

    // Gives back the CPU of one stage now, such as the CPU of a stage that
    // cannot run pinned.  The stage then has no CPU, and the end of the claim
    // gives back each other CPU.
    void give_back(::foundation::core::Index<Count> stage) noexcept {
        detail::StageCpuGiveBack::give_back_one(*table_, cpus_.at(stage));
        cpus_.set(stage, StageCpu{});
    }

private:
    StageCpuClaim(CpuClaims& table, ::foundation::core::FixedArray<StageCpu, Count> const& cpus) noexcept
        : table_{&table}, cpus_{cpus} {}

    template <std::size_t FriendCount, class Clusters>
    friend StageCpuClaim<FriendCount>
    claim_stage_cpus(CpuClaims& claims, ::foundation::algebra::lattices::AffinityMask const& allowed,
                     Clusters const& clusters, ::foundation::algebra::lattices::AffinityMask const& near,
                     NodeCpus const& around) noexcept;

    // The table of the CPUs, or null after a move.
    CpuClaims* table_ = nullptr;
    ::foundation::core::FixedArray<StageCpu, Count> cpus_{};
};

// Claims the CPU of each stage of one run, in the order of the stages, or no
// value for a stage with no free candidate (the order of the candidates, the
// claims).  allowed is the mask of the caller, and an empty mask gives no CPU
// to each stage.  clusters lists the cache clusters, each one a set of CPUs
// that a walk gives in increasing order, as Topology::cache_clusters() gives
// them.  near holds the CPUs of the threads that the run talks to, such as
// the thread that feeds it: each cluster that holds a CPU of near comes
// first, in the order of the clusters, so the stages share a cache with that
// thread where the cluster has room.  around holds the CPUs of the nodes of those
// threads: each cluster on them comes next, so a stage goes to another node only
// when they have no free core.  Complexity: O(K * (W + E)) for K
// clusters of W words and E CPUs in all, one time for each run, next to the
// start of one thread for each stage.
template <std::size_t Count, class Clusters>
[[nodiscard]] StageCpuClaim<Count>
claim_stage_cpus(CpuClaims& claims, ::foundation::algebra::lattices::AffinityMask const& allowed,
                 Clusters const& clusters, ::foundation::algebra::lattices::AffinityMask const& near,
                 NodeCpus const& around) noexcept {
    detail::StageCpuOrder order{allowed};

    for (auto const& cluster : clusters) {
        if (::foundation::algebra::lattices::AffinityLattice::meet(cluster, near).is_empty()) continue;
        for (::foundation::algebra::lattices::CpuIndex const cpu : cluster) {
            order.add(cpu);
        }
    }

    // A CPU of the nodes that no cluster names, such as each one on a host with no
    // named L3 group, comes before the clusters of another node.
    order.add_widest_first(clusters, around.cpus());
    for (::foundation::algebra::lattices::CpuIndex const cpu : around.cpus()) {
        order.add(cpu);
    }
    order.add_widest_first(clusters, allowed);
    order.add_rest_of_mask();
    ::foundation::core::FixedArray<StageCpu, Count> const cpus = ::foundation::core::build_fixed_array<StageCpu, Count>(
        [&order, &claims](auto run) noexcept { order.claim_into(claims, ::foundation::core::detail::run_of_(run)); });
    return StageCpuClaim<Count>{claims, cpus};
}

// Ends the claim now, so each of its CPUs goes back to its table.
// Complexity: O(Count).
template <std::size_t Count>
void give_back_stage_cpus(StageCpuClaim<Count>&& claim) noexcept {
    StageCpuClaim<Count> const ended{static_cast<StageCpuClaim<Count>&&>(claim)};
}

}  // namespace fixy::concurrent

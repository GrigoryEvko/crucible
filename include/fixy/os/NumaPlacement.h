#pragma once

// Proof that an anonymous memory region is bound to one NUMA node.
//
// The proof owns the region.  Every constructor that builds one is
// private, and the sole friend is fixy::numa::mint_numa_placement.  That
// mint calls mbind(2) with MPOL_BIND for one concrete node, and it builds
// a proof only when the call succeeded.  So a caller that holds a
// NumaPlacement holds memory whose policy the kernel set to that node.
//
// The mint passes MPOL_MF_STRICT and MPOL_MF_MOVE.  The kernel moves each
// page that the region already holds to the node, and it fails the call
// if a page cannot move.  So success means that every page of the region
// is on the node, and that each page the region allocates later comes
// from the node.  A refusal gives the region back with its error
// (RefusedPlacement), so the caller keeps its pages.
//
// Only an anonymous private region binds.  The kernel ignores the policy
// of a MAP_SHARED range, and a private file range takes its page-cache
// pages from the policy of the thread that reads them.  mbind(2) returns
// success for both, so a proof over such a range would state a binding
// that the kernel does not keep.  The mint takes an OwnedMmap whose share
// mode is share::Anonymous and no other.  That type is a true claim,
// because OwnedMmap::mint_region calculates its MAP_* word from the type
// and no caller gives it a bit.
//
// The proof is move-only.  A move carries the region and the node, and
// the source then covers no node.  The proof gives the address and the
// length of the region, but not the region itself: a mutable reference
// to the region would let a caller move a different region into it and
// keep the claim.  consume() gives the region back and ends the claim.
// The proof carries the brand of the region, so the region that comes
// back has the identity it was minted with.
//
// A placement has two halves.  The affinity half is fixy::CpuPinned,
// which mint_affinity builds after sched_setaffinity.  The node half is
// here.
//
// census_page_nodes asks the kernel where the pages of a range are.  A
// first touch is a preference of the kernel and not a guarantee: when
// the node of the CPU has fewer free pages than its low watermark, the
// kernel takes the pages from another node and reports no error.  So a
// caller that touches a range to place it asks the census afterwards.
// The census reads the kernel and changes nothing, and its body is in
// src/fixy/os/NumaPlacement.cpp.  fixy/os/NumaCounters.h gives the
// allocation counters of a node, which show when the kernel fell back.

#include <fixy/Core.h>
#include <fixy/os/OwnedMmap.h>
#include <fixy/Qtt.h>
#include <fixy/atoms/Os.h>
#include <foundation/Brand.h>
#include <foundation/Platform.h>
#include <foundation/algebra/lattices/NumaNodeLattice.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Values.h>
#include <foundation/diag/RowHash.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/os/MemoryPolicyWords.h>

#include <climits>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy {

using ::foundation::algebra::lattices::NumaNodeClaim;
using ::foundation::algebra::lattices::NumaNodeLattice;
using ::foundation::os::kMaxNumaNodes;
using ::foundation::os::NumaNodeId;
using ::foundation::os::NumaNodeSet;

// The claim a NumaPlacement makes that no lattice grades.
// foundation/diag/RowHash.h folds the identity, so the proof takes a
// cache slot of its own.  The node is a value of each proof, not of its
// type, so the identity does not name it.
namespace row_discipline {
template <typename Prot>
struct numa_placement;
// The claim of a policy proof: the policy, which is a part of its type.
template <auto Policy, typename Prot>
struct numa_policy_placement;
}  // namespace row_discipline

template <typename Tag, typename Prot, typename Brand = ::foundation::brand::DefaultBrand>
class NumaPlacement;

// The region a proof owns.  The share mode is fixed, because the kernel
// keeps a binding for an anonymous private range only.
template <typename Tag, typename Prot, typename Brand = ::foundation::brand::DefaultBrand>
using NumaBindableRegion = OwnedMmap<Tag, Prot, mmap::share::Anonymous, Brand>;

// The set of the one given node: the node mask of a memory policy of
// mbind(2) over one node.
[[nodiscard]] constexpr NumaNodeSet numa_node_set_of(NumaNodeId node) noexcept {
    NumaNodeSet nodes{};
    nodes.set(node);
    return nodes;
}

// The memory policy of a range (mbind(2)), over a node mask.
enum class NumaPolicy : std::uint8_t {
    // Each page on a node of the mask, and on no other node (MPOL_BIND).
    bind,
    // The pages on the nodes of the mask in turn, one page on each node, or
    // on another node when that node is low on free memory (MPOL_INTERLEAVE).
    interleave,
    // Each page on the one node of the mask, or on another node when that
    // node is low on free memory, or while the kernel frees memory of that
    // node (MPOL_PREFERRED).
    preferred,
    // Each page on a node of the mask, or on another node only when no node
    // of the mask gives one (MPOL_PREFERRED_MANY).  A kernel before 5.15
    // refuses it with einval.
    preferred_many,
};

template <NumaPolicy Policy, typename Tag, typename Prot, typename Brand = ::foundation::brand::DefaultBrand>
class NumaPolicyPlacement;

namespace numa {

// mbind(2) is a memory-policy call of the same kind as madvise(2).  It
// moves pages, so it can park the caller, and the gate is the gate of
// fixy::mmap::advise: the context must own IO and Block.
// The door mints the key of mbind from the context, so the row of the context
// admits the row of mbind.
template <typename Ctx>
concept CtxFitsNumaBind =
    ::foundation::effects::CtxOwnsAllOf<Ctx, ::foundation::effects::Effect::IO, ::foundation::effects::Effect::Block>
    && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::mbind, Ctx>;

// The refusal of a placement or of a policy: the error, and the region that
// the mint took.  The pages of the region stay mapped with their bytes, so the
// caller goes on with them, or ends the region.  It is linear by its region, so
// no path drops the pages in silence.  The kernel can refuse after it set the
// policy and moved some of the pages, so the refusal makes no claim about the
// node of a page.
template <typename Tag, typename Prot, typename Brand>
struct RefusedPlacement {
    ::foundation::os::Errno error{};
    ::fixy::Linear<::fixy::NumaBindableRegion<Tag, Prot, Brand>> region;
};

// Declared here and defined below the class, because the class names it
// as its sole friend, and a friend must already have been declared.
template <typename Tag, typename Prot, typename Brand, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsNumaBind<Ctx>
[[nodiscard]] ::foundation::core::Result<::fixy::NumaPlacement<Tag, Prot, Brand>, RefusedPlacement<Tag, Prot, Brand>>
mint_numa_placement(Ctx const&, ::fixy::Linear<::fixy::NumaBindableRegion<Tag, Prot, Brand>>&& region,
                    NumaNodeId node) noexcept;

// Declared here and defined below its class, for the same reason.
template <NumaPolicy Policy, typename Tag, typename Prot, typename Brand, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsNumaBind<Ctx>
[[nodiscard]] ::foundation::core::Result<::fixy::NumaPolicyPlacement<Policy, Tag, Prot, Brand>,
                                         RefusedPlacement<Tag, Prot, Brand>>
mint_numa_policy(Ctx const&, ::fixy::Linear<::fixy::NumaBindableRegion<Tag, Prot, Brand>>&& region,
                 NumaNodeSet const& nodes) noexcept;

}  // namespace numa

namespace detail {

// The width of the node mask that mbind reads.  NumaNodeId names the
// nodes 0 thru 253, so 256 bits hold each of them.  The check file of
// this header pins that each concrete node has a bit.
inline constexpr std::size_t numa_mask_bits = 256;
inline constexpr std::size_t numa_mask_word_bits = sizeof(unsigned long) * CHAR_BIT;

// Memory policy door.  Each function issues its system call through
// foundation::os::raw_syscall, and gives the error of the kernel.  The bodies
// are in src/fixy/os/NumaPlacement.cpp, which includes no header of the
// kernel and no header of the C library.  A function that issues one system
// call name out of line has the name name_sys (the affinity door of
// fixy/os/CpuPinned.h).

// Sets the given policy over the given nodes for the pages of the range,
// and moves the pages that the range holds (MPOL_MF_STRICT and MPOL_MF_MOVE).
// An empty mask gives einval and makes no system call.
//
// This helper is reachable, and that is deliberate: a call sets a policy
// and gives back a result.  It mints nothing.  mint_numa_placement and
// mint_numa_policy build the proof on the success of this helper, and
// nothing else builds one.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
mbind_sys(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::mbind> key, void* address, std::size_t length,
          NumaPolicy policy, NumaNodeSet const& nodes) noexcept;

// Sets the policy Policy over nodes for the range, as mbind_sys does.  An
// empty mask and a preferred policy over more than one node give einval, and
// the call makes no system call.  mint_numa_policy and the region of a
// LockedMmap (fixy/os/LockedMmap.h) set a policy through this helper.
template <NumaPolicy Policy>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
set_range_policy_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::mbind> key, void* address, std::size_t length,
                  NumaNodeSet const& nodes) noexcept {
    bool const is_one_node_policy = Policy == NumaPolicy::preferred;
    if (nodes.is_empty() || (is_one_node_policy && nodes.size() != 1)) {
        return ::foundation::core::err(::foundation::os::Errno::einval);
    }
    return mbind_sys(key, address, length, Policy, nodes);
}

}  // namespace detail

template <typename Tag, typename Prot, typename Brand>
class [[nodiscard]] NumaPlacement {
public:
    using region_type = NumaBindableRegion<Tag, Prot, Brand>;
    using row_discipline = ::fixy::row_discipline::numa_placement<Prot>;
    using row_payload = ::foundation::diag::row_payloads<>;

private:
    region_type region_;
    Option<NumaNodeId> node_{};

    // The only constructor that builds a proof, and it is private.
    NumaPlacement(region_type region, NumaNodeId node) noexcept
        : region_{std::move(region)}, node_{Option<NumaNodeId>::some(node)} {}

    // The sole friend, and the whole gate.  It builds a proof only after
    // detail::mbind_sys succeeded for this region and this node.
    //
    // Keep this friend a function that makes and checks the call.  A friend
    // that only forwards its arguments proves nothing.  The trailing return
    // type is necessary: fixy/os/CpuPinned.h gives the parse reason.
    template <typename FriendTag, typename FriendProt, typename FriendBrand, ::foundation::effects::IsCtx FriendCtx>
        requires ::fixy::numa::CtxFitsNumaBind<FriendCtx>
    friend auto ::fixy::numa::mint_numa_placement(
        FriendCtx const&, ::fixy::Linear<::fixy::NumaBindableRegion<FriendTag, FriendProt, FriendBrand>>&&,
        NumaNodeId) noexcept
        -> ::foundation::core::Result<::fixy::NumaPlacement<FriendTag, FriendProt, FriendBrand>,
                                      ::fixy::numa::RefusedPlacement<FriendTag, FriendProt, FriendBrand>>;

public:
    NumaPlacement() = delete("a default-constructed NumaPlacement would claim a binding that nobody made.  Take one "
                             "from fixy::numa::mint_numa_placement, which returns it only after mbind succeeded.");
    NumaPlacement(const NumaPlacement&) = delete("a placement proof owns its region, and a copy would unmap it twice.");
    NumaPlacement& operator=(const NumaPlacement&) = delete("a placement proof owns its region.");

    // User-provided, so the class is neither trivially copyable nor an
    // implicit-lifetime type, and the source of a move covers no node.
    NumaPlacement(NumaPlacement&& other) noexcept
        : region_{std::move(other.region_)}, node_{::foundation::core::exchange(other.node_, Option<NumaNodeId>{})} {}

    NumaPlacement& operator=(NumaPlacement&& other) noexcept {
        if (this != &other) {
            region_ = std::move(other.region_);
            node_ = ::foundation::core::exchange(other.node_, Option<NumaNodeId>{});
        }
        return *this;
    }

    ~NumaPlacement() = default;

    // The node that the kernel bound the region to.  No node after a move.
    [[nodiscard]] Option<NumaNodeId> node() const noexcept { return node_; }

    // A borrow.  The proof keeps the region, so the caller must not unmap
    // the returned address.
    [[nodiscard]] void* data() const noexcept { return region_.data(); }
    [[nodiscard]] std::size_t size() const noexcept { return region_.size(); }

    // True when this binding covers the requested claim: the claim of its
    // node, or the claim of no node.  A proof after a move claims no node.
    [[nodiscard]] bool admits(NumaNodeClaim request) const noexcept {
        Option<NumaNodeId> node = node_;
        NumaNodeClaim const held = std::move(node)
                                       .map([](NumaNodeId bound) noexcept { return NumaNodeClaim::of(bound); })
                                       .value_or(NumaNodeClaim::none());
        return NumaNodeLattice::leq(request, held);
    }

    // Gives the region back and ends the claim.  The kernel keeps the
    // policy on the range, but no proof states it after this call.
    [[nodiscard]] Linear<region_type> consume() && noexcept {
        node_ = Option<NumaNodeId>{};
        return mint_linear<region_type>(std::move(region_));
    }
};

// Proof that an anonymous memory region has the memory policy Policy over a
// node mask: each page on a node of the mask (bind), the pages on the nodes
// of the mask in turn while each node has free memory (interleave), or each
// page on the one node of the mask while that node has free memory
// (preferred).  The kernel counts each page that went to another node in
// numa_foreign of its node (fixy/os/NumaCounters.h).
//
// The proof owns the region, as NumaPlacement does.  Every constructor that
// builds one is private, and the sole friend is
// fixy::numa::mint_numa_policy, which builds a proof only after mbind(2)
// succeeded for the region and the mask.  The policy is a part of the type,
// and the mask is a value of each proof.  A move carries the region and the
// mask, and the source then covers no node.
template <NumaPolicy Policy, typename Tag, typename Prot, typename Brand>
class [[nodiscard]] NumaPolicyPlacement {
public:
    using region_type = NumaBindableRegion<Tag, Prot, Brand>;
    using row_discipline = ::fixy::row_discipline::numa_policy_placement<Policy, Prot>;
    using row_payload = ::foundation::diag::row_payloads<>;
    static constexpr NumaPolicy policy = Policy;

private:
    region_type region_;
    NumaNodeSet nodes_{};

    // The only constructor that builds a proof, and it is private.
    NumaPolicyPlacement(region_type region, NumaNodeSet const& nodes) noexcept
        : region_{std::move(region)}, nodes_{nodes} {}

    // The sole friend, and the whole gate.  It builds a proof only after
    // detail::mbind_sys succeeded for this region and this mask.  The
    // trailing return type is necessary: fixy/os/CpuPinned.h gives the parse
    // reason.
    template <NumaPolicy FriendPolicy, typename FriendTag, typename FriendProt, typename FriendBrand,
              ::foundation::effects::IsCtx FriendCtx>
        requires ::fixy::numa::CtxFitsNumaBind<FriendCtx>
    friend auto ::fixy::numa::mint_numa_policy(
        FriendCtx const&, ::fixy::Linear<::fixy::NumaBindableRegion<FriendTag, FriendProt, FriendBrand>>&&,
        NumaNodeSet const&) noexcept
        -> ::foundation::core::Result<::fixy::NumaPolicyPlacement<FriendPolicy, FriendTag, FriendProt, FriendBrand>,
                                      ::fixy::numa::RefusedPlacement<FriendTag, FriendProt, FriendBrand>>;

public:
    NumaPolicyPlacement() = delete("a default-constructed policy proof would claim a policy that nobody set.  Take "
                                   "one from fixy::numa::mint_numa_policy, which returns it only after mbind "
                                   "succeeded.");
    NumaPolicyPlacement(const NumaPolicyPlacement&) =
        delete("a policy proof owns its region, and a copy would unmap it twice.");
    NumaPolicyPlacement& operator=(const NumaPolicyPlacement&) = delete("a policy proof owns its region.");

    // User-provided, so the class is neither trivially copyable nor an
    // implicit-lifetime type, and the source of a move covers no node.
    NumaPolicyPlacement(NumaPolicyPlacement&& other) noexcept
        : region_{std::move(other.region_)}, nodes_{::foundation::core::exchange(other.nodes_, NumaNodeSet{})} {}

    NumaPolicyPlacement& operator=(NumaPolicyPlacement&& other) noexcept {
        if (this != &other) {
            region_ = std::move(other.region_);
            nodes_ = ::foundation::core::exchange(other.nodes_, NumaNodeSet{});
        }
        return *this;
    }

    ~NumaPolicyPlacement() = default;

    // A copy of the nodes of the policy.  The empty mask after a move.
    [[nodiscard]] NumaNodeSet nodes() const noexcept { return nodes_; }

    // A borrow.  The proof keeps the region, so the caller must not unmap
    // the returned address.
    [[nodiscard]] void* data() const noexcept { return region_.data(); }
    [[nodiscard]] std::size_t size() const noexcept { return region_.size(); }

    // Gives the region back and ends the claim.  The kernel keeps the
    // policy on the range, but no proof states it after this call.
    [[nodiscard]] Linear<region_type> consume() && noexcept {
        nodes_ = NumaNodeSet{};
        return mint_linear<region_type>(std::move(region_));
    }
};

namespace numa {

template <typename Tag, typename Prot, typename Brand, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsNumaBind<Ctx>
[[nodiscard]] ::foundation::core::Result<::fixy::NumaPlacement<Tag, Prot, Brand>, RefusedPlacement<Tag, Prot, Brand>>
mint_numa_placement(Ctx const& ctx, ::fixy::Linear<::fixy::NumaBindableRegion<Tag, Prot, Brand>>&& region,
                    NumaNodeId node) noexcept {
    using Refused = RefusedPlacement<Tag, Prot, Brand>;
    // A region with no mapping gives einval, and the mint makes no system
    // call.  Each refusal gives the region back.
    if (!region.peek().is_mapped()) {
        return ::foundation::core::err(Refused{.error = ::foundation::os::Errno::einval, .region = std::move(region)});
    }
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> const bound =
        ::fixy::detail::mbind_sys(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::mbind>(ctx),
                                  region.peek().data(), region.peek().size(), NumaPolicy::bind, numa_node_set_of(node));
    for (::foundation::os::Errno const error : bound.err()) {
        return ::foundation::core::err(Refused{.error = error, .region = std::move(region)});
    }
    return ::fixy::NumaPlacement<Tag, Prot, Brand>{std::move(region).consume(), node};
}

// Sets the policy Policy over nodes for the region, and moves the pages that
// the region holds to the nodes of the policy.  An empty mask, a preferred
// policy over more than one node and a region with no mapping give einval,
// and the mint makes no system call.  A node that the cpuset of the process
// does not allow, or that the machine does not have, gives the error of the
// kernel.  Each refusal gives the region back.
template <NumaPolicy Policy, typename Tag, typename Prot, typename Brand, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsNumaBind<Ctx>
[[nodiscard]] ::foundation::core::Result<::fixy::NumaPolicyPlacement<Policy, Tag, Prot, Brand>,
                                         RefusedPlacement<Tag, Prot, Brand>>
mint_numa_policy(Ctx const& ctx, ::fixy::Linear<::fixy::NumaBindableRegion<Tag, Prot, Brand>>&& region,
                 NumaNodeSet const& nodes) noexcept {
    using Refused = RefusedPlacement<Tag, Prot, Brand>;
    if (!region.peek().is_mapped()) {
        return ::foundation::core::err(Refused{.error = ::foundation::os::Errno::einval, .region = std::move(region)});
    }
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> const set =
        ::fixy::detail::set_range_policy_<Policy>(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::mbind>(ctx),
                                                  region.peek().data(), region.peek().size(), nodes);
    for (::foundation::os::Errno const error : set.err()) {
        return ::foundation::core::err(Refused{.error = error, .region = std::move(region)});
    }
    return ::fixy::NumaPolicyPlacement<Policy, Tag, Prot, Brand>{std::move(region).consume(), nodes};
}

// ── The census of the pages of a range ─────────────────────────────────

// The step of a NUMA query that failed.
enum class NumaQueryStep : std::uint8_t {
    PageQuery = 0,  // move_pages(2) refused the query of the pages
    CounterPath = 1,  // the counter file of the node has no valid path
    CounterRead = 2,  // the file door does not read the counter file: the open or a read failed
    CounterFormat = 3,  // the counter file does not hold each counter
    AllowedRead = 5,  // the file door does not read /proc/self/status
    AllowedFormat = 6,  // the status holds no node list of the allowed nodes
};

// The refusal of a NUMA query: the step that failed, and the error that the
// kernel gave for it.  The error is Errno{}, the number 0, when the step made
// no call.
struct NumaQueryError {
    NumaQueryStep step = NumaQueryStep::PageQuery;
    ::foundation::os::Errno error{};
};

class PageNodeCensus;

}  // namespace numa

namespace detail {

// Counts into census the node of each page that holds one of the `bytes`
// bytes that start at `first`, or gives the error of the query that the
// kernel refused (the memory policy door).  census_page_nodes is its caller.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
census_page_nodes_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::move_pages> key, void const* first,
                   std::size_t bytes, numa::PageNodeCensus& census) noexcept;

}  // namespace detail

namespace numa {

// The count of the pages of a range on each node.  One query of the
// kernel gives the node of each page, so the census holds the count of
// each node at the cost of the count of one node.  A caller that placed
// a range on a node reads pages_on and pages_off of that node, and a
// caller that looks for the node of most of the range reads each count.
//
// The census covers each page that holds a byte of the range, so a range
// that is not page-aligned counts its first page and its last page.  A
// page with no node is a page that the range maps with no frame yet, the
// shared zero page of a range that was only read, or a page on a node
// past 253, which no NumaNodeId names.
class PageNodeCensus {
public:
    // The census of an empty range, with no page.
    constexpr PageNodeCensus() noexcept = default;

    // The count of the pages that hold a byte of the range.
    [[nodiscard]] constexpr std::size_t pages() const noexcept { return pages_; }

    // The count of the pages on the node.
    [[nodiscard]] constexpr std::size_t pages_on(NumaNodeId node) const noexcept { return on_node_.at(node.index()); }

    // The count of the pages on a node other than the node.
    [[nodiscard]] constexpr std::size_t pages_off(NumaNodeId node) const noexcept {
        return pages_ - without_node_ - pages_on(node);
    }

    // The count of the pages that no NumaNodeId names a node for.
    [[nodiscard]] constexpr std::size_t pages_without_node() const noexcept { return without_node_; }

    // True when the range has a page, and each page is on the node.
    [[nodiscard]] constexpr bool is_all_on(NumaNodeId node) const noexcept {
        return pages_ != 0 && pages_on(node) == pages_;
    }

private:
    friend auto detail::census_page_nodes_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::move_pages>, void const*,
                                           std::size_t, PageNodeCensus&) noexcept
        -> ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>;

    // Counts one page with the status that move_pages gave it: the node
    // of the page, or a negative errno when the page has no node.
    constexpr void count_page_(int status) noexcept {
        ++pages_;
        if (status >= 0) {
            for (NumaNodeId const node : NumaNodeId::check(static_cast<std::uint64_t>(status))) {
                on_node_.set(node.index(), on_node_.at(node.index()) + 1);
                return;
            }
        }
        ++without_node_;
    }

    FixedArray<std::size_t, kMaxNumaNodes> on_node_{};
    std::size_t without_node_ = 0;
    std::size_t pages_ = 0;
};

// The query takes the read lock of the address space, so it can park the
// caller, and the gate is the gate of the binding: IO and Block.
template <typename Ctx>
concept CtxFitsNumaQuery =
    ::foundation::effects::CtxOwnsAllOf<Ctx, ::foundation::effects::Effect::IO, ::foundation::effects::Effect::Block>;

// The census of the nodes of pages mints the key of move_pages, so the row of
// its context also admits the row of move_pages, which lifts Nondet.
template <typename Ctx>
concept CtxFitsNumaPageQuery =
    CtxFitsNumaQuery<Ctx> && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::move_pages, Ctx>;

// The node of each page that holds a byte of the range, as a census.  The
// kernel refuses the query only for a reason of the machine, such as a
// kernel with no NUMA support, and the error then holds its errno.
//
// Not a mint: the census reads the kernel and synthesizes no authority.
// Complexity: one query of the kernel for each 512 pages, O(pages).
template <typename T, std::size_t Extent, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsNumaPageQuery<Ctx>
[[nodiscard]] Result<PageNodeCensus, NumaQueryError> census_page_nodes(Ctx const& ctx, View<T, Extent> range) noexcept {
    PageNodeCensus census{};
    for (::foundation::os::Errno const error :
         ::fixy::detail::census_page_nodes_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::move_pages>(ctx),
                                            first_of_(::foundation::core::detail::BaseLayerRead{}, range),
                                            range.size() * sizeof(T), census)
             .err()) {
        return err(NumaQueryError{NumaQueryStep::PageQuery, error});
    }
    return census;
}

// ── The nodes that the process may use ─────────────────────────────────

// The nodes of a node list of the kernel, such as "0-1,4": each range
// first-last and each single node, between commas, up to the end of the text
// or the first newline.  An empty list, a part that is no number, a range
// that runs backward and a node past 253 give no value.  Complexity: linear
// in the text and in the nodes of its ranges.
[[nodiscard]] constexpr Option<NumaNodeSet> parse_numa_node_list(TextView text) noexcept {
    NumaNodeSet nodes{};
    std::size_t value = 0;
    std::size_t range_first = 0;
    bool has_digit = false;
    bool is_range = false;
    bool is_refused = false;
    // Puts the part that a comma or the end closes into the mask.
    auto const put_part = [&]() noexcept {
        std::size_t const first = is_range ? range_first : value;
        if (!has_digit || first > value || value >= kMaxNumaNodes) {
            is_refused = true;
            return;
        }
        for (std::size_t node = first; node <= value; ++node) {
            nodes.set(NumaNodeId::check(node).expect("a node below the count of the nodes"));
        }
        value = 0;
        has_digit = false;
        is_range = false;
    };
    for (char const character : text) {
        if (character == '\n' || is_refused) {
            break;
        }
        if (character >= '0' && character <= '9') {
            value = value * 10 + static_cast<std::size_t>(character - '0');
            has_digit = true;
            is_refused = value >= kMaxNumaNodes;
        } else if (character == '-' && has_digit && !is_range) {
            range_first = value;
            value = 0;
            has_digit = false;
            is_range = true;
        } else if (character == ',') {
            put_part();
        } else {
            is_refused = true;
        }
    }
    if (!is_refused) {
        put_part();
    }
    if (is_refused) {
        return none;
    }
    return Option<NumaNodeSet>::some(nodes);
}

// The nodes of the line Mems_allowed_list of the text of /proc/self/status:
// the nodes that the cpuset of the process allows.  A status with no such
// line, or with a list that parse_numa_node_list refuses, gives no value.
// Complexity: linear in the text.
[[nodiscard]] constexpr Option<NumaNodeSet> allowed_numa_nodes_of_status(TextView status) noexcept {
    constexpr TextView key{"\nMems_allowed_list:"};
    for (std::size_t const at : find(status, key)) {
        TextView rest =
            status.window(at + key.size(), status.size() - at - key.size()).expect("the key is inside the status");
        while (rest.size() != 0 && (starts_with(rest, TextView{"\t"}) || starts_with(rest, TextView{" "}))) {
            rest = rest.window(1, rest.size() - 1).expect("a text that is not empty has a tail");
        }
        return parse_numa_node_list(rest);
    }
    return none;
}

}  // namespace numa

namespace detail {

// Reads /proc/self/status, and gives the nodes of its line
// Mems_allowed_list, or the step that failed.  The body is in
// src/fixy/os/NumaPlacement.cpp.  read_allowed_numa_nodes is its caller, and
// it gives the tags of its context to the file door.
[[nodiscard]] Result<NumaNodeSet, numa::NumaQueryError>
read_allowed_numa_nodes_(::foundation::effects::cap::IO io, ::foundation::effects::cap::Block block) noexcept;

}  // namespace detail

namespace numa {

// The nodes that the cpuset of the process allows.  An mbind to a node
// outside the set fails, so a caller that chooses the nodes of a policy reads
// this set first.  The read changes nothing.  Not a mint: it reads the kernel
// and synthesizes no authority.  The gate is the gate of the other queries.
template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsNumaQuery<Ctx>
[[nodiscard]] Result<NumaNodeSet, NumaQueryError> read_allowed_numa_nodes(Ctx const& ctx) noexcept {
    return ::fixy::detail::read_allowed_numa_nodes_(
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx));
}

// Thread policy
//   The memory policy of a thread places each page that the thread touches
//   first and that no policy of a range covers (set_mempolicy(2)).  A thread
//   that fork or clone makes takes the policy of its parent, and execve keeps
//   it.  So a launcher such as numactl --interleave gives its policy to each
//   worker.  read_thread_memory_policy reads the policy of the calling
//   thread, and set_thread_memory_policy sets it.  A caller that changes the
//   policy for a time reads it first and sets it back after.

// The kind of the memory policy of a thread.
enum class ThreadPolicyKind : std::uint8_t {
    // No policy of the thread: each page on the node of the CPU that first
    // touches it (MPOL_DEFAULT).  The policy has no nodes.
    first_touch,
    // Each page on a node of the mask, and on no other node (MPOL_BIND).
    bind,
    // The pages on the nodes of the mask in turn (MPOL_INTERLEAVE).
    interleave,
    // Each page on the one node of the mask, or on another node when that
    // node is low on free memory, or while the kernel frees memory of that
    // node (MPOL_PREFERRED).
    preferred,
    // Each page on a node of the mask, or on another node only when no node
    // of the mask gives one (MPOL_PREFERRED_MANY).  A kernel before 5.15
    // refuses it with einval.
    preferred_many,
    // The pages as first_touch, and the kernel does not scan the memory of
    // the process in this thread (MPOL_LOCAL).  The policy has no nodes.
    // fixy/os/LocalMemoryPolicy.h gives it for a part of the life of a thread.
    local,
};

// The memory policy of a thread: its kind and its nodes.  first_touch and
// local have no nodes, and each other kind has at least one.
struct ThreadMemoryPolicy final {
    ThreadPolicyKind kind = ThreadPolicyKind::first_touch;
    NumaNodeSet nodes{};

    [[nodiscard]] friend constexpr bool operator==(ThreadMemoryPolicy const& left,
                                                   ThreadMemoryPolicy const& right) noexcept {
        return left.kind == right.kind && left.nodes == right.nodes;
    }
};

// The kind of the policy word that get_mempolicy gives, or no value for
// a word that the door does not name: a policy of a later kernel, such as
// MPOL_WEIGHTED_INTERLEAVE, or a word with a mode flag.
[[nodiscard]] constexpr Option<ThreadPolicyKind> thread_policy_kind_of(int word) noexcept {
    switch (word) {
        case ::foundation::os::kMemoryPolicyDefault:
            return Option<ThreadPolicyKind>::some(ThreadPolicyKind::first_touch);
        case ::foundation::os::kMemoryPolicyBind:
            return Option<ThreadPolicyKind>::some(ThreadPolicyKind::bind);
        case ::foundation::os::kMemoryPolicyInterleave:
            return Option<ThreadPolicyKind>::some(ThreadPolicyKind::interleave);
        case ::foundation::os::kMemoryPolicyPreferred:
            return Option<ThreadPolicyKind>::some(ThreadPolicyKind::preferred);
        case ::foundation::os::kMemoryPolicyPreferredMany:
            return Option<ThreadPolicyKind>::some(ThreadPolicyKind::preferred_many);
        case ::foundation::os::kMemoryPolicyLocal:
            return Option<ThreadPolicyKind>::some(ThreadPolicyKind::local);
        default:
            return none;
    }
}

// The policy of a kind and the nodes that get_mempolicy gives.  A kernel
// before 5.14 gives MPOL_LOCAL as MPOL_PREFERRED with no node.
[[nodiscard]] constexpr ThreadMemoryPolicy thread_policy_of(ThreadPolicyKind kind, NumaNodeSet const& nodes) noexcept {
    bool const is_local = kind == ThreadPolicyKind::preferred && nodes.is_empty();
    return ThreadMemoryPolicy{.kind = is_local ? ThreadPolicyKind::local : kind, .nodes = nodes};
}

// True when policy is a policy that set_mempolicy takes: first_touch or local with
// no nodes, preferred with one node, and bind, interleave or preferred_many with at
// least one.
[[nodiscard]] constexpr bool is_settable_thread_policy(ThreadMemoryPolicy const& policy) noexcept {
    switch (policy.kind) {
        case ThreadPolicyKind::first_touch:
        case ThreadPolicyKind::local:
            return policy.nodes.is_empty();
        case ThreadPolicyKind::preferred:
            return policy.nodes.size() == 1;
        case ThreadPolicyKind::bind:
        case ThreadPolicyKind::interleave:
        case ThreadPolicyKind::preferred_many:
            return !policy.nodes.is_empty();
        default:
            return false;
    }
}

// Policy of a range
//   The memory policy of a range places each page of the range, and the
//   policy of the thread places no page of it (mbind(2)).  The placement doors
//   above set it.  read_range_memory_policy reads it back from the kernel with
//   get_mempolicy(MPOL_F_ADDR): the kind and the nodes that the kernel holds,
//   not the nodes that the pages are on.  So a test of a placement door
//   compares the policy with the policy that the door asked, and the free
//   memory of a node does not change the answer.
//
//   The read proves only the two ends of the range.  It reads the policy at
//   the first byte and at the last byte, and it refuses two ends that differ
//   (ends_differ).  A range whose middle has another policy and whose two ends
//   agree reads as one policy.  A walk of each page would be one call for each
//   page, and the kernel gives no end of the area of one policy.

// The kind of the memory policy of a range.
enum class RangePolicyKind : std::uint8_t {
    // The range has no policy of its own, so the policy of the thread that
    // touches a page places it (MPOL_DEFAULT).  The policy has no nodes.
    follows_thread,
    // Each page on a node of the mask, and on no other node (MPOL_BIND).
    bind,
    // The pages on the nodes of the mask in turn (MPOL_INTERLEAVE).
    interleave,
    // Each page on the one node of the mask, or on another node when that
    // node is low on free memory, or while the kernel frees memory of that
    // node (MPOL_PREFERRED).  The page source of the base sets it for a range
    // of huge pages (advise_huge of foundation/os/PageSource.h).
    preferred,
    // Each page on a node of the mask, or on another node only when no node
    // of the mask gives one (MPOL_PREFERRED_MANY).  The page source of the
    // base sets it for a range of base pages (bind of foundation/os/PageSource.h).
    preferred_many,
    // Each page on the node of the CPU that first touches it, whatever policy
    // the thread has (MPOL_LOCAL).  The policy has no nodes.  The page source
    // of the base sets it (Placement::first_touch of foundation/os/PageSource.h).
    first_touch,
};

// The memory policy of a range: its kind and its nodes.  follows_thread and
// first_touch have no nodes, and each other kind has at least one.
struct RangeMemoryPolicy final {
    RangePolicyKind kind = RangePolicyKind::follows_thread;
    NumaNodeSet nodes{};

    [[nodiscard]] friend constexpr bool operator==(RangeMemoryPolicy const& left,
                                                   RangeMemoryPolicy const& right) noexcept {
        return left.kind == right.kind && left.nodes == right.nodes;
    }
};

// The kind of the policy word that get_mempolicy gives for a range, or no
// value for a word that the door does not name, as thread_policy_kind_of.  The
// two forms of the policy of one node have one kind (NodePolicyForm of
// foundation/os/PageSource.h).
[[nodiscard]] constexpr Option<RangePolicyKind> range_policy_kind_of(int word) noexcept {
    switch (word) {
        case ::foundation::os::kMemoryPolicyDefault:
            return Option<RangePolicyKind>::some(RangePolicyKind::follows_thread);
        case ::foundation::os::kMemoryPolicyBind:
            return Option<RangePolicyKind>::some(RangePolicyKind::bind);
        case ::foundation::os::kMemoryPolicyInterleave:
            return Option<RangePolicyKind>::some(RangePolicyKind::interleave);
        case ::foundation::os::kMemoryPolicyPreferred:
        case ::foundation::os::kMemoryPolicyPreferred | ::foundation::os::kMemoryPolicyStaticNodes:
            return Option<RangePolicyKind>::some(RangePolicyKind::preferred);
        case ::foundation::os::kMemoryPolicyPreferredMany:
        case ::foundation::os::kMemoryPolicyPreferredMany | ::foundation::os::kMemoryPolicyStaticNodes:
            return Option<RangePolicyKind>::some(RangePolicyKind::preferred_many);
        case ::foundation::os::kMemoryPolicyLocal:
            return Option<RangePolicyKind>::some(RangePolicyKind::first_touch);
        default:
            return none;
    }
}

// Why the read of the policy of a range gave no policy.
enum class RangePolicyFault : std::uint8_t {
    // The process maps no page at an end of the range, or the range is
    // empty.  The error is efault.
    not_mapped,
    // The kernel holds a policy that the door does not name: a policy of a
    // later kernel, such as MPOL_WEIGHTED_INTERLEAVE, or a word with a mode
    // flag that range_policy_kind_of does not name.  The error is eopnotsupp.
    unnamed_policy,
    // The mask holds a node past the nodes that NumaNodeId names.  The error
    // is eoverflow.
    node_past_mask,
    // The first byte and the last byte have two policies.  The error is the
    // zero Errno.
    ends_differ,
    // The kernel refused the call for another reason, such as enosys on a
    // kernel with no NUMA.
    kernel_refused,
};

// The refusal of a read of the policy of a range: the fault, and the error of
// the kernel.
struct RangePolicyRefusal final {
    RangePolicyFault fault = RangePolicyFault::kernel_refused;
    ::foundation::os::Errno error{};

    [[nodiscard]] friend constexpr bool operator==(RangePolicyRefusal, RangePolicyRefusal) noexcept = default;
};

// get_mempolicy and set_mempolicy are calls of the memory-policy family, as
// mbind is, so the gate is the gate of the other memory-policy doors: the
// context must own IO and Block.
template <typename Ctx>
concept CtxFitsThreadPolicy =
    ::foundation::effects::CtxOwnsAllOf<Ctx, ::foundation::effects::Effect::IO, ::foundation::effects::Effect::Block>;

// The gate of each door of the thread policy also admits the row of its own
// call, whose key the door mints.  The read of a policy lifts Nondet, and the
// write does not.  The read gate admits the read of the thread policy and the
// read of the policy of a range, which make the same call.
template <typename Ctx>
concept CtxFitsMemoryPolicyRead =
    CtxFitsThreadPolicy<Ctx> && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::get_mempolicy, Ctx>;

template <typename Ctx>
concept CtxFitsThreadPolicyWrite =
    CtxFitsThreadPolicy<Ctx> && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::set_mempolicy, Ctx>;

}  // namespace numa

namespace detail {

// Reads the memory policy of the calling thread with get_mempolicy.  A word
// that thread_policy_kind_of does not name gives eopnotsupp, and a node past
// the nodes that NumaNodeId names gives eoverflow.  The body is in
// src/fixy/os/NumaPlacement.cpp.
[[nodiscard]] Result<numa::ThreadMemoryPolicy, ::foundation::os::Errno>
get_mempolicy_sys(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::get_mempolicy> key) noexcept;

// Reads the memory policy of the range of the `bytes` bytes that start at
// `first` with get_mempolicy(MPOL_F_ADDR), at the first byte and at the last
// byte (the policy of a range).  An empty range or a byte that the process
// does not map gives not_mapped, a word that range_policy_kind_of does not
// name gives unnamed_policy, a node past the nodes that NumaNodeId names gives
// node_past_mask, and two ends with two policies give ends_differ.  The body
// is in src/fixy/os/NumaPlacement.cpp.
[[nodiscard]] Result<numa::RangeMemoryPolicy, numa::RangePolicyRefusal>
get_mempolicy_sys(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::get_mempolicy> key, void const* first,
                  std::size_t bytes) noexcept;

// Sets the memory policy of the calling thread with set_mempolicy.  A policy
// that is_settable_thread_policy refuses gives einval and makes no system
// call.  The body is in src/fixy/os/NumaPlacement.cpp.
[[nodiscard]] Result<Unit, ::foundation::os::Errno>
set_mempolicy_sys(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::set_mempolicy> key,
                  numa::ThreadMemoryPolicy const& policy) noexcept;

}  // namespace detail

namespace numa {

// The memory policy of the calling thread (the thread policy).  A host with
// more nodes than NumaNodeId names gives the error of the kernel, einval.
// Not a mint: it reads the kernel and synthesizes no authority.
template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsMemoryPolicyRead<Ctx>
[[nodiscard]] Result<ThreadMemoryPolicy, ::foundation::os::Errno> read_thread_memory_policy(Ctx const& ctx) noexcept {
    return ::fixy::detail::get_mempolicy_sys(
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::get_mempolicy>(ctx));
}

// The memory policy of a range, as the kernel holds it at the first byte and
// at the last byte of the range (the policy of a range).  Only the two ends
// are proven: two ends that differ give ends_differ, and a middle with
// another policy is not seen.  An empty range gives not_mapped with no call.
// Not a mint: it reads the kernel and synthesizes no authority.  Complexity:
// two system calls, and a walk of the bits of two node masks.
template <::foundation::effects::IsCtx Ctx, typename T, std::size_t Extent>
    requires CtxFitsMemoryPolicyRead<Ctx>
[[nodiscard]] Result<RangeMemoryPolicy, RangePolicyRefusal> read_range_memory_policy(Ctx const& ctx,
                                                                                     View<T, Extent> range) noexcept {
    return ::fixy::detail::get_mempolicy_sys(
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::get_mempolicy>(ctx),
        first_of_(::foundation::core::detail::BaseLayerRead{}, range), range.size() * sizeof(T));
}

// Sets the memory policy of the calling thread to policy (the thread
// policy).  A policy that is_settable_thread_policy refuses gives einval, and
// a node that the cpuset of the process does not allow gives the error of the
// kernel, einval.  The policy holds for the pages that the thread touches
// first after the call.
template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsThreadPolicyWrite<Ctx>
[[nodiscard]] Result<Unit, ::foundation::os::Errno>
set_thread_memory_policy(Ctx const& ctx, ThreadMemoryPolicy const& policy) noexcept {
    return ::fixy::detail::set_mempolicy_sys(
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::set_mempolicy>(ctx), policy);
}

}  // namespace numa

// A region tag that only checks name.  The witness roster
// (the witness rows of utils/rule-table.txt) and the check file of this header
// spell a placement over it, and no code builds a region of it.
namespace detail::numa_placement_witness {
struct ProbeRegion final {};
}  // namespace detail::numa_placement_witness

}  // namespace fixy

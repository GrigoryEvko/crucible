// The NUMA placement proof, run against the kernel.
//
// Each case maps a real anonymous region and asks the mint to bind it.
// A proof that the mint hands back is then checked against the kernel's
// own answer: read_range_memory_policy must give the kind and the nodes that
// the mint was given, for a bind, an interleave and a preferred policy, and a
// page that the test wrote must sit on a node of the policy.  The read proves
// the two ends of a range: an unmapped page and a range whose ends differ are
// refused.
//
// A kernel without NUMA support answers ENOSYS, and a cpuset that does
// not admit node 0 answers EINVAL or EPERM.  The cases that need a
// binding skip on those answers.  The refusals of the mint itself do not
// depend on the machine, so they run everywhere.
//
// An interleave and a preferred policy are preferences of the kernel.  When
// a node has fewer free pages than its low watermark, the kernel gives a page
// of that node to another node, and it counts the page in numa_foreign of the
// node.  The free pages of a node are a fact of the whole host, so the cases
// of these two policies accept a page off its node only when numa_foreign of
// its node counts it (judge_placement).

#include <fixy/os/Mmap.h>
#include <fixy/os/NumaCounters.h>
#include <fixy/os/NumaPlacement.h>
#include <foundation/Quarantine.h>

#include <unistd.h>

#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <system_error>
#include <type_traits>
#include <utility>

namespace eff = foundation::effects;

namespace {

using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// A mapping is minted with the exclusive permission of its region, so the
// region tag declares the row a permission needs.
struct BoundRegion final {
    using permission_row = eff::Row<>;
};

using WriteAnon = fixy::atom::mmap::with_prot<fixy::mmap::prot::WriteCopy>;
using Anonymous = fixy::atom::mmap::with_share<fixy::mmap::share::Anonymous>;

// A case that the machine cannot run returns this, and main skips the
// cases that need a binding.  The fixy tests skip by a message and exit 0.
inline constexpr int kSkip = -1;
inline constexpr fixy::NumaNodeId kNodeZero = fixy::NumaNodeId::constant<0>();

// True when the proof states node 0.
[[nodiscard]] bool is_on_node_zero(fixy::Option<fixy::NumaNodeId> node) noexcept {
    return node.is_some_and([](fixy::NumaNodeId held) noexcept { return held == kNodeZero; });
}

// True when the test runs under the emulator of a cross build, qemu user mode
// (test/fixy/CMakeLists.txt sets the definition).
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

[[nodiscard]] std::size_t page_bytes() noexcept { return static_cast<std::size_t>(::sysconf(_SC_PAGESIZE)); }

using foundation::os::Errno;

// The mapping takes the tag and the brand of the permission.  The
// permission ends here, because no case of this test discards pages.  An
// anonymous mapping of two pages does not fail on a host that runs the
// tests.
[[nodiscard]] auto map_two_pages(BgCtx const& ctx) noexcept {
    auto const owner = foundation::permissions::mint_permission_root<BoundRegion>();
    return fixy::mmap::mint_mmap_anon<WriteAnon, Anonymous>(ctx, owner, ::fixy::ByteCount{2 * page_bytes()})
        .expect("an anonymous mapping of two pages succeeds");
}

// The error of a result, or the zero Errno for a value.
template <typename T>
[[nodiscard]] Errno error_of(fixy::Result<T, Errno> const& result) noexcept {
    return result.err().value_or(Errno{});
}

// Ends the region of a mint of a placement or of a policy, and gives the error of
// the mint, or the zero Errno for a proof.
template <typename Placed>
[[nodiscard]] Errno end_placed(Placed placed) noexcept {
    return std::move(placed).match(
        [](auto placement) noexcept {
            drop(std::move(placement).consume());
            return Errno{};
        },
        [](auto refused) noexcept {
            drop(std::move(refused.region));
            return refused.error;
        });
}

// True when the kernel refused a binding for a reason of the machine, not
// of the call: no NUMA support, or a cpuset that does not admit the node.
[[nodiscard]] bool is_machine_refusal(Errno error) noexcept {
    return error == Errno::enosys || error == Errno::eperm || error == Errno::einval;
}

// True when the kernel holds the policy expected for each end of the bytes
// (read_range_memory_policy).  A refusal writes its fault and its error.
[[nodiscard]] bool reads_back(BgCtx const& ctx, fixy::View<std::byte const> bytes,
                              fixy::numa::RangeMemoryPolicy const& expected, fixy::TextView policy) noexcept {
    return fixy::numa::read_range_memory_policy(ctx, bytes)
        .match(
            [&expected, policy](fixy::numa::RangeMemoryPolicy read) noexcept {
                bool const is_same = read == expected;
                if (!is_same) {
                    fixy::report(fixy::Sink::Err, "the kernel holds another policy for the {} range\n", policy);
                }
                return is_same;
            },
            [policy](fixy::numa::RangePolicyRefusal refusal) noexcept {
                fixy::report(fixy::Sink::Err,
                             "the read of the policy of the {} range was refused (fault {}, errno {})\n", policy,
                             std::size_t{std::to_underlying(refusal.fault)},
                             std::size_t{std::to_underlying(refusal.error)});
                return false;
            });
}

// The checks of the region of a placement over node 0: the kernel holds a
// bind over node 0 alone for the range, and each page that the test wrote is
// on node 0.
template <typename Region>
[[nodiscard]] int check_bound_region(BgCtx const& ctx, Region& region) {
    fixy::View<std::byte> const bytes = region.template view<std::byte>().expect("the region is whole pages");
    fixy::fill(bytes, std::byte{0x5a});
    fixy::NumaNodeSet const node_zero = fixy::numa_node_set_of(kNodeZero);
    fixy::numa::RangeMemoryPolicy const bound{.kind = fixy::numa::RangePolicyKind::bind, .nodes = node_zero};
    if (!reads_back(ctx, bytes, bound, fixy::TextView{"bound"})) return 1;
    fixy::numa::PageNodeCensus const census =
        fixy::numa::census_page_nodes(ctx, bytes).expect("the kernel answers the census of a mapped range");
    if (census.pages_on(kNodeZero) != census.pages()) {
        fixy::report(fixy::Sink::Err, "{} of the {} pages that the test wrote are not on node 0\n",
                     census.pages_off(kNodeZero), census.pages());
        return 1;
    }
    return 0;
}

[[nodiscard]] int a_bound_region_is_on_its_node() {
    BgCtx ctx{eff::testing::bg()};
    auto placed = fixy::numa::mint_numa_placement(ctx, map_two_pages(ctx), kNodeZero);
    if (placed.is_err()) {
        Errno const error = end_placed(std::move(placed));
        if (is_machine_refusal(error)) {
            fixy::report(fixy::Sink::Err, "[skipped] the kernel refused a binding to node 0 (errno {})\n",
                         foundation::os::error_number(error));
            return kSkip;
        }
        fixy::report(fixy::Sink::Err, "a binding to node 0 failed (errno {})\n", foundation::os::error_number(error));
        return 1;
    }
    auto placement = std::move(placed).expect("the binding succeeded");
    if (!is_on_node_zero(placement.node()) || placement.size() != 2 * page_bytes()) {
        fixy::report(fixy::Sink::Err, "the proof states a node or a length that the mint was not given\n");
        drop(std::move(placement).consume());
        return 1;
    }
    auto region = std::move(placement).consume().consume();
    return check_bound_region(ctx, region);
}

// The checks of a moved placement and of its source.  The caller ends the
// moved placement after the checks, on each path.
template <typename Placement>
[[nodiscard]] int check_moved_claim(Placement const& moved, Placement const& source) {
    if (!is_on_node_zero(moved.node()) || !moved.admits(fixy::NumaNodeClaim::of(kNodeZero))) {
        std::fprintf(stderr, "a move did not carry the binding\n");
        return 1;
    }
    if (source.admits(fixy::NumaNodeClaim::of(kNodeZero)) || source.node().is_some()) {
        std::fprintf(stderr, "the source of a move still claims a node\n");
        return 1;
    }
    return 0;
}

[[nodiscard]] int the_proof_admits_only_its_node() {
    BgCtx ctx{eff::testing::bg()};
    auto placed = fixy::numa::mint_numa_placement(ctx, map_two_pages(ctx), kNodeZero);
    if (placed.is_err()) return is_machine_refusal(end_placed(std::move(placed))) ? kSkip : 1;
    auto placement = std::move(placed).expect("the binding succeeded");

    int status = 0;
    if (!placement.admits(fixy::NumaNodeClaim::of(kNodeZero)) || !placement.admits(fixy::NumaNodeClaim::none())) {
        std::fprintf(stderr, "a proof over node 0 does not admit node 0\n");
        status = 1;
    }
    if (placement.admits(fixy::NumaNodeClaim::of(fixy::NumaNodeId::constant<1>()))
        || placement.admits(fixy::NumaNodeClaim::any())) {
        std::fprintf(stderr, "a proof over node 0 admits a request that it does not cover\n");
        status = 1;
    }

    // A move carries the claim, and the source covers no node after it.
    // The proof carries the brand of the mapping, so its type is read off
    // the mint's result rather than spelled.
    using Placement = decltype(placement);
    static_assert(std::is_same_v<Placement::region_type::tag_type, BoundRegion>);
    static_assert(foundation::brand::IsBranded<Placement::region_type>,
                  "a placement keeps the brand of the mapping it binds");
    Placement moved{std::move(placement)};
    if (check_moved_claim(moved, placement) != 0) {
        status = 1;
    }

    // consume gives the region back, mapped, and ends the claim.  The test
    // ends the region at its drop door after the check.
    void* const address = moved.data();
    auto region = std::move(moved).consume();
    if (!region.peek().is_mapped() || region.peek().data() != address) {
        std::fprintf(stderr, "consume did not give back the bound region\n");
        status = 1;
    }
    drop(std::move(region));
    return status;
}

[[nodiscard]] int the_mint_refuses_an_empty_region() {
    BgCtx ctx{eff::testing::bg()};
    auto empty = fixy::mint_linear<fixy::NumaBindableRegion<BoundRegion, fixy::mmap::prot::WriteCopy>>();
    if (end_placed(fixy::numa::mint_numa_placement(ctx, std::move(empty), kNodeZero)) != Errno::einval) {
        std::fprintf(stderr, "the mint did not refuse a region with no mapping\n");
        return 1;
    }
    return 0;
}

// The byte that the caller wrote into its region before the mint.
inline constexpr std::byte kCallerByte{0x3c};

// Writes the byte of the caller into each byte of the region, and gives the region back.
template <typename Region>
[[nodiscard]] fixy::Linear<Region> write_as_caller(fixy::Linear<Region>&& given) noexcept {
    Region region = std::move(given).consume();
    fixy::fill(region.template view<std::byte>().expect("the region is whole pages"), kCallerByte);
    return fixy::mint_linear<Region>(std::move(region));
}

// True when the refusal of a mint holds the region of the caller with each byte
// that the caller wrote.  A new region would hold zeros.  A proof gives false.
template <typename Placed>
[[nodiscard]] bool gives_the_region_back(Placed placed) noexcept {
    return std::move(placed).match(
        [](auto placement) noexcept {
            drop(std::move(placement).consume());
            return false;
        },
        [](auto refused) noexcept {
            auto const region = std::move(refused.region).consume();
            fixy::View<std::byte const> const bytes =
                region.template view<std::byte const>().expect("the region is whole pages");
            return refused.error != Errno{}
                && bytes.walk().all_of([](std::byte byte) noexcept { return byte == kCallerByte; });
        });
}

// Node 253 is the last node that a NumaNodeId names, and no shipped machine
// has it.  The kernel refuses it, and each mint gives back the error of the
// kernel and the region of the caller with its bytes.
[[nodiscard]] int the_mints_refuse_a_node_the_machine_lacks() {
    BgCtx ctx{eff::testing::bg()};
    constexpr fixy::NumaNodeId lacking = fixy::NumaNodeId::constant<253>();
    bool const is_placement_back =
        gives_the_region_back(fixy::numa::mint_numa_placement(ctx, write_as_caller(map_two_pages(ctx)), lacking));
    bool const is_policy_back = gives_the_region_back(fixy::numa::mint_numa_policy<fixy::NumaPolicy::preferred>(
        ctx, write_as_caller(map_two_pages(ctx)), fixy::numa_node_set_of(lacking)));
    if (!is_placement_back || !is_policy_back) {
        fixy::report(fixy::Sink::Err,
                     "a mint over node 253 lost the region of the caller (placement kept {}, policy kept {})\n",
                     is_placement_back, is_policy_back);
        return 1;
    }
    return 0;
}

// The nodes that the cpuset of the process allows.  Each process may use one
// node at least.
[[nodiscard]] fixy::NumaNodeSet allowed_nodes(BgCtx const& ctx) noexcept {
    return fixy::numa::read_allowed_numa_nodes(ctx).match(
        [](fixy::NumaNodeSet nodes) noexcept { return nodes; },
        [](fixy::numa::NumaQueryError) noexcept { return fixy::NumaNodeSet{}; });
}

// The sums of numa_hit and numa_foreign over some nodes (fixy/os/NumaCounters.h).
struct CounterSums {
    std::uint64_t hit = 0;
    std::uint64_t foreign = 0;
};

// The sums over the nodes of a mask, or no value when the read of a node
// fails.  Complexity: one read of a file for each node of the mask.
[[nodiscard]] fixy::Option<CounterSums> sum_counters(BgCtx const& ctx, fixy::NumaNodeSet const& nodes) noexcept {
    CounterSums sums{};
    bool is_whole = true;
    nodes.with_keys([&ctx, &sums, &is_whole](auto const& keys) noexcept {
        for (fixy::NumaNodeId const node : keys) {
            fixy::numa::read_allocation_counters(ctx, node).match(
                [&sums](fixy::numa::NodeAllocationCounters counters) noexcept {
                    sums.hit += counters.hit;
                    sums.foreign += counters.foreign;
                },
                [&is_whole](fixy::numa::NumaQueryError) noexcept { is_whole = false; });
        }
    });
    if (!is_whole) return fixy::none;
    return fixy::Option<CounterSums>::some(sums);
}

// What a case saw of the pages that a policy sent to the nodes of a mask: the
// count that the policy sent there, the count that the census found there,
// and the growth of the sums of the counters of those nodes over the write of
// the pages.  The growth has no value when a read of the counters failed.
struct PlacementSeen {
    std::size_t sent = 0;
    std::size_t found = 0;
    fixy::Option<CounterSums> growth{};
};

// The verdict on the pages of a case.
enum class PlacementVerdict : std::uint8_t {
    // The census found each page that the policy sent.
    placed,
    // The kernel gave a page to another node, and numa_foreign counts it.
    fell_back,
    // A page is not where the policy sent it, and numa_foreign does not
    // count it.
    misplaced,
    // A page is not where the policy sent it, and the counters did not count
    // the pages of the case, as a kernel with vm.numa_stat at 0 does.
    uncounted,
};

// Each page that the policy sent to a node counts in numa_hit of that node, or
// in numa_foreign of that node when it went to another node.  So a page is
// missing with no fault of the door only when numa_foreign grew by at least
// the count of the missing pages.
[[nodiscard]] constexpr PlacementVerdict judge_placement(PlacementSeen const& seen) noexcept {
    if (seen.found >= seen.sent) return PlacementVerdict::placed;
    std::uint64_t const missing = seen.sent - seen.found;
    return seen.growth.match(
        [&seen, missing](CounterSums const& growth) noexcept {
            if (growth.hit + growth.foreign < seen.sent) return PlacementVerdict::uncounted;
            return growth.foreign >= missing ? PlacementVerdict::fell_back : PlacementVerdict::misplaced;
        },
        []() noexcept { return PlacementVerdict::uncounted; });
}

// The census of the pages of a region after the test wrote each byte, the
// growth of the counters of the nodes of a mask over the write, and whether
// the kernel holds the policy that the case asked for the range.  The region
// leaves its proof, and the kernel keeps the policy of the range.
struct TouchedRegion {
    fixy::numa::PageNodeCensus census{};
    fixy::Option<CounterSums> growth{};
    bool holds_policy = false;
};

template <class Proof>
[[nodiscard]] TouchedRegion touch_region(BgCtx const& ctx, Proof&& placement, fixy::NumaNodeSet const& counted,
                                         fixy::numa::RangeMemoryPolicy const& asked, fixy::TextView policy) noexcept {
    auto region = std::move(placement).consume().consume();
    fixy::View<std::byte> const bytes = region.template view<std::byte>().expect("the region is whole pages");
    bool const holds_policy = reads_back(ctx, bytes, asked, policy);
    fixy::Option<CounterSums> const before = sum_counters(ctx, counted);
    fixy::fill(bytes, std::byte{0x5a});
    fixy::Option<CounterSums> const after = sum_counters(ctx, counted);
    fixy::Option<CounterSums> const growth = before.match(
        [&after](CounterSums const& first) noexcept {
            return after.match(
                [&first](CounterSums const& last) noexcept {
                    return fixy::Option<CounterSums>::some(
                        CounterSums{.hit = last.hit >= first.hit ? last.hit - first.hit : 0,
                                    .foreign = last.foreign >= first.foreign ? last.foreign - first.foreign : 0});
                },
                []() noexcept { return fixy::Option<CounterSums>{}; });
        },
        []() noexcept { return fixy::Option<CounterSums>{}; });
    return TouchedRegion{
        .census = fixy::numa::census_page_nodes(ctx, bytes).expect("the kernel answers the census of a mapped range"),
        .growth = growth,
        .holds_policy = holds_policy};
}

// The return of a case for a verdict: 0 for a page on its node or a counted
// fallback, kSkip when the counters counted nothing, and 1 for a misplaced
// page.  A fallback writes a line, so a run of the suite shows it.
[[nodiscard]] int result_of_verdict(PlacementVerdict verdict, fixy::TextView policy) noexcept {
    switch (verdict) {
        case PlacementVerdict::placed:
            return 0;
        case PlacementVerdict::fell_back:
            fixy::report(fixy::Sink::Err, "[fallback] the kernel gave a page of the {} policy to another node\n",
                         policy);
            return 0;
        case PlacementVerdict::uncounted:
            fixy::report(fixy::Sink::Err,
                         "[skipped] a page of the {} policy is off its node, and the counters of the "
                         "node did not count the pages\n",
                         policy);
            return kSkip;
        case PlacementVerdict::misplaced:
            return 1;
        default:
            return 1;
    }
}

// The verdict accepts a page off its node only when numa_foreign counts it.
// The first fallback below is the case that the census of the old test refused:
// one page of two off the node, with numa_foreign of the node one higher.
[[nodiscard]] int the_verdict_accepts_only_a_counted_fallback() {
    CounterSums const counted_fallback{.hit = 1, .foreign = 1};
    CounterSums const no_fallback{.hit = 2, .foreign = 0};
    bool const is_placed = judge_placement({.sent = 2, .found = 2}) == PlacementVerdict::placed;
    bool const is_fallback =
        judge_placement({.sent = 2, .found = 1, .growth = fixy::Option<CounterSums>::some(counted_fallback)})
        == PlacementVerdict::fell_back;
    bool const is_misplaced =
        judge_placement({.sent = 2, .found = 1, .growth = fixy::Option<CounterSums>::some(no_fallback)})
        == PlacementVerdict::misplaced;
    bool const is_uncounted =
        judge_placement({.sent = 2, .found = 0, .growth = fixy::Option<CounterSums>::some(CounterSums{})})
        == PlacementVerdict::uncounted;
    bool const is_unread = judge_placement({.sent = 2, .found = 1}) == PlacementVerdict::uncounted;
    if (!is_placed || !is_fallback || !is_misplaced || !is_uncounted || !is_unread) {
        fixy::report(fixy::Sink::Err,
                     "the placement verdict is wrong (placed {}, fallback {}, misplaced {}, uncounted {}, unread {})\n",
                     is_placed, is_fallback, is_misplaced, is_uncounted, is_unread);
        return 1;
    }
    return 0;
}

[[nodiscard]] int the_allowed_nodes_are_not_empty() {
    BgCtx ctx{eff::testing::bg()};
    if (allowed_nodes(ctx).is_empty()) {
        fixy::report(fixy::Sink::Err, "the process has no allowed node, or the status gave none\n");
        return 1;
    }
    return 0;
}

// The count of the pages of a census on the nodes of a mask.  Complexity:
// linear in the nodes of the mask.
[[nodiscard]] std::size_t pages_on_nodes(fixy::numa::PageNodeCensus const& census,
                                         fixy::NumaNodeSet const& nodes) noexcept {
    return nodes.with_keys([&census](auto const& keys) noexcept {
        std::size_t pages = 0;
        for (fixy::NumaNodeId const node : keys) {
            pages += census.pages_on(node);
        }
        return pages;
    });
}

// An interleave over the allowed nodes sends the pages of a region to each of
// them in turn, so each allowed node gets a page, or numa_foreign of the node
// counts the page that went to another node.  No page is off the allowed
// nodes, because the kernel takes no page of a node that the cpuset refuses.
[[nodiscard]] int an_interleaved_region_spreads_over_its_nodes() {
    BgCtx ctx{eff::testing::bg()};
    fixy::NumaNodeSet const nodes = allowed_nodes(ctx);
    auto placed = fixy::numa::mint_numa_policy<fixy::NumaPolicy::interleave>(ctx, map_two_pages(ctx), nodes);
    if (placed.is_err()) {
        Errno const error = end_placed(std::move(placed));
        if (is_machine_refusal(error)) return kSkip;
        fixy::report(fixy::Sink::Err, "an interleave over the allowed nodes failed (errno {})\n",
                     foundation::os::error_number(error));
        return 1;
    }
    auto placement = std::move(placed).expect("the interleave succeeded");
    if (!(placement.nodes() == nodes)) {
        fixy::report(fixy::Sink::Err, "the interleave proof states a mask that the mint was not given\n");
        return 1;
    }
    fixy::numa::RangeMemoryPolicy const asked{.kind = fixy::numa::RangePolicyKind::interleave, .nodes = nodes};
    TouchedRegion const touched = touch_region(ctx, std::move(placement), nodes, asked, fixy::TextView{"interleaved"});
    if (!touched.holds_policy) return 1;
    std::size_t const nodes_with_a_page = nodes.with_keys([&touched](auto const& keys) noexcept {
        std::size_t count = 0;
        for (fixy::NumaNodeId const node : keys) {
            if (touched.census.pages_on(node) != 0) ++count;
        }
        return count;
    });
    std::size_t const on_mask = pages_on_nodes(touched.census, nodes);
    if (on_mask != touched.census.pages()) {
        fixy::report(fixy::Sink::Err, "an interleave put {} of {} pages on its {} allowed nodes\n", on_mask,
                     touched.census.pages(), nodes.size());
        return 1;
    }
    std::size_t const expected_nodes = nodes.size() < 2 ? nodes.size() : 2;
    PlacementVerdict const verdict =
        judge_placement({.sent = expected_nodes, .found = nodes_with_a_page, .growth = touched.growth});
    if (verdict == PlacementVerdict::misplaced) {
        fixy::report(fixy::Sink::Err,
                     "an interleave put pages on {} of {} nodes, and numa_foreign of the nodes counts no fallback\n",
                     nodes_with_a_page, expected_nodes);
    }
    return result_of_verdict(verdict, fixy::TextView{"interleave"});
}

// A preferred policy over one allowed node sends each page to that node, or
// numa_foreign of the node counts the page that went to another node.  No page
// is off the allowed nodes.  kind is the kind that the kernel gives for the
// policy Policy, which is preferred or preferred_many.  A kernel before 5.15
// refuses preferred_many with einval, and the case skips.
template <fixy::NumaPolicy Policy>
[[nodiscard]] int a_preferred_region_is_on_its_node(fixy::numa::RangePolicyKind kind) {
    BgCtx ctx{eff::testing::bg()};
    fixy::NumaNodeSet const allowed = allowed_nodes(ctx);
    if (allowed.is_empty()) return 1;
    fixy::NumaNodeId const node = allowed.with_keys([](auto const& keys) noexcept {
        fixy::NumaNodeId last = fixy::NumaNodeId::constant<0>();
        for (fixy::NumaNodeId const held : keys) {
            last = held;
        }
        return last;
    });
    fixy::NumaNodeSet const one_node = fixy::numa_node_set_of(node);
    auto placed = fixy::numa::mint_numa_policy<Policy>(ctx, map_two_pages(ctx), one_node);
    if (placed.is_err()) {
        Errno const error = end_placed(std::move(placed));
        if (is_machine_refusal(error)) return kSkip;
        fixy::report(fixy::Sink::Err, "a preferred policy over node {} failed (errno {})\n", node.raw(),
                     foundation::os::error_number(error));
        return 1;
    }
    fixy::numa::RangeMemoryPolicy const asked{.kind = kind, .nodes = one_node};
    TouchedRegion const touched =
        touch_region(ctx, std::move(placed).expect("the policy was set"), one_node, asked, fixy::TextView{"preferred"});
    if (!touched.holds_policy) return 1;
    fixy::numa::PageNodeCensus const& census = touched.census;
    if (pages_on_nodes(census, allowed) != census.pages()) {
        fixy::report(fixy::Sink::Err, "a preferred region has a page off the allowed nodes\n");
        return 1;
    }
    PlacementVerdict const verdict =
        judge_placement({.sent = census.pages(), .found = census.pages_on(node), .growth = touched.growth});
    if (verdict == PlacementVerdict::misplaced) {
        fixy::report(fixy::Sink::Err,
                     "a preferred region has {} of its {} pages off node {}, and numa_foreign of the node counts no "
                     "fallback\n",
                     census.pages_off(node), census.pages(), node.raw());
    }
    return result_of_verdict(verdict, fixy::TextView{"preferred"});
}

// The policy mint refuses an empty mask and a preferred policy over two
// nodes before it calls the kernel.
[[nodiscard]] int the_policy_mint_refuses_a_bad_mask() {
    BgCtx ctx{eff::testing::bg()};
    Errno const empty = end_placed(
        fixy::numa::mint_numa_policy<fixy::NumaPolicy::interleave>(ctx, map_two_pages(ctx), fixy::NumaNodeSet{}));
    fixy::NumaNodeSet two_nodes{};
    two_nodes.set(fixy::NumaNodeId::constant<0>());
    two_nodes.set(fixy::NumaNodeId::constant<1>());
    Errno const preferred =
        end_placed(fixy::numa::mint_numa_policy<fixy::NumaPolicy::preferred>(ctx, map_two_pages(ctx), two_nodes));
    if (empty != Errno::einval || preferred != Errno::einval) {
        fixy::report(fixy::Sink::Err, "the policy mint did not refuse an empty mask or two preferred nodes\n");
        return 1;
    }
    return 0;
}

// The thread policy door refuses a policy that set_mempolicy does not take
// before it calls the kernel: first_touch with a node, preferred with two
// nodes, and an interleave with no node.
[[nodiscard]] int the_thread_policy_door_refuses_a_bad_policy() {
    using fixy::numa::ThreadMemoryPolicy;
    using fixy::numa::ThreadPolicyKind;
    BgCtx ctx{eff::testing::bg()};
    fixy::NumaNodeSet two_nodes{};
    two_nodes.set(fixy::NumaNodeId::constant<0>());
    two_nodes.set(fixy::NumaNodeId::constant<1>());
    fixy::NumaNodeSet const one_node = fixy::numa_node_set_of(fixy::NumaNodeId::constant<0>());
    auto const touch = fixy::numa::set_thread_memory_policy(
        ctx, ThreadMemoryPolicy{.kind = ThreadPolicyKind::first_touch, .nodes = one_node});
    auto const preferred = fixy::numa::set_thread_memory_policy(
        ctx, ThreadMemoryPolicy{.kind = ThreadPolicyKind::preferred, .nodes = two_nodes});
    auto const empty = fixy::numa::set_thread_memory_policy(
        ctx, ThreadMemoryPolicy{.kind = ThreadPolicyKind::interleave, .nodes = fixy::NumaNodeSet{}});
    if (error_of(touch) != Errno::einval || error_of(preferred) != Errno::einval || error_of(empty) != Errno::einval) {
        fixy::report(fixy::Sink::Err, "the thread policy door did not refuse a policy that the kernel refuses\n");
        return 1;
    }
    return 0;
}

// The thread policy reads back as the door set it.  The case reads the policy
// of the thread, sets a policy of the kind over the allowed nodes, reads it,
// sets the first policy back and reads that.  A policy of a launcher that the
// door does not name skips the case.
[[nodiscard]] int the_thread_policy_reads_back_as_set(fixy::numa::ThreadPolicyKind kind) {
    using fixy::numa::ThreadMemoryPolicy;
    BgCtx ctx{eff::testing::bg()};
    auto first_read = fixy::numa::read_thread_memory_policy(ctx);
    if (first_read.is_err()) {
        if (error_of(first_read) == Errno::eopnotsupp) return kSkip;
        // qemu user mode has no get_mempolicy, and it answers enosys.  A
        // kernel of each shipped host answers the read.
        if (kIsUnderEmulator && error_of(first_read) == Errno::enosys) {
            fixy::report(fixy::Sink::Err, "[skipped] the read of the thread policy (qemu-user has no get_mempolicy)\n");
            return kSkip;
        }
        fixy::report(fixy::Sink::Err, "the read of the thread policy failed (errno {})\n",
                     foundation::os::error_number_of(first_read));
        return 1;
    }
    ThreadMemoryPolicy const first = std::move(first_read).expect("the read gave the policy");
    ThreadMemoryPolicy const wanted{.kind = kind, .nodes = allowed_nodes(ctx)};
    auto const set = fixy::numa::set_thread_memory_policy(ctx, wanted);
    if (set.is_err()) {
        if (is_machine_refusal(error_of(set))) return kSkip;
        fixy::report(fixy::Sink::Err, "the set of the kind {} of the thread failed (errno {})\n",
                     static_cast<std::uint8_t>(kind), foundation::os::error_number_of(set));
        return 1;
    }
    bool const is_wanted = fixy::numa::read_thread_memory_policy(ctx).match(
        [&wanted](ThreadMemoryPolicy read) noexcept { return read == wanted; }, [](Errno) noexcept { return false; });
    bool const is_back = fixy::numa::set_thread_memory_policy(ctx, first).is_ok();
    bool const is_first = fixy::numa::read_thread_memory_policy(ctx).match(
        [&first](ThreadMemoryPolicy read) noexcept { return read == first; }, [](Errno) noexcept { return false; });
    if (!is_wanted || !is_back || !is_first) {
        fixy::report(fixy::Sink::Err,
                     "the thread policy of the kind {} did not read back as set (wanted {}, back {}, first {})\n",
                     static_cast<std::uint8_t>(kind), is_wanted, is_back, is_first);
        return 1;
    }
    return 0;
}

// A new anonymous range has no policy of its own, so it follows the policy of
// its thread, and the read gives no node.  An empty range gives not_mapped
// with no call.
[[nodiscard]] int a_new_range_follows_its_thread() {
    BgCtx ctx{eff::testing::bg()};
    auto region = map_two_pages(ctx).consume();
    fixy::View<std::byte const> const bytes =
        std::as_const(region).template view<std::byte const>().expect("the region is whole pages");
    // qemu user mode has no get_mempolicy, and it answers enosys.
    bool const has_no_call = fixy::numa::read_range_memory_policy(ctx, bytes)
                                 .is_err_and([](fixy::numa::RangePolicyRefusal const& refusal) noexcept {
                                     return refusal.error == Errno::enosys;
                                 });
    if (kIsUnderEmulator && has_no_call) {
        fixy::report(fixy::Sink::Err, "[skipped] the read of a range policy (qemu-user has no get_mempolicy)\n");
        return kSkip;
    }
    fixy::numa::RangeMemoryPolicy const follows{};
    if (!reads_back(ctx, bytes, follows, fixy::TextView{"new"})) return 1;
    auto const empty = fixy::numa::read_range_memory_policy(ctx, fixy::View<std::byte const>{});
    fixy::numa::RangePolicyRefusal const not_mapped{.fault = fixy::numa::RangePolicyFault::not_mapped,
                                                    .error = Errno::efault};
    if (!empty.is_err_and(
            [&not_mapped](fixy::numa::RangePolicyRefusal const& refusal) noexcept { return refusal == not_mapped; })) {
        fixy::report(fixy::Sink::Err, "the read of an empty range was not refused as not_mapped\n");
        return 1;
    }
    return 0;
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[unmaps-page-binds]: the test unmaps a page and binds one page of two with raw calls")
#include <linux/mempolicy.h>
#include <sys/mman.h>
#include <sys/syscall.h>

namespace {

// The refusal of the read of the policy of `bytes` bytes at a raw address.
[[nodiscard]] fixy::Result<fixy::numa::RangeMemoryPolicy, fixy::numa::RangePolicyRefusal>
read_raw_range(BgCtx const& ctx, void const* first, std::size_t bytes) noexcept {
    return fixy::detail::get_mempolicy_sys(fixy::mint_grant_key<fixy::atom::syscall::SyscallId::get_mempolicy>(ctx),
                                           first, bytes);
}

// A page that the process mapped and unmapped gives not_mapped with efault.
// A range of two pages with a bind on its first page alone gives ends_differ.
[[nodiscard]] int an_unmapped_page_and_two_ends_are_refused() {
    BgCtx ctx{eff::testing::bg()};
    std::size_t const page = page_bytes();
    void* const gone = ::mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CRUCIBLE_FATAL_INVARIANT(gone != MAP_FAILED && ::munmap(gone, page) == 0);
    auto const unmapped = read_raw_range(ctx, gone, page);
    bool const is_not_mapped = unmapped.is_err_and([](fixy::numa::RangePolicyRefusal const& refusal) noexcept {
        return refusal.fault == fixy::numa::RangePolicyFault::not_mapped && refusal.error == Errno::efault;
    });
    if (!is_not_mapped) {
        fixy::report(fixy::Sink::Err, "the read of an unmapped page was not refused as not_mapped\n");
        return 1;
    }

    void* const pair = ::mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CRUCIBLE_FATAL_INVARIANT(pair != MAP_FAILED);
    unsigned long node_zero = 1UL;
    long const bound = ::syscall(SYS_mbind, pair, page, MPOL_BIND, &node_zero, sizeof(node_zero) * CHAR_BIT + 1, 0U);
    int status = 0;
    if (bound != 0) {
        status = kSkip;
    } else {
        auto const split = read_raw_range(ctx, pair, 2 * page);
        bool const is_split = split.is_err_and([](fixy::numa::RangePolicyRefusal const& refusal) noexcept {
            return refusal.fault == fixy::numa::RangePolicyFault::ends_differ;
        });
        if (!is_split) {
            fixy::report(fixy::Sink::Err, "a range with a bind on its first page alone was not refused\n");
            status = 1;
        }
    }
    CRUCIBLE_FATAL_INVARIANT(::munmap(pair, 2 * page) == 0);
    return status;
}

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() {
    int const refusals = the_mint_refuses_an_empty_region() + the_mints_refuse_a_node_the_machine_lacks()
                       + the_policy_mint_refuses_a_bad_mask() + the_allowed_nodes_are_not_empty()
                       + the_thread_policy_door_refuses_a_bad_policy() + the_verdict_accepts_only_a_counted_fallback();
    if (refusals != 0) return 1;
    using fixy::numa::ThreadPolicyKind;
    int const thread_policy = the_thread_policy_reads_back_as_set(ThreadPolicyKind::interleave);
    if (thread_policy != 0 && thread_policy != kSkip) return 1;
    int const thread_many = the_thread_policy_reads_back_as_set(ThreadPolicyKind::preferred_many);
    if (thread_many != 0 && thread_many != kSkip) return 1;
    int const new_range = a_new_range_follows_its_thread();
    if (new_range != 0 && new_range != kSkip) return 1;
    if (new_range == 0) {
        int const refused = an_unmapped_page_and_two_ends_are_refused();
        if (refused != 0 && refused != kSkip) return 1;
    }
    int const interleaved = an_interleaved_region_spreads_over_its_nodes();
    if (interleaved != 0 && interleaved != kSkip) return 1;
    using fixy::NumaPolicy;
    using fixy::numa::RangePolicyKind;
    int const preferred = a_preferred_region_is_on_its_node<NumaPolicy::preferred>(RangePolicyKind::preferred);
    if (preferred != 0 && preferred != kSkip) return 1;
    int const many = a_preferred_region_is_on_its_node<NumaPolicy::preferred_many>(RangePolicyKind::preferred_many);
    if (many != 0 && many != kSkip) return 1;

    int const bound = a_bound_region_is_on_its_node();
    if (bound == kSkip) return 0;
    if (bound != 0) return 1;
    int const admits = the_proof_admits_only_its_node();
    if (admits != 0 && admits != kSkip) return 1;

    std::printf("test_os_numa_placement: a bound region is on its node, and the mint refuses three bad calls\n");
    return 0;
}

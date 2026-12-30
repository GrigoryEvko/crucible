// A host that refuses the memory of the facts of a host (fixy/os/Topology.h and fixy/os/HostProfile.h).
//
// The program links with a wrapper of the take of the heap that can refuse, and of its second request.  A case makes one
// load again and again.  The wrapper refuses the first request of the first load and each later one, as a host at its
// limit does, then the second request of the second load, and so on.  Each refused load gives an error, and the first
// load with fewer requests than the refused one gives its value.  The leak check of a sanitizer proves that a refused
// load keeps no block.
//
//   - A refused try_append of a SegmentList changes nothing in the list.
//   - list_entries gives the step memory with enomem.
//   - The probe of a planted tree gives the refusal of each of its takes.
//   - The defaults of a profile, the parse of its text and the load of its file do the same.

#include "shape_tree.h"

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/HostProfile.h>
#include <fixy/os/Topology.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Grow.h>
#include <foundation/core/SegmentList.h>
#include <foundation/os/Directory.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace ft = ::fixy::topology;
namespace os = ::foundation::os;

using shape_tree::kTest;
using shape_tree::ShapeTree;
using HeapTake = ::foundation::core::Result<void*, ::foundation::alloc::AllocError>;

// True while a load runs.
constinit bool counts_requests = false;
// The requests that the load made, and the first one that the host refuses.
constinit std::uint32_t requests_of_the_load = 0;
constinit std::uint32_t refused_request = 0;

// Counts a request of the load, and tells whether the host refuses it.
[[nodiscard]] bool refuses_this_request() noexcept {
    if (!counts_requests) return false;
    ++requests_of_the_load;
    return requests_of_the_load >= refused_request;
}

// The second request of the heap for a take that the first one refused.
[[nodiscard]] bool refuses_the_second_request() noexcept {
    return counts_requests && requests_of_the_load >= refused_request;
}

// The answer of a wrapper: the refusal, or what the door gives.
template <class Refusal, class Ask>
[[nodiscard]] auto answer(bool is_refused, Refusal refusal, Ask ask) noexcept -> decltype(ask()) {
    if (is_refused) return refusal;
    return ask();
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[linker-wrap-facts-memory]: the linker wrap of the doors to the heap refuses the requests of a load")
extern "C" {
void* __real__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
HeapTake __real__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void* __wrap__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
HeapTake __wrap__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;

void* __wrap__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return answer(refuses_this_request(), nullptr, [bytes, alignment] noexcept {
        return __real__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
            bytes, alignment);
    });
}
HeapTake __wrap__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return answer(
        refuses_the_second_request(), ::fixy::err(::foundation::alloc::AllocError::out_of_memory),
        [bytes, alignment] noexcept {
            return __real__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
                bytes, alignment);
        });
}
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// Makes the load with each of its requests refused in turn, and then with none refused.  The load gives true for its
// value and false for the refusal.  Gives the count of the requests.  Complexity: quadratic in the requests.
template <class Load>
[[nodiscard]] std::uint32_t refuse_each_request(Load const& load) {
    for (refused_request = 1;; ++refused_request) {
        requests_of_the_load = 0;
        counts_requests = true;
        bool const is_loaded = load();
        counts_requests = false;
        bool const is_refused = requests_of_the_load >= refused_request;
        CRUCIBLE_TEST_ASSERT(kTest, is_loaded == !is_refused);
        if (!is_refused) return requests_of_the_load;
    }
}

// Two packages with one L3 group and one node each, and four cores with two CPUs each.
void plant_two_packages(ShapeTree const& tree) {
    tree.write("devices/system/cpu/present", "0-7");
    for (std::uint32_t cpu = 0; cpu < 8; ++cpu) {
        std::uint32_t const core = cpu / 2;
        std::uint32_t const package = cpu / 4;
        shape_tree::PlantText const siblings = ShapeTree::range(core * 2, core * 2 + 1);
        shape_tree::PlantText const group = ShapeTree::range(package * 4, package * 4 + 3);
        tree.cpu(cpu, package, core, siblings.view());
        tree.cache(cpu, 0, 1, "Data", "32K", siblings.view());
        tree.cache(cpu, 1, 3, "Unified", "32768K", group.view());
        tree.topology_file(cpu, "die_cpus_list", group.view());
    }
    tree.node(0, "0-3", "10 32");
    tree.node(1, "4-7", "32 10");
    tree.make_directory("kernel/mm/hugepages/hugepages-2048kB");
}

// The first append that needs a new segment gets the refusal.  The list keeps its elements, and a later append works.
void a_refused_append_changes_nothing() {
    ::foundation::core::SegmentList<std::uint64_t> list{};
    refused_request = 1;
    counts_requests = true;
    bool const is_first_refused = list.try_append(kTest.cap().alloc, std::uint64_t{0}).is_err();
    counts_requests = false;
    CRUCIBLE_TEST_ASSERT(kTest, is_first_refused && list.size() == 0 && list.last().is_none());
    std::uint64_t count = 0;
    requests_of_the_load = 0;
    list.append(kTest.cap().alloc, std::uint64_t{0});
    counts_requests = true;
    while (list.try_append(kTest.cap().alloc, count + 1).is_ok())
        ++count;
    counts_requests = false;
    CRUCIBLE_TEST_ASSERT(kTest, count > 0 && requests_of_the_load == 1 && list.size() == count + 1);
    CRUCIBLE_TEST_ASSERT(kTest, list.try_append(kTest.cap().alloc, count + 1).is_ok());
    std::uint64_t expected = 0;
    for (std::uint64_t const element : list) {
        CRUCIBLE_TEST_ASSERT(kTest, element == expected);
        ++expected;
    }
    CRUCIBLE_TEST_ASSERT(kTest, expected == count + 2);
    ::fixy::check::pass(kTest, "  a_refused_append_changes_nothing: PASSED\n");
}

void a_refused_listing_gives_its_memory_step(ShapeTree const& tree) {
    os::PathText<::fixy::kPathBytes> path{};
    path.append(tree.root()).expect("the root of the tree is a path");
    path.append(::fixy::TextView{"/devices/system/cpu"}).expect("the directory of the CPUs is a path");
    auto const directory = os::mint_absolute_path_text(path).expect("the root of the tree is absolute");
    std::uint32_t const requests = refuse_each_request([&directory] noexcept {
        return os::list_entries(kTest.cap().alloc, kTest.cap().io, kTest.cap().block, directory.c_text(),
                                os::EntryBound::constant<64>())
            .match([](os::EntryList /*entries*/) noexcept { return true; },
                   [](os::ListingError error) noexcept {
                       CRUCIBLE_TEST_ASSERT(
                           kTest,
                           error == os::ListingError{.step = os::ListingStep::memory, .error = os::Errno::enomem});
                       return false;
                   });
    });
    // The segments of the entries, their order and the scratch of the sort.
    CRUCIBLE_TEST_ASSERT(kTest, requests >= 3);
    ::fixy::check::pass(kTest, "  a_refused_listing_gives_its_memory_step: PASSED for {} requests\n", requests);
}

void a_refused_probe_gives_no_topology(ShapeTree const& tree) {
    shape_tree::TreeCtx const ctx{shape_tree::eff::testing::test()};
    ft::Topology const whole = shape_tree::probe(tree);
    CRUCIBLE_TEST_ASSERT(kTest, whole.source() == ft::Topology::Source::Sysfs && whole.numa_nodes() == 2);
    std::uint32_t const requests = refuse_each_request([&ctx, &tree, &whole] noexcept {
        return ft::try_probe_topology_tree(ctx, tree.root())
            .match(
                [&whole](ft::Topology probed) noexcept {
                    CRUCIBLE_TEST_ASSERT(kTest, probed.source() == ft::Topology::Source::Sysfs);
                    CRUCIBLE_TEST_ASSERT(kTest, ft::host_identity_of(probed, "a kernel")
                                                    == ft::host_identity_of(whole, "a kernel"));
                    return true;
                },
                [](::fixy::AllocError /*refused*/) noexcept { return false; });
    });
    // More than one request for each CPU.
    CRUCIBLE_TEST_ASSERT(kTest, requests > 8);
    ::fixy::check::pass(kTest, "  a_refused_probe_gives_no_topology: PASSED for {} requests\n", requests);
}

// Gives true for a profile of the origin, and false for the refusal.
[[nodiscard]] bool is_profile_of(ft::ProfileTake<ft::HostProfile> loaded, ft::ProfileOrigin origin) noexcept {
    return std::move(loaded).match(
        [origin](ft::HostProfile profile) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, profile.origin() == origin);
            return true;
        },
        [](::fixy::AllocError /*refused*/) noexcept { return false; });
}

void a_refused_profile_gives_no_profile(ShapeTree const& tree) {
    ft::Topology const topology = shape_tree::probe(tree);
    ft::HostIdentity const identity = ft::host_identity_of(topology, "a kernel");
    ft::HostProfile const measured = ft::HostProfile::measured_of(kTest.cap().alloc, identity, topology.l3_groups());
    ::foundation::core::HeapText const text =
        ft::format_host_profile(kTest.cap().alloc, measured).expect("a profile of two groups fits its capacity");
    std::uint32_t const of_defaults = refuse_each_request([&topology] noexcept {
        return is_profile_of(
            ft::try_load_host_profile_in(kTest.cap().io, kTest.cap().block, kTest.cap().alloc, topology, ::fixy::none),
            ft::ProfileOrigin::Defaults);
    });
    tree.write("profile", text.view());
    os::PathText<::fixy::kPathBytes> path{};
    path.append(tree.root()).expect("the root of the tree is a path");
    path.append(::fixy::TextView{"/profile"}).expect("the file of the profile is a path");
    auto const file = os::mint_absolute_path_text(path).expect("the root of the tree is absolute");
    std::uint32_t const of_the_file = refuse_each_request([&topology, &identity, &file] noexcept {
        return is_profile_of(ft::try_load_host_profile(kTest.cap().io, kTest.cap().block, kTest.cap().alloc,
                                                       file.c_text(), topology, identity),
                             ft::ProfileOrigin::Measured);
    });
    // The defaults take the groups and the matrix.  The load of the file also takes its text and the groups of the parse.
    CRUCIBLE_TEST_ASSERT(kTest, of_defaults == 2 && of_the_file == 4);
    ::fixy::check::pass(kTest, "  a_refused_profile_gives_no_profile: PASSED\n");
}

}  // namespace

int main() {
    ShapeTree const tree{};
    plant_two_packages(tree);
    a_refused_append_changes_nothing();
    a_refused_listing_gives_its_memory_step(tree);
    a_refused_probe_gives_no_topology(tree);
    a_refused_profile_gives_no_profile(tree);
    ::fixy::check::pass(kTest, "test_host_facts_refused: PASSED\n");
    return 0;
}

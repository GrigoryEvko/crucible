#pragma once

// A planted sysfs tree of a shape of host, for the tests of the CPU map of
// fixy/os/Topology.h and of the host profile of fixy/os/HostProfile.h.  The
// tree lives in a scratch directory, removed when the object goes out of
// scope.  Each write makes the directories of its path, and each write is a
// check of the test.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Topology.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PathText.h>

#include "../scratch_dir.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace shape_tree {

namespace eff = ::foundation::effects;

inline constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The context of a probe of a planted tree.
using TreeCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;

// A text of a planted tree: a path or the contents of a file.
using PlantText = ::fixy::FixedText<128>;

class ShapeTree {
public:
    ShapeTree()
        : scratch_{crucible::test::make_scratch_directory(kTest).expect("the test makes a scratch directory")} {}

    ShapeTree(ShapeTree const&) = delete("the tree owns one directory on disk");
    ShapeTree& operator=(ShapeTree const&) = delete("the tree owns one directory on disk");

    // Writes the contents and a line end to the file at the path under the
    // root, after the directories of the path.
    void write(::fixy::TextView path, ::fixy::TextView contents) const {
        make_parents(path);
        PathText const file = path_of(path);
        using WriteTruncate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteTruncate>;
        bool const is_written =
            ::fixy::fs::mint_file_at<WriteTruncate>(kTest, scratch_.ref(), file.c_text())
                .match(
                    [contents](::fixy::Linear<::fixy::fs::FileOf<WriteTruncate>> opened) noexcept {
                        ::fixy::fs::FileOf<WriteTruncate> const held = std::move(opened).consume();
                        return ::fixy::fs::write_full(kTest, held.ref(), contents).is_ok()
                            && ::fixy::fs::write_full(kTest, held.ref(), ::fixy::TextView{"\n"}).is_ok();
                    },
                    [](::foundation::os::Errno) noexcept { return false; });
        CRUCIBLE_TEST_ASSERT(kTest, is_written);
    }

    // Makes the directory at the path under the root, with its parents.
    void make_directory(::fixy::TextView path) const {
        make_parents(path);
        make_one(path);
    }

    // The core, the package and the SMT siblings of a CPU.
    void cpu(std::uint32_t cpu, std::uint32_t package, std::uint32_t core, ::fixy::TextView siblings) const {
        PlantText const package_text = number(package);
        PlantText const core_text = number(core);
        cpu_file(cpu, "topology/physical_package_id", package_text.view());
        cpu_file(cpu, "topology/core_id", core_text.view());
        cpu_file(cpu, "topology/thread_siblings_list", siblings);
    }

    // One cache index of a CPU.
    void cache(std::uint32_t cpu, std::uint32_t index, std::uint32_t level, ::fixy::TextView type,
               ::fixy::TextView size, ::fixy::TextView shared) const {
        PlantText const directory = around("cache/index", index, "/");
        PlantText const level_text = number(level);
        index_file(cpu, directory, "level", level_text.view());
        index_file(cpu, directory, "type", type);
        index_file(cpu, directory, "size", size);
        index_file(cpu, directory, "coherency_line_size", "64");
        index_file(cpu, directory, "shared_cpu_list", shared);
    }

    // A file of the topology directory of a CPU, such as die_cpus_list.
    void topology_file(std::uint32_t cpu, ::fixy::TextView leaf, ::fixy::TextView contents) const {
        PlantText path{};
        path.append(::fixy::TextView{"topology/"}).expect("a planted path fits 128 characters");
        path.append(leaf).expect("a planted path fits 128 characters");
        cpu_file(cpu, path.view(), contents);
    }

    // A file under the directory of a CPU, such as cpu_capacity.
    void cpu_file(std::uint32_t cpu, ::fixy::TextView leaf, ::fixy::TextView contents) const {
        PlantText path = around("devices/system/cpu/cpu", cpu, "/");
        path.append(leaf).expect("a planted path fits 128 characters");
        write(path.view(), contents);
    }

    // A NUMA node with its CPUs and its distance row.
    void node(std::uint32_t node, ::fixy::TextView cpulist, ::fixy::TextView distance) const {
        PlantText const cpulist_path = around("devices/system/node/node", node, "/cpulist");
        PlantText const distance_path = around("devices/system/node/node", node, "/distance");
        write(cpulist_path.view(), cpulist);
        write(distance_path.view(), distance);
    }

    // The root of the tree, for the probe.  The text borrows the tree.
    [[nodiscard]] ::fixy::TextView root() const& { return scratch_.path().view(); }
    void root() const&& = delete("the root names the path of a temporary tree");

    // The text of a number, of a pair of CPUs, and of a range of CPUs.
    [[nodiscard]] static PlantText number(std::uint32_t value) {
        PlantText out{};
        static_cast<void>(::fixy::format(out, "{}", value).expect("a planted text fits 128 characters"));
        return out;
    }
    [[nodiscard]] static PlantText pair(std::uint32_t first, std::uint32_t second) {
        PlantText out{};
        static_cast<void>(::fixy::format(out, "{},{}", first, second).expect("a planted text fits 128 characters"));
        return out;
    }
    [[nodiscard]] static PlantText range(std::uint32_t first, std::uint32_t last) {
        PlantText out{};
        static_cast<void>(::fixy::format(out, "{}-{}", first, last).expect("a planted text fits 128 characters"));
        return out;
    }

    // The text of a prefix, a number and a suffix, such as a path of a CPU.
    [[nodiscard]] static PlantText around(::fixy::TextView prefix, std::uint32_t value, ::fixy::TextView suffix) {
        PlantText out{};
        PlantText const middle = number(value);
        out.append(prefix).expect("a planted text fits 128 characters");
        out.append(middle.view()).expect("a planted text fits 128 characters");
        out.append(suffix).expect("a planted text fits 128 characters");
        return out;
    }

private:
    using PathText = ::foundation::os::PathText<::fixy::kPathBytes>;

    // A file of a cache index directory of a CPU.
    void index_file(std::uint32_t cpu, PlantText const& directory, ::fixy::TextView leaf,
                    ::fixy::TextView contents) const {
        PlantText path = directory;
        path.append(leaf).expect("a planted path fits 128 characters");
        cpu_file(cpu, path.view(), contents);
    }

    [[nodiscard]] static PathText path_of(::fixy::TextView path) {
        PathText out{};
        out.append(path).expect("a planted path fits a path");
        return out;
    }

    // Makes the directory at the path, which can exist already.
    void make_one(::fixy::TextView path) const {
        PathText const directory = path_of(path);
        static_cast<void>(::fixy::fs::make_directory_at(kTest, scratch_.ref(), directory.c_text()));
    }

    // Makes each directory of the path before its last name.
    void make_parents(::fixy::TextView path) const {
        std::size_t position = 0;
        for (char const character : path) {
            if (character == '/') make_one(path.prefix_up_to(position));
            ++position;
        }
    }

    ::fixy::fs::TemporaryDirectory scratch_;
};

// The mask of a planted list.
[[nodiscard]] inline ::foundation::algebra::lattices::AffinityMask mask(::fixy::TextView list) {
    return ::fixy::topology::parse_cpu_list(list).expect("a planted list names CPUs of a mask");
}

// The topology of a planted tree, whose cores are alike only when the test says so.
[[nodiscard]] inline ::fixy::topology::Topology
probe(ShapeTree const& tree, ::fixy::topology::CoreLikeness likeness = ::fixy::topology::CoreLikeness::Unknown) {
    return ::fixy::topology::Topology::probe_tree(TreeCtx{eff::testing::test()}, tree.root(), likeness);
}

}  // namespace shape_tree

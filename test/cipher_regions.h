#pragma once

// Regions for the tests of Cipher::commit_regions, their commits, and the look at a store
// that must hold them.

#include "cipher_store_files.h"

#include <crucible/Cipher.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/check/Fixture.h>
#include <fixy/os/Fs.h>
#include <fixy/session/EventLog.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test {

using RegionArena = ::fixy::BumpArena<DagArena>;

[[nodiscard]] inline RegionArena make_region_arena() {
    return ::fixy::mint_bump_arena<DagArena>(::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 20});
}

// A region of op_count ops.  The seed is a part of the hash of each op, so two seeds give two
// objects.
[[nodiscard]] inline DagRef<RegionNode> make_sized_region(RegionArena& arena, std::uint32_t seed,
                                                          std::uint32_t op_count) {
    return ::foundation::core::with_arena_frame(arena, [seed, op_count](auto& frame) noexcept {
        constexpr auto alloc = kTest.cap().alloc;
        auto ops_run = make_op_run(alloc, frame, op_count);
        for (std::uint32_t place = 0; place < op_count; ++place) {
            TraceEntry& op = *ops_run.view().get(place).expect("the run holds each op");
            op.schema_hash = SchemaHash{(std::uint64_t{seed} << 32U) + place + 1};
            TensorMeta meta{};
            meta.set_shape(vector_tensor_shape(tensor_dim(16)));
            meta.dtype = ScalarType::Float;
            const auto holder = hold_op(ops_run, place);
            TraceEntry::set_inputs(frame, holder, ::fixy::check::run_of(kTest, alloc, frame, meta),
                                   ::fixy::check::run_of(kTest, alloc, frame, StorageSource{}),
                                   ::fixy::check::run_of(kTest, alloc, frame, SlotId{}));
            TraceEntry::set_outputs(frame, holder, ::fixy::check::run_of(kTest, alloc, frame, meta),
                                    ::fixy::check::run_of(kTest, alloc, frame, StorageSource{}),
                                    ::fixy::check::run_of(kTest, alloc, frame, SlotId{place}));
        }
        return make_region(alloc, frame, ops_run).weaken();
    });
}

// The commits of a case, in the order of their steps.
using RegionCommits = ::fixy::FixedList<Cipher::RegionCommit, 80>;

inline void add_commit(RegionCommits& commits, Cipher::ContentAddressedRegionPayload payload, std::uint64_t step) {
    static_cast<void>(commits.append(Cipher::RegionCommit{.payload = payload, .step_id = ::fixy::session::StepId{step}})
                          .expect("a case has at most 80 commits"));
}

// Commits of count regions of 1 to most_ops ops, at the steps from first on.  Each step gives another region.
[[nodiscard]] inline RegionCommits make_commits(RegionArena& arena, std::uint32_t count, std::uint32_t first,
                                                std::uint32_t most_ops = 23) {
    RegionCommits commits{};
    for (std::uint32_t step = first; step < first + count; ++step)
        add_commit(commits, Cipher::content_addressed(make_sized_region(arena, step, 1 + step * 7 % most_ops)), step);
    return commits;
}

[[nodiscard]] inline ContentHash hash_of_commit(Cipher::RegionCommit const& commit) {
    return commit.payload.get().expect("the commit has a region")->content_hash;
}

// True when the store has the commit of each region at its step, and the object of each loads from the disk.
// The steps of the commits are distinct, and the store opened after the last write of their objects.
[[nodiscard]] inline bool holds_each_commit(Cipher const& reopened, ::fixy::View<Cipher::RegionCommit const> commits) {
    const auto view = reopened.mint_open_view(kTest);
    RegionArena arena = make_region_arena();
    std::size_t held = 0;
    for (Cipher::RegionCommit const& commit : commits) {
        const ContentHash hash = hash_of_commit(commit);
        const bool is_loaded = reopened.load_content_addressed(kTest, view, kTest.cap().alloc, hash, arena)
                                   .is_ok_and([hash](Cipher::LoadedContentAddressedRegionPayload const& loaded) {
                                       return loaded.get()->content_hash == hash;
                                   });
        held += is_loaded && reopened.hash_at_step(view, commit.step_id) == hash ? 1U : 0U;
    }
    return held == commits.size();
}

// True when the store name under scratch opens with no loss, holds each of the commits, and has the last one
// as its head and as its last step.
[[nodiscard]] inline bool holds_commits(::fixy::fs::TemporaryDirectory const& scratch, ::fixy::TextView name,
                                        ::fixy::View<Cipher::RegionCommit const> commits) {
    const Cipher reopened = open_store(scratch, name);
    const Cipher::RegionCommit last = *commits.get(commits.size() - 1).expect("a case has a commit");
    const Cipher::LogLoss loss = reopened.log_loss();
    return loss.skipped_records == 0 && loss.cut_bytes.raw() == 0 && loss.unlogged_head.is_none()
        && reopened.head() == hash_of_commit(last) && reopened.last_committed_step() == ::fixy::some(last.step_id)
        && holds_each_commit(reopened, commits);
}

}  // namespace crucible::test

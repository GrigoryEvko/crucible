// The load of the host facts (fixy/concurrent/ParallelismRule.h), and the doors of
// the parallelism rule that a loop, a spawn and a pipeline of the base call one time
// each (the count door of the same header).

#include <fixy/concurrent/ParallelismRule.h>

#include <fixy/Ctx.h>
#include <fixy/os/HostProfile.h>
#include <fixy/os/Topology.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <utility>

namespace fixy::concurrent {

HostFacts ParallelismRule::load_host_facts(
    ::fixy::InitLoadCtx const& ctx,
    ::foundation::core::Option<::fixy::topology::ProfileDirectory> const& profiles) noexcept {
    return try_load_host_facts(ctx, profiles).expect("the host gives the memory of the facts of its CPUs");
}

::foundation::core::Result<HostFacts, ::foundation::alloc::AllocError> ParallelismRule::try_load_host_facts(
    ::fixy::InitLoadCtx const& ctx,
    ::foundation::core::Option<::fixy::topology::ProfileDirectory> const& profiles) noexcept {
    // The reads of the files come before the gate of each cell, so a second load
    // that races the first spins only for a move and not for a read of a file.  Two
    // racing loads read the files two times, and each cell keeps the value of the
    // first.  A refused load fills no cell, so a later load reads the files again.
    if (!parallelism_rule_detail::host_topology.initialized()) {
        CRUCIBLE_TRY(probed, ::fixy::topology::try_load_topology(ctx));
        static_cast<void>(parallelism_rule_detail::host_topology.get_or_init(
            ctx, [&probed]() noexcept { return std::move(probed); }));
    }
    auto const topology =
        std::as_const(parallelism_rule_detail::host_topology).get().expect("the steps above fill the cell");
    // Each load writes the wake cost from the kept profile, so two racing loads
    // write the measure of one file.
    if (!parallelism_rule_detail::host_profile_cell.initialized()) {
        CRUCIBLE_TRY(profile,
                     ::fixy::topology::try_load_host_profile_in(
                         ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx),
                         ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx),
                         ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx),
                         *topology, profiles));
        parallelism_rule_detail::fix_wake_cost_of(*parallelism_rule_detail::host_profile_cell.get_or_init(
            ctx, [&profile]() noexcept { return std::move(profile); }));
    }
    // The facts come after the profile, because the count of the cores of a group
    // reads the trust that the profile measured.
    static_cast<void>(parallelism_rule_detail::host_facts_cell.get_or_init(
        ctx, [&topology]() noexcept { return parallelism_rule_detail::host_facts_of(*topology, host_trust()); }));
    return read_host_facts_();
}

std::size_t ParallelismRule::count_threads(PartShape shape, WorkBudget budget, std::size_t parts) noexcept {
    return count_threads_for(read_host_facts_(), shape, budget, parts);
}

CallShape ParallelismRule::shape_loop(WorkBudget budget, std::size_t parts) noexcept {
    return shape_loop_for(read_host_facts_(), budget, parts);
}

CallShape ParallelismRule::shape_loop_or_stated(::foundation::core::Option<CallShape> stated, WorkBudget budget,
                                                std::size_t parts) noexcept {
    return stated.match([parts](CallShape shape) noexcept { return shape.with_at_most(parts); },
                        [budget, parts]() noexcept { return shape_loop(budget, parts); });
}

MemberOrder ParallelismRule::order_starts(WorkBudget budget) noexcept {
    return order_starts_for(read_host_facts_(), budget);
}

}  // namespace fixy::concurrent

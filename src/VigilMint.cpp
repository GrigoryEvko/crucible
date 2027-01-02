// The mints of crucible/Vigil.h that take the memory of a Vigil before the Vigil: the
// parts of it, the host facts, and the box.  Each one gives what the host refused.

#include <crucible/Vigil.h>

#include <fixy/Core.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/os/Pages.h>

#include <utility>

namespace crucible {

namespace {

// The refusal of a Vigil after a refused take of the heap.
constexpr auto refuse_memory = [](::fixy::AllocError /*refused*/) noexcept { return VigilRefusal::no_memory; };
constexpr auto refuse_pages = [](::foundation::os::Errno /*refused*/) noexcept { return VigilRefusal::no_memory; };

}  // namespace

// Each build owns the part that it puts into its object, so no Box borrows a local of its
// function.
::fixy::Result<Vigil::Parts, VigilRefusal> Vigil::try_build_parts_(::fixy::InitLoadCtx const& startup,
                                                                   ::fixy::ByteCount log_budget) noexcept {
    ::foundation::effects::Alloc const alloc = startup.cap().alloc;
    // One read of the host setting for the log and for the ring.  This is the thread of the
    // program, so both ask for huge pages only where no fault waits for a compaction.
    LogPages const pages = log_pages_of(::fixy::pages::read_thp_defrag(startup));
    CRUCIBLE_TRY(rows, MetaLog::try_map(alloc, log_budget, pages).map_err(refuse_pages));
    auto build_log = [alloc, mapped = std::move(rows)]() mutable noexcept {
        return MetaLog{alloc, std::move(mapped), ::fixy::WideStart::zero()};
    };
    CRUCIBLE_TRY(log, ::fixy::try_mint_box_built<MetaLog>(alloc, std::move(build_log)).map_err(refuse_memory));
    // The ring comes after the log.  The process keeps the span of a released ring, and the log of
    // each session takes its huge pages again.  So on a node with few free huge pages, the ring
    // takes only the ones that the log left.
    ::foundation::alloc::BoxPages const ring_pages =
        pages == LogPages::huge ? ::foundation::alloc::BoxPages::huge_units : ::foundation::alloc::BoxPages::base;
    CRUCIBLE_TRY(slots, TraceRing::try_map_slots(alloc, startup.cap().block, ring_pages).map_err(refuse_pages));
    // The pipeline thread of the Vigil registers the process for the barrier of the seed.
    auto build_ring = [&startup, mapped = std::move(slots)]() mutable noexcept {
        return TraceRing{std::move(mapped), TraceRing::make_late_park_seed(startup)};
    };
    CRUCIBLE_TRY(ring, ::fixy::try_mint_box_built<TraceRing>(alloc, std::move(build_ring)).map_err(refuse_memory));
    CRUCIBLE_TRY(scratch, BackgroundThread::try_back_scratch().map_err(refuse_pages));
    return Parts{.ring = std::move(ring), .log = std::move(log), .scratch = std::move(scratch)};
}

Vigil::Parts Vigil::build_parts_(::fixy::InitLoadCtx const& startup, ::fixy::ByteCount log_budget) noexcept {
    return try_build_parts_(startup, log_budget)
        .expect("the host gives the memory of the trace ring, of the metadata log and of the scratch of a Vigil");
}

::fixy::Result<::fixy::Box<Vigil>, VigilRefusal> Vigil::build_boxed_(::fixy::InitLoadCtx const& startup,
                                                                     Config&& config) noexcept {
    CRUCIBLE_TRY(parts, try_build_parts_(startup, config.meta_log_budget));
    // The start loads the host facts, as mint_vigil does.
    using ::fixy::concurrent::ParallelismRule;
    CRUCIBLE_TRY(_, ParallelismRule::try_load_host_facts(startup, config.host_profiles).map_err(refuse_memory));
    auto build_vigil = [&startup, &config, built = std::move(parts)]() mutable noexcept {
        return Vigil{std::move(config), startup, std::move(built), ::fixy::Option<WatchdogStart>{::fixy::none},
                     OnRefusal::keep_for_the_mint};
    };
    CRUCIBLE_TRY(vigil,
                 ::fixy::try_mint_box_built<Vigil>(startup.cap().alloc, std::move(build_vigil)).map_err(refuse_memory));
    ::fixy::Option<VigilRefusal> const refusal = vigil->refusal_();
    for (VigilRefusal const refused : refusal)
        return ::fixy::err(refused);
    return vigil;
}

}  // namespace crucible

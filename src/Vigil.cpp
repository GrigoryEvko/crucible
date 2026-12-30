// The bodies of the cold members of crucible/Vigil.h: the constructor that
// starts the runtime, the destructor, the head of the store, the region-ready
// callback that runs on the publish stage, and the rollback.
//
// The hot path (record_op, dispatch_op and the replay guard) and the cold
// helpers that dispatch_op calls stay in the header, so a caller of
// dispatch_op compiles the same machine code as before.

#include <crucible/Vigil.h>

#include <crucible/Cipher.h>
#include <crucible/warden/DeadlineWatchdog.h>
#include <fixy/handle/Published.h>
#include <fixy/Core.h>

#include <utility>

namespace crucible {

VigilRecorder::VigilRecorder(Vigil& vigil, RecordingThreadKey key) noexcept
    : vigil_{::fixy::erase_brand(::fixy::to(vigil))},
      producer_claim_{Vigil::make_producer_claim_()},
      recording_thread_key_{std::move(key)} {}

namespace {

// The key of gettid for a Vigil with a watchdog, or no key for a Vigil with none.
template <class Start>
[[nodiscard]] RecordingThreadKey key_of_recorder(::fixy::InitLoadCtx const& startup,
                                                 ::fixy::Option<Start> const& watchdog) noexcept {
    if (watchdog.is_none()) return ::fixy::none;
    return ::fixy::some(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::gettid>(startup));
}

// The refusal of a Vigil after a refused take of the heap.
constexpr auto refuse_memory = [](::fixy::AllocError /*refused*/) noexcept { return VigilRefusal::no_memory; };
constexpr auto refuse_pages = [](::foundation::os::Errno /*refused*/) noexcept { return VigilRefusal::no_memory; };

}  // namespace

// Each build owns the part that it puts into its object, so no Box borrows a local of its
// function.
::fixy::Result<Vigil::Parts, VigilRefusal> Vigil::try_build_parts_(::fixy::InitLoadCtx const& startup,
                                                                   ::fixy::ByteCount log_budget) noexcept {
    ::foundation::effects::Alloc const alloc = startup.cap().alloc;
    CRUCIBLE_TRY(slots, TraceRing::try_map_slots(alloc).map_err(refuse_pages));
    auto build_ring = [&startup, mapped = std::move(slots)]() mutable noexcept {
        return TraceRing{std::move(mapped), TraceRing::make_park_seed(startup)};
    };
    CRUCIBLE_TRY(ring, ::fixy::try_mint_box_built<TraceRing>(alloc, std::move(build_ring)).map_err(refuse_memory));
    auto build_log = [alloc, log_budget]() noexcept { return MetaLog{alloc, ::fixy::WideStart::zero(), log_budget}; };
    CRUCIBLE_TRY(log, ::fixy::try_mint_box_built<MetaLog>(alloc, std::move(build_log)).map_err(refuse_memory));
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
    static_cast<void>(::fixy::concurrent::ParallelismRule::load_host_facts(startup, config.host_profiles));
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

Vigil::Vigil(Config cfg, ::fixy::InitLoadCtx const& startup, Parts parts, ::fixy::Option<WatchdogStart> watchdog,
             OnRefusal on_refusal) noexcept
    : VigilRecorder{*this, key_of_recorder(startup, watchdog)},
      cfg_(std::move(cfg)),
      ring_{::fixy::concurrent::mint_held_spsc_split<TraceRing, VigilRingSides>(std::move(parts.ring))},
      meta_log_{::fixy::concurrent::mint_held_spsc_split<MetaLog, VigilLogSides>(std::move(parts.log))},
      tx_log_{},
      held_regions_{startup.cap().alloc, refused_takes_},
      replay_{startup.cap().alloc, held_regions_, compute_numerics_hash(cfg_.numerics, cfg_.eager)},
      allocation_{startup.cap().alloc},
      region_ready_{BackgroundThread::RegionReadyCall::bind<&Vigil::on_region_ready>(*this)},
      region_marks_{BackgroundThread::RegionMarksCall::bind<&Vigil::read_region_marks_>(*this)},
      bg_{startup,
          startup.cap().alloc,
          ring_.consumer_side(),
          meta_log_.consumer_side(),
          BackgroundThread::Setup{.on_region_ready = ::fixy::some(::fixy::erase_brand(::fixy::to(region_ready_))),
                                  .region_marks = ::fixy::some(::fixy::erase_brand(::fixy::to(region_marks_))),
                                  .limits = cfg_.limits},
          prepare_start_(startup, std::move(watchdog)),
          BackgroundThread::PlanTarget{.rank = cfg_.rank,
                                       .world_size = cfg_.world_size,
                                       .device_capability =
                                           ::fixy::mint_tagged<::fixy::tags::source::Meridian>(cfg_.device_capability)},
          std::move(parts.scratch),
          refused_takes_} {
    if (on_refusal == OnRefusal::keep_for_the_mint) return;
    for (::fixy::AllocError const refusal : refused_takes_.refusal()) {
        ::fixy::fatal(
            "the host refused the memory of a table of a Vigil with the error {}, and a Vigil in place cannot "
            "give an error (mint_boxed_vigil gives it)",
            ::fixy::enum_name_text(refusal));
    }
    for (::foundation::os::Errno const refusal : bg_.start_refusal_) {
        ::fixy::fatal("the host refused a thread of the background pipeline with the error {}, and a Vigil in place "
                      "cannot give an error (mint_boxed_vigil gives it)",
                      ::fixy::enum_name_text(refusal));
    }
}

FoldableNumericsHash Vigil::prepare_start_(::fixy::InitLoadCtx const& startup,
                                           ::fixy::Option<WatchdogStart>&& watchdog) {
    // A Vigil with a refused table ends in its mint, so it opens no store and starts no
    // watchdog.
    if (refused_takes_.refusal().is_some()) return compute_numerics_hash(cfg_.numerics, cfg_.eager);

    // No root gives no store.  The owner of the Vigil planned the root in its
    // root set, so the store opens the number of that root.  A root that does
    // not open gives no store, and the report tells the operator the reason.
    // The body of the match captures only the parts that it writes, the step
    // and the store, and the startup context by a const reference.
    cfg_.cipher_root.match(
        [&startup, &step = step_, &cipher = cipher_, &store_refusal = store_refusal_](CipherRoot const& root) {
            ::fixy::TextView const path = root.roots.path_of(root.key.slot()).view();
            Cipher::open(startup, startup.cap().alloc, root.roots, root.key, root.reach)
                .match(
                    [&startup, &step, &cipher](Cipher opened) {
                        // A store of an earlier run holds its steps, and each
                        // commit of this run must come at or after them.  So
                        // the step starts after the last commit.  The
                        // background thread is the one writer of the step,
                        // and bg_ starts it after this call, so this write
                        // comes first.
                        for (const ::fixy::session::StepId last : opened.last_committed_step()) {
                            step.advance(last.raw() + 1);
                        }
                        cipher = ::fixy::some(::fixy::mint_box<Cipher>(startup.cap().alloc, std::move(opened)));
                    },
                    [path, &store_refusal](Cipher::OpenRefusal refusal) {
                        store_refusal = ::fixy::some(refusal.reason());
                        ::fixy::report(::fixy::Sink::Err, "[crucible] the Cipher store at {} does not open: {}\n", path,
                                       Cipher::open_error_text(refusal.reason()));
                        for (const cipher::DamagedLog damaged_log : refusal.damaged_log()) {
                            ::fixy::report(::fixy::Sink::Err,
                                           "[crucible] the damage of the log starts at the offset {}\n",
                                           damaged_log.offset().raw());
                        }
                    });
        },
        [] noexcept {});

    // The watchdog is constructed before the background thread starts,
    // so on_region_ready can observe on the very first region transition
    // without a null check.  A host with no /proc is not an error here: every
    // observation then returns NoData.  The match consumes the start, so its
    // body names no payload that the write of the watchdog can end.
    std::move(watchdog).match(
        [&startup, &watchdog_slot = wd_](WatchdogStart start) {
            watchdog_slot = ::fixy::some(::fixy::mint_box<::crucible::warden::DeadlineWatchdog>(
                startup.cap().alloc,
                ::crucible::warden::mint_deadline_watchdog(
                    startup, ::crucible::warden::PreemptionCounter::open(startup, start.roots, start.threads),
                    start.policy)));
        },
        [] noexcept {});

    eager_ = cfg_.eager;
    return compute_numerics_hash(cfg_.numerics, cfg_.eager);
}

Vigil::~Vigil() = default;

ContentHash Vigil::head_hash() const noexcept {
    return cipher_.match(
        [](::fixy::Box<Cipher> const& cipher) noexcept {
            return ::foundation::core::with_view(cipher, [](Cipher const& store) noexcept { return store.head(); });
        },
        []() noexcept { return ContentHash{}; });
}

namespace {

// The region that a rollback restores: its word in the region store, and the
// region, which no code writes.
struct RestoredRegion {
    BackgroundThread::RegionWord word;
    ::fixy::handle::Published<RegionNode, DagArena> region;
};

}  // namespace

bool Vigil::rollback() {
    const VigilFgCtx fg = assert_producer_thread_();
    // No op reaches the ring while this thread rolls back, so this is the
    // point of the rollback.
    const uint64_t ops_before = ring_total_produced();
    ::fixy::Option<RestoredRegion> restored = bg_.run_on_publish_stage(
        [&tx_log = tx_log_,
         ops_before](BackgroundThread::PublishStageView& bg,
                     BackgroundThread::PublishStage const& stage) noexcept -> ::fixy::Option<RestoredRegion> {
            if (!tx_log.rollback(stage)) return ::fixy::none;
            // The job runs between two publications, so each publication after
            // it reads the mark, and none gives the foreground a region cut
            // before the rollback.
            bg.request_mark(ops_before);
            // The restored transaction was active before, and only a commit
            // with a region makes a transaction active.  The marks of the
            // owner name the region of each transaction of the log, so the
            // store holds the region of its key.
            const auto active = tx_log.active(stage).expect("a rollback leaves the restored transaction active");
            const BackgroundThread::RegionKey key =
                tx_log.region_of(stage, active)
                    .expect("no claim runs between the rollback and this read")
                    .expect("only a commit with a region makes a transaction active");
            // The foreground gets the region outside the publication slot, so
            // keep_region marks it, and the store keeps it until the
            // foreground writes its leases again (the life of a region of
            // BackgroundThread.h).
            const DagRef<RegionNode const> restored_region =
                bg.keep_region(stage, key).expect("the marks of the log keep each region of the log in the store");
            return ::fixy::some(
                RestoredRegion{.word = key.word(), .region = ::fixy::handle::mint_published(stage, restored_region)});
        });
    // The arm writes this Vigil, so the match takes the region out of the
    // Option and lends no reference into it.
    return std::move(restored).match(
        [this, &fg](RestoredRegion region) {
            adopt_region_(fg, Origin{region.word}, region.region.get());
            return true;
        },
        []() { return false; });
}

void Vigil::adopt_region_(VigilFgCtx const& fg, Origin origin, RegionNode const& region CRUCIBLE_LIFETIMEBOUND) {
    // The region takes its lease before any other lease changes, so the first
    // write of the leases after the get names it (the life of a region of
    // crucible/HeldRegions.h).
    held_regions_.hold_new(taken_, origin, ::fixy::to(region));
    // No op reached the ring after the mark, so the pipeline cut each region
    // that the slot can hold before the mark.
    cache_pending_region_();
    held_regions_.drop(pending_activation_);
    alignment_pos_ = alignment_pos_at(0);
    alignment_ops_ = 0;
    if (replay_.activate(held_regions_, taken_, ReplayState::RegionGiver::caller)) {
        // A rollback or a load resumes the replay at the first op, and between
        // two forwards that op comes with the next entry.
        register_inputs_from_region_(fg, region, 0);
        region_cache_.insert(held_regions_, taken_);
        if (is_between_forwards_) replay_.pause();
    }
}

void Vigil::refuse_call_outside_replay_() noexcept {
    ::fixy::fatal("a Vigil registers an external slot only while its context replays a region");
}

void Vigil::on_region_ready(MakeRegionCtx const& ctx, BackgroundThread::PublishStage const& stage,
                            BackgroundThread::PublishedRegion const& published) noexcept {
    RegionNode const& region = *published.region;
    // bump returns the previous value, which is the index this call
    // reserved.  The background thread is the sole writer.
    const ::fixy::session::StepId step{step_.bump()};

    // The draft is the one writer of the new transaction, and the commit
    // consumes it.  The merkle root goes through the checked accessor so the
    // non-zero invariant is witnessed at this call site: its precondition
    // fires here if the hash was never recomputed.  The log holds the key of
    // the region in the store.
    const MerkleHash merkle_root = ::crucible::make_merkle_root(region.computed_merkle_hash());
    const auto committed =
        tx_log_.commit(stage, tx_log_.begin_tx(stage, step), published.key, region.content_hash, merkle_root)
            .expect("no claim runs between the claim of this call and its commit");
    // The activation of the transaction that this call committed finds it
    // committed and in its slot, so it gives no refusal.
    static_cast<void>(tx_log_.activate(stage, committed).expect("the transaction of this commit is fresh"));

    // Publishing the region signals the foreground, which picks it up
    // on its next dispatch.  The mode stays RECORDING here.  The
    // foreground still records until it aligns to this region, and it
    // publishes COMPILED when it activates the context, so is_compiled
    // never reports a replay that has not started.  An observer that
    // waits for this publication reads has_pending_region.  The slot holds
    // the record, so the foreground can compare the reset point.
    pending_region_.store_release(PendingRegion::some(::fixy::erase_brand(::fixy::to(published))));

    // The observation is presented with the context of the publish stage,
    // because this runs on the region-publishing thread, not the foreground.
    // The row of that context admits the two reads of a watchdog, the clock
    // and the count of the kernel.  The Option wd_ holds the Box of the
    // watchdog alone, and its frame door lends the watchdog itself, the object
    // of the Box, in place.  So this thread writes the watchdog and the log, and
    // no byte of wd_.  The foreground reads only the word of wd_
    // (watchdog_enabled), which the constructor wrote before the thread started,
    // and the log with acquire loads, and it never reaches the watchdog.  The
    // recording thread writes recording_claim_ before its first op and at a
    // release, and the watchdog reads it with acquire loads.  The body captures
    // the cell and the log, and not the Vigil, so it writes no borrow of its
    // frame into the Vigil.
    wd_.with_mut([&ctx, &recorder = recording_claim_,
                  &log = watchdog_log_](auto watchdog) noexcept { log.add(watchdog->observe(ctx, recorder)); },
                 [] noexcept {});
}

// The slot holds the region that the foreground did not get, the cells of
// held_regions_ hold the store words of the leases of the foreground, and the
// transaction log holds each region that a rollback can restore.  The reads
// come in this order: the slot, the cells, and the log.  The words of the
// cells and the keys of the log are lists of a capacity of at most
// RegionMarks::CAP, so widen_list takes each with no check.
BackgroundThread::RegionMarks Vigil::read_region_marks_(BackgroundThread::PublishStage const& stage) noexcept {
    using Marks = BackgroundThread::RegionMarks;
    const ::fixy::Option<BackgroundThread::RegionKey> handed = pending_region_.load_acquire().match(
        [](auto record) noexcept { return ::fixy::Option<BackgroundThread::RegionKey>::some(record->key); },
        [] noexcept { return ::fixy::Option<BackgroundThread::RegionKey>{::fixy::none}; });
    return HeldRegions::CellReader::try_read(held_regions_)
        .match(
            [this, &stage, handed](HeldRegions::Read read) noexcept {
                return Marks{.held = ::fixy::widen_list<Marks::CAP>(std::move(read.words)),
                             .kept = ::fixy::widen_list<Marks::CAP>(tx_log_.region_keys(stage)),
                             .handed = handed,
                             .foreground = Marks::Foreground::Read,
                             .foreground_generation = read.generation};
            },
            [this, &stage, handed] noexcept {
                return Marks{.held = {},
                             .kept = ::fixy::widen_list<Marks::CAP>(tx_log_.region_keys(stage)),
                             .handed = handed,
                             .foreground = Marks::Foreground::Writing,
                             .foreground_generation = 0};
            });
}

}  // namespace crucible

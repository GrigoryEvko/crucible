#pragma once

// Applying a policy never fails. A knob whose capability is missing is
// logged and skipped, and the returned handle reports what actually
// took effect. Destroying the handle undoes exactly those changes and
// nothing else.

#include "Policy.h"
#include "Registry.h"
#include "CpuTopology.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/Pages.h>
#include <fixy/os/Sched.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/os/Errno.h>
#include <foundation/os/SchedWords.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::warden {

// The privileged system calls this surface issues, named once at the
// type level so the set is discoverable and auditable. This is a
// classification, not a gate: admission is decided by the concept
// CtxFitsHardeningMint above Hardening.
//
// The set covers reads as well as writes. An auditor asking what this
// code does to the kernel is owed the whole answer, and apply() reads
// the prior affinity mask and the prior scheduling attributes before it
// replaces them.  The populate of the pages reads the residency of a page
// after its advice (mincore). Leaving the two read halves out made the declared set
// smaller than the truth while every check beside it stayed green.
//
// Each call comes through a door of fixy/os/Sched.h, fixy/os/CpuPinned.h or
// fixy/os/Pages.h, and each door takes the grant key of each call that it
// issues (fixy/os/GrantKey.h).  This header makes each key from this alias
// (hardening_key_v), so a call that the alias does not grant is a compile
// error.  The grant row of utils/rule-table.txt names this alias.  The rule
// syscalls of the quarantine plugin reads the keys of the door calls in this
// header and fails when the alias grants a call that no door call issues.
using hardening_syscall_atoms =
    ::fixy::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_setaffinity>,
                 ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_setattr>,
                 ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::mlock>,
                 ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::mlock2>,
                 ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::munlock>,
                 ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::madvise>,
                 ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::prctl>,
                 ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getaffinity>,
                 ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getattr>,
                 ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::mincore>>;

}  // namespace crucible::warden

// The alias is the grant set of this header (the grant sets of
// fixy/os/GrantKey.h).
template <>
struct fixy::GrantSet<crucible::warden::hardening_syscall_atoms> final {
    static constexpr bool is_stated = true;
};

namespace crucible::warden {

// The enumeration of the system calls of the catalog (fixy/atoms/Syscall.h).
using HardeningCall = ::fixy::atom::syscall::SyscallId;

// The grant key of the call S from the grant set of this header.
template <HardeningCall S>
inline constexpr ::fixy::GrantKey<S> hardening_key_v = ::fixy::mint_grant_key<S, hardening_syscall_atoms>();

namespace detail {

// Log scanners match on the "[warden] " prefix and the "unavailable"
// infix, so the format is fixed:
//   "[warden] <mechanism> unavailable[: error <number>]\n"
// The reports none of a policy drop the line.
[[gnu::cold]] inline void warn(SkippedKnobReports reports, ::fixy::TextView mechanism, int err) noexcept {
    if (reports == SkippedKnobReports::none) return;
    if (err != 0) {
        ::fixy::report(::fixy::Sink::Err, "[warden] {} unavailable: error {}\n", mechanism, err);
    } else {
        ::fixy::report(::fixy::Sink::Err, "[warden] {} unavailable\n", mechanism);
    }
}

// The warning of a refused door call, with the error number of the kernel.
[[gnu::cold]] inline void warn(SkippedKnobReports reports, ::fixy::TextView mechanism,
                               ::foundation::os::Errno error) noexcept {
    warn(reports, mechanism, ::foundation::os::error_number(error));
}

// The scheduling attributes of the class of the policy.  Each class takes the
// flag reset-on-fork, so a thread that the hot thread starts runs with
// SCHED_NORMAL, and a start from a deadline thread is not refused.
[[nodiscard]] inline ::foundation::os::KernelSchedAttr sched_attributes_of(const Policy& p) noexcept {
    ::foundation::os::KernelSchedAttr attributes{};
    attributes.flags = ::foundation::os::kSchedFlagResetOnFork;
    switch (p.hot_sched) {
        case SchedClass::Fifo:
            attributes.policy = static_cast<std::uint32_t>(::foundation::os::kSchedFifo);
            attributes.priority = static_cast<std::uint32_t>(p.hot_rt_priority);
            break;
        case SchedClass::RoundRobin:
            attributes.policy = static_cast<std::uint32_t>(::foundation::os::kSchedRoundRobin);
            attributes.priority = static_cast<std::uint32_t>(p.hot_rt_priority);
            break;
        case SchedClass::Batch:
            attributes.policy = static_cast<std::uint32_t>(::foundation::os::kSchedBatch);
            break;
        case SchedClass::Idle:
            attributes.policy = static_cast<std::uint32_t>(::foundation::os::kSchedIdle);
            break;
        case SchedClass::Deadline:
            attributes.policy = static_cast<std::uint32_t>(::foundation::os::kSchedDeadline);
            attributes.runtime_ns = p.hot_runtime_ns;
            attributes.deadline_ns = p.hot_deadline_ns;
            attributes.period_ns = p.hot_period_ns;
            break;
        case SchedClass::Other:
        default:
            attributes.policy = static_cast<std::uint32_t>(::foundation::os::kSchedNormal);
            break;
    }
    return attributes;
}

// The first-in-first-out class at the real-time priority of the policy, with
// the flag reset-on-fork.
[[nodiscard]] inline ::foundation::os::KernelSchedAttr fifo_attributes_of(const Policy& p) noexcept {
    ::foundation::os::KernelSchedAttr attributes{};
    attributes.flags = ::foundation::os::kSchedFlagResetOnFork;
    attributes.policy = static_cast<std::uint32_t>(::foundation::os::kSchedFifo);
    attributes.priority = static_cast<std::uint32_t>(p.hot_rt_priority);
    return attributes;
}

}  // namespace detail

// The row of the doors that undo a policy: the scheduling doors take Init,
// and the page doors take IO and Block.
using UndoRow = ::foundation::effects::Row<::foundation::effects::Effect::Init, ::foundation::effects::Effect::IO,
                                           ::foundation::effects::Effect::Block>;

// The context of the undo of a policy.  apply narrows its own context to
// this row and keeps it in the handle, so the destructor calls the doors
// that put each change back.
using UndoCtx = ::foundation::effects::Ctx<::foundation::effects::Init, UndoRow>;

class AppliedPolicy {
public:
    AppliedPolicy() noexcept = default;

    AppliedPolicy(const AppliedPolicy&) = delete("AppliedPolicy owns prior-state memory; copying would revert twice");
    AppliedPolicy& operator=(const AppliedPolicy&) = delete("same reason");
    AppliedPolicy(AppliedPolicy&& o) noexcept { take_(o); }
    AppliedPolicy& operator=(AppliedPolicy&& o) noexcept {
        if (this != &o) {
            revert();
            take_(o);
        }
        return *this;
    }

    ~AppliedPolicy() noexcept { revert(); }

    // Idempotent, and safe to call before destruction.
    //
    // Each record of a change clears immediately after its own undo
    // rather than relying on the guard at the top. Move-assignment
    // reverts and then swaps, so a record left set here would travel
    // into the moved-from handle and make it claim work it has already
    // undone.
    //
    // The revert is teardown work of system calls, so no caller inlines
    // it.  A caller pays one call, and a measurement loop keeps its code
    // small.
    CRUCIBLE_NOINLINE void revert() noexcept {
        if (reverted_) return;
        reverted_ = true;
        // The arm writes this object, so the match takes the context out of
        // the Option and lends no reference into it.  The revert runs one time.
        std::move(undo_ctx_).match([this](UndoCtx ctx) noexcept { undo_(ctx); }, []() noexcept {});
        // Restoring the prior affinity mask retracts the claim that
        // this thread sits on one named CPU.
        pinned_cpu_ = ::fixy::none;
    }

    [[nodiscard]] bool scheduler_applied() const noexcept { return prior_sched_.is_some(); }
    [[nodiscard]] bool affinity_applied() const noexcept { return prior_affinity_.is_some(); }
    [[nodiscard]] size_t regions_locked() const noexcept { return locked_.size(); }
    // The CPU of the pin of apply, or no value while no pin holds.
    [[nodiscard]] ::fixy::Option<::fixy::CpuIndex> pinned_cpu() const noexcept { return pinned_cpu_; }

private:
    friend class Hardening;

    // Puts back each change in the order of apply: the scheduling
    // attributes, the affinity, the locks of the regions and the THP
    // setting of the process.
    // The kernel refuses an unprivileged thread a clear of reset-on-fork, so
    // the prior attributes go back with that flag kept.
    void undo_(UndoCtx const& ctx) noexcept {
        for (::foundation::os::KernelSchedAttr const& prior : prior_sched_) {
            ::foundation::os::KernelSchedAttr kept = prior;
            kept.flags |= ::foundation::os::kSchedFlagResetOnFork;
            static_cast<void>(
                ::fixy::sched::apply_sched_attributes(ctx, hardening_key_v<HardeningCall::sched_setattr>, kept));
        }
        prior_sched_ = ::fixy::none;
        // The restore goes through the affinity door, so a pin proof of the
        // hot CPU stops being in force.  The take leaves the Option empty.
        prior_affinity_.take().match(
            [](::fixy::sched::HeldAffinity prior) noexcept { static_cast<void>(prior.restore()); }, []() noexcept {});
        for (::fixy::pages::PageRange const range : locked_) {
            static_cast<void>(::fixy::pages::unlock_pages(ctx, hardening_key_v<HardeningCall::munlock>, range));
        }
        locked_.clear();
        for (::fixy::pages::ThpSetting const prior : prior_thp_) {
            static_cast<void>(::fixy::pages::exchange_thp_setting(ctx, hardening_key_v<HardeningCall::prctl>, prior));
        }
        prior_thp_ = ::fixy::none;
    }

    // Moves the value of source into target, and leaves source empty.  The
    // match moves the value out of source, and the assignment takes a new
    // Option that is full.  A move assignment from source itself gives a
    // false maybe-uninitialized error of GCC 16 at -O3 with ASan, because
    // the compiler does not see that the slot of source is full.
    template <class T>
    static void take_option_(::fixy::Option<T>& target, ::fixy::Option<T>& source) noexcept {
        std::move(source).match([&target](T value) noexcept { target = ::fixy::Option<T>::some(std::move(value)); },
                                [&target]() noexcept { target = ::fixy::none; });
    }

    // Takes each change that source holds, and leaves source with no
    // change to undo.
    void take_(AppliedPolicy& source) noexcept {
        reverted_ = source.reverted_;
        reports_ = source.reports_;
        take_option_(undo_ctx_, source.undo_ctx_);
        take_option_(prior_sched_, source.prior_sched_);
        // The held pin takes no assignment.  Each caller reverts this handle
        // first or builds it, so the Option is empty.
        source.prior_affinity_.take().match(
            [this](::fixy::sched::HeldAffinity prior) noexcept { prior_affinity_.fill(std::move(prior)); },
            []() noexcept {});
        take_option_(prior_thp_, source.prior_thp_);
        pinned_cpu_ = source.pinned_cpu_;
        locked_ = std::move(source.locked_);
        source.pinned_cpu_ = ::fixy::none;
        source.locked_.clear();
    }

    bool reverted_ = false;
    // The reports of the policy of apply, for the warning of a later lock of
    // a region (lock_region).
    SkippedKnobReports reports_ = SkippedKnobReports::each_knob;
    // The context of the undo.  Empty for a handle that holds no change.
    ::fixy::Option<UndoCtx> undo_ctx_{};
    // The scheduling attributes that the real-time class of apply replaced.
    ::fixy::Option<::foundation::os::KernelSchedAttr> prior_sched_{};
    // The pin of apply, with the mask that it replaced.
    ::fixy::Option<::fixy::sched::HeldAffinity> prior_affinity_{};
    // The THP setting of the process before apply refused THP.
    ::fixy::Option<::fixy::pages::ThpSetting> prior_thp_{};
    ::fixy::Option<::fixy::CpuIndex> pinned_cpu_{};
    // Apply locks at most one region for each slot of the registry.
    ::fixy::FixedList<::fixy::pages::PageRange, HotRegionRegistry::capacity> locked_{};
};

// A policy changes process-wide state through privileged system calls,
// and only start-up code does that.  The choice of the hot CPU reads
// sysfs and procfs, which can wait on the file system.  So the context
// must own Init, IO and Block, and a hot foreground or a drain context
// does not reach this surface.
template <class CtxT>
concept CtxFitsHardeningMint = ::foundation::effects::IsCtx<CtxT>
                            && ::foundation::effects::CtxOwnsCapability<CtxT, ::foundation::effects::Effect::Init>
                            && ::fixy::fs::CtxAdmitsFs<CtxT>;

class Hardening {
public:
    // Hold the returned guard for as long as the policy is to stay in
    // effect.  The field skipped_knob_reports of the policy gives the
    // warnings that a skipped knob emits.  The choice of the hot CPU reads
    // the NUMA node of each CPU from topology, which the caller loaded.
    template <class CtxT>
        requires CtxFitsHardeningMint<CtxT>
    [[nodiscard]] static AppliedPolicy apply(CtxT const& ctx, TopologyRef topology, const Policy& p) noexcept {
        AppliedPolicy g;
        if (!p.hot_enabled) return g;
        g.undo_ctx_ = ::fixy::Option<UndoCtx>::some(ctx.template in_row<UndoRow>());
        g.reports_ = p.skipped_knob_reports;

        {
            // The pin goes through the affinity door of fixy/os/Sched.h,
            // which records a new pin event, so an older pin proof of
            // this thread stops being in force.  The door reads the prior
            // mask first, and revert puts it back through the same door.
            for (::fixy::CpuIndex const cpu : select_hot_cpu(ctx, topology, p.hot_core)) {
                ::fixy::sched::apply_affinity_to_cpu(ctx, hardening_key_v<HardeningCall::sched_getaffinity>,
                                                     hardening_key_v<HardeningCall::sched_setaffinity>, cpu)
                    .match(
                        [&g, cpu](::fixy::sched::PriorAffinity prior) noexcept {
                            g.pinned_cpu_ = ::fixy::some(cpu);
                            g.prior_affinity_.fill(std::move(prior).hold());
                        },
                        [&p](::foundation::os::Errno error) noexcept {
                            detail::warn(p.skipped_knob_reports, "sched_getaffinity or sched_setaffinity", error);
                        });
            }
        }

        // A real-time class on a shared core starves everything else
        // that runs there, so it is skipped unless the core is
        // isolated.  The field shared_cpu_realtime of the policy with the
        // value force overrides this.  The isolated CPUs come from the map
        // of the lent topology.
        bool realtime_allowed = true;
        for (::fixy::CpuIndex const pinned : g.pinned_cpu_) {
            if (p.hot_sched == SchedClass::Other) break;
            const bool on_isolcpu = (*topology).isolated_cpus().holds(pinned);
            if (!on_isolcpu && p.shared_cpu_realtime != SharedCpuRealtime::force) {
                ::fixy::report(::fixy::Sink::Err,
                               "[warden] CPU {} not isolated — skipping RT class "
                               "(give the policy shared_cpu_realtime force, or boot isolcpus={}).\n",
                               pinned.raw(), pinned.raw());
                realtime_allowed = false;
            }
        }

        if (p.hot_sched != SchedClass::Other && realtime_allowed) {
            apply_sched_class_(ctx, p, g);
        }

        // This knob is process-wide, unlike the thread-scoped ones
        // above, and children inherit it.  The door gives the setting
        // before the call, and revert puts that setting back.
        if (p.disable_thp_global) {
            ::fixy::Result<::fixy::pages::ThpSetting, ::foundation::os::Errno> prior =
                ::fixy::pages::exchange_thp_setting(ctx, hardening_key_v<HardeningCall::prctl>,
                                                    ::fixy::pages::ThpSetting::refused);
            for (::foundation::os::Errno const error : prior.err()) {
                detail::warn(p.skipped_knob_reports, "prctl(PR_SET_THP_DISABLE)", error);
            }
            g.prior_thp_ = std::move(prior).ok();
        }

        // The four steps run in this order for each region.  The huge page
        // hint has to be in place before the first fault.  The lock on fault
        // comes before the prefault, so it locks each page that the prefault
        // brings in.  A collapse only succeeds once the pages are present.
        // The walk of the registry takes no lock, so its body issues the
        // system calls.
        if (p.mlock_hot_regions || p.thp_hint_pools || p.prefault_hot_regions || p.thp_collapse_now) {
            HotRegionRegistry::instance().for_each_region([&ctx, &g, &p](HotRegion const& r) noexcept {
                bool const is_stable = r.shape == RegionShape::stable;
                if (p.thp_hint_pools && is_stable) {
                    (void)hint_hugepage(ctx, r.range, p.skipped_knob_reports);
                }
                if (p.mlock_hot_regions) {
                    (void)lock_region(ctx, g, r.range);
                }
                if (p.prefault_hot_regions) {
                    (void)prefault(ctx, r.range, p.skipped_knob_reports);
                }
                if (p.thp_collapse_now && is_stable) {
                    (void)collapse_hugepage(ctx, r.range, p.skipped_knob_reports);
                }
            });
        }

        return g;
    }

    // A policy holds at most one locked region for each slot of the
    // registry, so a lock past that count is refused.
    //
    // MLOCK_ONFAULT locks each page as it faults in rather than faulting
    // the whole region at once.  A kernel without mlock2 takes the eager
    // lock instead.
    template <class CtxT>
        requires CtxFitsHardeningMint<CtxT>
    [[nodiscard]] static bool lock_region(CtxT const& ctx, AppliedPolicy& g, ::fixy::pages::PageRange range) noexcept {
        if (range.size() == 0) return false;
        // The entry of the region comes first, so a full list refuses the
        // region before a lock.  A lock that fails gives the entry back.
        if (g.locked_.append(range).is_err()) return false;
        if (::fixy::pages::lock_pages_on_fault(ctx, hardening_key_v<HardeningCall::mlock2>, range).is_err()) {
            ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> const locked =
                ::fixy::pages::lock_pages(ctx, hardening_key_v<HardeningCall::mlock>, range);
            for (::foundation::os::Errno const error : locked.err()) {
                detail::warn(g.reports_, "mlock2/mlock", error);
                static_cast<void>(g.locked_.take_last());
                return false;
            }
        }
        return true;
    }

    // The door advises each whole huge page of the region.  From Linux 5.8
    // the advice call rejects an address that is not aligned to a huge
    // page, so the door rounds the range inward first.  A region with no
    // whole huge page gives false with no warning.
    template <class CtxT>
        requires CtxFitsHardeningMint<CtxT>
    [[nodiscard]] static bool hint_hugepage(CtxT const& ctx, ::fixy::pages::PageRange range,
                                            SkippedKnobReports reports) noexcept {
        ::fixy::Result<std::size_t, ::foundation::os::Errno> const advised =
            ::fixy::pages::advise_huge_pages(ctx, hardening_key_v<HardeningCall::madvise>, range);
        for (::foundation::os::Errno const error : advised.err()) {
            detail::warn(reports, "madvise(MADV_HUGEPAGE)", error);
            return false;
        }
        return advised.is_ok_and([](std::size_t count) noexcept { return count != 0; });
    }

    // Faults in each page that holds a byte of the region, as a write does,
    // so the hot path takes no first-touch fault there.  The populate door
    // of fixy/os/Pages.h gives the work to the kernel, which writes no byte.
    // So a thread that writes the region at the same time loses no write, and
    // the memory of a region that its owner withdrew causes no fault in this
    // process.  There is nothing to revert.  A kernel older than 5.14 refuses
    // the advice, and the knob is then skipped with a warning.
    template <class CtxT>
        requires CtxFitsHardeningMint<CtxT>
    [[nodiscard]] static bool prefault(CtxT const& ctx, ::fixy::pages::PageRange range,
                                       SkippedKnobReports reports) noexcept {
        ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> const populated = ::fixy::pages::populate_pages(
            ctx, hardening_key_v<HardeningCall::madvise>, hardening_key_v<HardeningCall::mincore>, range);
        for (::foundation::os::Errno const error : populated.err()) {
            detail::warn(reports, "madvise(MADV_POPULATE_WRITE)", error);
            return false;
        }
        return true;
    }

    // Linux 6.1 and later. The collapse happens before the call
    // returns, and the kernel emits a tracepoint an observer can count.
    template <class CtxT>
        requires CtxFitsHardeningMint<CtxT>
    [[nodiscard]] static bool collapse_hugepage(CtxT const& ctx, ::fixy::pages::PageRange range,
                                                SkippedKnobReports reports) noexcept {
        ::fixy::Result<std::size_t, ::foundation::os::Errno> const collapsed =
            ::fixy::pages::collapse_huge_pages(ctx, hardening_key_v<HardeningCall::madvise>, range);
        for (::foundation::os::Errno const error : collapsed.err()) {
            // A kernel that does not know the advice reports ENOSYS or
            // EINVAL. That is expected and stays silent.
            if (error != ::foundation::os::Errno::enosys && error != ::foundation::os::Errno::einval) {
                detail::warn(reports, "madvise(MADV_COLLAPSE)", error);
            }
            return false;
        }
        return collapsed.is_ok_and([](std::size_t count) noexcept { return count != 0; });
    }

private:
    // Reads the scheduling attributes of the thread, then sets the class of
    // the policy.  A thread whose attributes the door cannot read keeps
    // them, because revert could not put them back.
    template <class CtxT>
        requires CtxFitsHardeningMint<CtxT>
    static void apply_sched_class_(CtxT const& ctx, const Policy& p, AppliedPolicy& g) noexcept {
        ::fixy::Result<::foundation::os::KernelSchedAttr, ::foundation::os::Errno> prior =
            ::fixy::sched::read_sched_attributes(ctx, hardening_key_v<HardeningCall::sched_getattr>);
        for (::foundation::os::Errno const error : prior.err()) {
            detail::warn(p.skipped_knob_reports, "sched_getattr", error);
            return;
        }
        ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> const applied = ::fixy::sched::apply_sched_attributes(
            ctx, hardening_key_v<HardeningCall::sched_setattr>, detail::sched_attributes_of(p));
        for (::foundation::os::Errno const error : applied.err()) {
            // From Linux 5.8 the deadline class refuses a thread whose
            // affinity is a strict subset of the deadline root domain,
            // which is exactly the pinning done above. Fall back to the
            // first-in-first-out class.
            if (p.hot_sched != SchedClass::Deadline || error != ::foundation::os::Errno::eperm) {
                detail::warn(p.skipped_knob_reports, "sched_setattr (real-time class)", error);
                return;
            }
            ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> const fallback =
                ::fixy::sched::apply_sched_attributes(ctx, hardening_key_v<HardeningCall::sched_setattr>,
                                                      detail::fifo_attributes_of(p));
            for (::foundation::os::Errno const fallback_error : fallback.err()) {
                detail::warn(p.skipped_knob_reports, "sched_setattr (FIFO fallback)", fallback_error);
                return;
            }
            ::fixy::report(::fixy::Sink::Err,
                           "[warden] SCHED_DEADLINE EPERM — fell back to "
                           "SCHED_FIFO prio={}\n",
                           p.hot_rt_priority);
        }
        g.prior_sched_ = std::move(prior).ok();
    }
};

template <::foundation::effects::IsCtx CtxT>
    requires CtxFitsHardeningMint<CtxT>
[[nodiscard]] inline AppliedPolicy mint_hardening(CtxT const& ctx, TopologyRef topology,
                                                  const Policy& policy) noexcept {
    return Hardening::apply(ctx, topology, policy);
}

}  // namespace crucible::warden

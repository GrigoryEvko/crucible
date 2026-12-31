// The parts of the stay of a member that no count of workers changes (the stay of a member
// of fixy/concurrent/WorkerPool.h).

#include <fixy/concurrent/WorkerPool.h>

#include <cstddef>

namespace fixy::concurrent::detail {

using ::foundation::algebra::lattices::AffinityLattice;
using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::os::CpuAllowance;
using ::foundation::os::WaitBudget;

MemberCpus member_cpus_of(AffinityMask const& given, std::size_t members) noexcept {
    if (!given.is_empty() && std::size_t{given.popcount()} + 1 < members) return MemberCpus::shared;
    AffinityMask const all = AffinityLattice::join(given, ::fixy::thread::detail::read_starter_cpus());
    return std::size_t{all.popcount()} >= members ? MemberCpus::one_each : MemberCpus::shared;
}

WaitBudget stay_budget_of(::foundation::effects::cap::Nondet nondet, MemberCpus cpus, SpinTime most) noexcept {
    if (cpus == MemberCpus::shared) return WaitBudget::zero();
    ::fixy::time::detail::settle_cpu_allowance_();
    CpuAllowance const allowance = ::foundation::os::cpu_allowance_of_process(nondet).value_or(CpuAllowance::limited);
    if (allowance == CpuAllowance::limited) return WaitBudget::zero();
    return ::foundation::os::stated_budget_of_process(nondet, most);
}

}  // namespace fixy::concurrent::detail

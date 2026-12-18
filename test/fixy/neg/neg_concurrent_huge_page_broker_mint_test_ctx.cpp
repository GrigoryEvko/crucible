// mint_huge_page_broker refuses a context that starts no thread.  A test
// context owns no Bg and no Init, so it gives no thread its context.
//
// The context and the source are taken by reference, so nothing here has to
// build one.

#include <fixy/concurrent/HugePageBroker.h>

#include <utility>

namespace eff = foundation::effects;

namespace {

using TestCtx =
    eff::Ctx<eff::Test,
             eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

[[maybe_unused]] void attempt(TestCtx const& ctx, fixy::concurrent::KernelHugePageSource& source,
                              foundation::os::FlagAdmitted<foundation::os::KernelFlag::per_vma_anonymous_fault> fault,
                              foundation::os::FlagAdmitted<foundation::os::KernelFlag::pagemap_scan> census) {
    [[maybe_unused]] auto refused = fixy::concurrent::mint_huge_page_broker(
        ctx, std::move(source), foundation::os::SpanUnits::constant<1>(), fault, census);
}

}  // namespace

int main() { return 0; }

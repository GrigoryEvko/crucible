// mint_huge_page_broker refuses a source whose doors take no key of a
// source.  Each code could then book through it, and the key keeps each
// booking on the thread of a broker.
//
// The context and the source are taken by reference, so nothing here has to
// build one.

#include <fixy/concurrent/HugePageBroker.h>

#include <utility>

namespace eff = foundation::effects;

namespace {

using StartCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// A source with the doors of a source but no key.
class KeylessSource final {
public:
    [[nodiscard]] foundation::core::Result<foundation::os::BookedSpan, foundation::os::Errno>
    book(foundation::os::SpanUnits units, foundation::os::Placement placement) noexcept;
    [[nodiscard]] foundation::core::Result<foundation::os::SpanCensus, foundation::os::Errno>
    census_of(foundation::os::BookedSpan const& span) noexcept;
};

[[maybe_unused]] void attempt(StartCtx const& ctx, KeylessSource& source,
                              foundation::os::FlagAdmitted<foundation::os::KernelFlag::per_vma_anonymous_fault> fault,
                              foundation::os::FlagAdmitted<foundation::os::KernelFlag::pagemap_scan> census) {
    [[maybe_unused]] auto refused = fixy::concurrent::mint_huge_page_broker(
        ctx, std::move(source), foundation::os::SpanUnits::constant<1>(), fault, census);
}

}  // namespace

int main() { return 0; }

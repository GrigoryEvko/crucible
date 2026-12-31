// ═══════════════════════════════════════════════════════════════════
// prop_kernel_cache_roundtrip — KernelCache insert + lookup invariant.
//
// KernelCache is the lock-free open-addressing Swiss-table that maps
// content_hash → CompiledKernel.  The load-bearing invariant:
//
//   For every (h, k) pair inserted, lookup(h) returns k (or fails
//   on table-full, but never returns a different kernel).
//
// Strategy: per iteration, generate N random content hashes, and pair
// each with one of N kernels.  Insert all N; lookup each; verify the
// original kernel comes back.  Random hash distribution exercises probe
// chains.  Run with N up to KERNEL_CACHE_CAP/2 (50% load).
//
// Catches:
//   - Probe-order bugs (linear probe vs Robin Hood inconsistency)
//   - CAS retry loop logic errors (wrong slot claim semantics)
//   - Hash-comparison shortcuts that skip equality verification
//   - Insert returning std::expected error class regressions
// ═══════════════════════════════════════════════════════════════════

#include "property_main.h"
#include "random_input.h"

#include <crucible/KernelCache.h>
#include <fixy/SharedArena.h>

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    using namespace crucible;
    using namespace crucible::fuzz::prop;

    holds_on_each(
        test, plan, "KernelCache insert + lookup round-trip", RunCount{1000},
        [](Draw& draw) noexcept {
            // 64 random content hashes per iteration.
            // KERNEL_CACHE_CAP is typically 1024+; 64 is well under
            // the 50% load threshold so insert won't OOM the table.
            constexpr unsigned N = 64;
            struct Batch {
                ::fixy::FixedArray<ContentHash, N> hashes{};
            };
            Batch b{};
            for (const ::fixy::Index<N> i : ::fixy::IndexRange<N>{}) {
                // Avoid the zero hash (KernelCache may reserve it
                // as a slot-empty sentinel).  Add 1 to guarantee
                // non-zero.
                b.hashes.set(i, ContentHash{draw.word() | 1ULL});
            }
            return b;
        },
        [](const auto& b) {
            constexpr ::foundation::effects::Alloc alloc = ::foundation::effects::testing::test().alloc;
            KernelCache cache{alloc};
            constexpr ::foundation::effects::cap::Nondet nondet = ::foundation::effects::testing::test().nondet;
            constexpr unsigned N = 64;

            // The cache never reads a kernel, so the address of a kernel
            // stands for it.  The N kernels have N addresses, in an arena of
            // the check.
            ::fixy::SharedArena<KernelArena> arena =
                ::fixy::mint_shared_arena<KernelArena>(alloc, ::fixy::Quantity<::fixy::unit::Byte, size_t>{4096});
            ::fixy::FixedList<KernelShare, N> kernels{};
            for ([[maybe_unused]] const ::fixy::Index<N> index : ::fixy::IndexRange<N>{}) {
                if (kernels.append(arena.make<CompiledKernel const>(alloc)).is_err()) return false;
            }
            const auto kernel_of = [&kernels](::fixy::Index<N> index) noexcept -> KernelShare const& {
                return *kernels.view().get(index.raw()).expect("the list holds N kernels");
            };

            for (const ::fixy::Index<N> index : ::fixy::IndexRange<N>{}) {
                // RowHash{} is the bare-type / no-row baseline (raw 0):
                // this fuzzer keys purely on content_hash, so it pins a
                // single row slot of the row-keyed KernelCache for every
                // insert.  insert() returns
                // KernelCache::InsertResult, and table-full is the only
                // error.
                auto ins = cache.insert(alloc, nondet, b.hashes.at(index), RowHash{}, kernel_of(index).another());
                if (ins.is_err()) return false;
            }

            // Lookup each — must return the SAME kernel.
            for (const ::fixy::Index<N> index : ::fixy::IndexRange<N>{}) {
                const std::size_t i = index.raw();
                const KernelCache::FoundKernel actual = cache.lookup(nondet, b.hashes.at(index), RowHash{});
                // Two paths the lookup can return a "wrong" kernel:
                //   1. Returned someone else's kernel (probe bug)
                //   2. Returned no kernel (table-full or lost insert)
                // Either fails the round-trip.
                //
                // Note: if two of our random hashes collide (after
                // the |1 mask, probability still ~2^-64 per pair),
                // the second insert overwrites and the first lookup
                // legitimately returns the SECOND kernel.  Skip the
                // check in that rare case.
                bool collision_with_later = false;
                for (std::size_t j = i + 1; j < N; ++j) {
                    if (b.hashes.at(::fixy::Index<N>::check(j).expect("each later position is below N"))
                        == b.hashes.at(index)) {
                        collision_with_later = true;
                        break;
                    }
                }
                if (collision_with_later) continue;

                const bool is_expected = actual.match(
                    [expected = kernel_of(index).ref()](KernelRef const& kernel) noexcept {
                        return ::fixy::same_object(kernel, expected);
                    },
                    []() noexcept { return false; });
                if (!is_expected) return false;
            }
            return true;
        });
    return 0;
}

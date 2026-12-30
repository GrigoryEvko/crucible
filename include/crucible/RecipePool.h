#pragma once

// Interns recipes so that two kernels with the same semantics hold a Ref of
// the same recipe. Downstream identity, deduplication and cache keys then
// compare the identity of the recipes instead of comparing or rehashing
// fields.
//
// A pool is single-threaded and does no locking on the intern path. The
// recipes live in the arena, so no recipe is freed until the arena is. The
// pool owns its slot table on the heap, and a growth frees the old table.

#include <crucible/NumericalRecipe.h>
#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/Refined.h>
#include <foundation/Brand.h>
#include <foundation/Platform.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Oracle.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible {

// The domain of the capacity of a RecipePool: the count of the slots of its
// table.
struct RecipeCapacityTag final {};

class CRUCIBLE_OWNER RecipePool {
public:
    using ArenaBorrow = ::fixy::Ref<::fixy::BumpArena<RecipeArena>>;
    using Capacity = ::fixy::PowerOfTwo<RecipeCapacityTag, uint32_t>;
    using Size = ::fixy::Monotonic<uint32_t>;
    using init_required_row = ::foundation::effects::Row<::foundation::effects::Effect::Init>;

    // The initial capacity of a pool, as a type.  The table never passes half
    // full, so the initial capacity holds half that many distinct recipes
    // before the first resize.  The lower bound is a floor of the load factor.
    // The power of two lets the probe mask in place of a division.  The count
    // is a constant of each caller, so the type checks it at compile time.
    template <uint32_t Count>
    struct InitialCapacity final {
        static_assert(Count >= 8, "the initial capacity of a RecipePool is at least 8, the floor of its load factor");
        static_assert(::foundation::decide::is_power_of_two_le<std::uint32_t>(Count, UINT32_MAX),
                      "the initial capacity of a RecipePool is a power of two, so the probe masks the key");
    };

    // The arena comes as a Ref from ::fixy::to, with the fresh brand of that
    // call.  The class of the arena names the tag RecipeArena, so each recipe
    // that the pool makes has the brand of its arena.  The pool keeps the Ref
    // with no brand.  This constructor only forwards, and the one body below
    // does the work out of line.
    template <typename CallerRow = init_required_row, ::foundation::brand::IsFreshBrand Brand, uint32_t Count = 32>
        requires ::foundation::effects::Subrow<init_required_row, CallerRow>
    [[gnu::cold]] explicit RecipePool(::fixy::Ref<::fixy::BumpArena<RecipeArena>, Brand> arena,
                                      ::foundation::effects::Init init, InitialCapacity<Count> /*capacity*/ = {},
                                      std::type_identity<CallerRow> = {}) noexcept
        : RecipePool{body_door_{}, ::fixy::erase_brand(arena), init, capacity_of_<Count>} {}

    RecipePool(const RecipePool&) = delete("RecipePool owns interior pointers into arena_");
    RecipePool& operator=(const RecipePool&) = delete("RecipePool owns interior pointers into arena_");
    RecipePool(RecipePool&&) = delete("interior pointers would dangle");
    RecipePool& operator=(RecipePool&&) = delete("interior pointers would dangle");

    // Two calls return a Ref of the same recipe exactly when their arguments
    // agree on every field but the hash. The hash of the argument is ignored:
    // the pool computes and owns that field.
    //
    // The recipe is in the arena, and not in the pool.
    [[nodiscard]] RecipeRef intern(::foundation::effects::Alloc a, const NumericalRecipe& fields)
        CRUCIBLE_NO_THREAD_SAFETY {
        const RecipeHash h = compute_recipe_hash(fields).value();
        const uint64_t hv = h.raw();

        const uint32_t cap = capacity_.value();
        for (uint32_t probe = 0; probe < cap; ++probe) {
            const uint64_t key = hv + probe;
            Slot const& s = slots_.at_masked(key);
            if (s.recipe.is_none()) {
                if ((size_.get() + 1) * 2 > cap) [[unlikely]] {
                    grow_(a);
                    // The table this probe walked no longer exists.
                    return intern(a, fields);
                }
                return install_(a, key, fields, h);
            }
            for (const RecipeRef stored : s.recipe) {
                if (s.hash == hv && semantic_equal_(*stored, fields)) {
                    return stored;
                }
            }
        }
        // The table stays under half full, so the loop finds an empty slot
        // or crosses the growth threshold first.
        ::fixy::fatal("a RecipePool probed each slot and found no empty slot: the table is over half full");
    }

    [[nodiscard, gnu::pure]] uint32_t size() const noexcept { return size_.get(); }
    [[nodiscard, gnu::pure]] uint32_t capacity() const noexcept { return capacity_.value(); }

private:
    struct Slot {
        uint64_t hash = 0;  // meaningful only when the slot is occupied
        ::fixy::Option<RecipeRef> recipe = ::fixy::none;  // none marks an empty slot
    };

    // Only the public constructor names this tag, so only an InitialCapacity
    // reaches the body below.
    struct body_door_ {};

    // The capacity of an InitialCapacity<Count>, built at compile time.  A
    // count that is not a power of two gives the floor 8 here, so the one
    // diagnostic of such a count is the static assertion of InitialCapacity.
    template <uint32_t Count>
    static constexpr Capacity capacity_of_{
        ::foundation::decide::is_power_of_two_le<std::uint32_t>(Count, UINT32_MAX) ? Count : uint32_t{8}};

    [[gnu::cold, gnu::noinline]] RecipePool(body_door_, ArenaBorrow arena, ::foundation::effects::Init init,
                                            Capacity initial_capacity) noexcept
        : arena_{arena},
          slots_{::fixy::mint_masked_array<Slot>(
              init.alloc, ::fixy::MaskedCount::check(initial_capacity.value())
                              .expect("the capacity of a RecipePool is a power of two of at most 2^31"))},
          capacity_{initial_capacity},
          size_{::fixy::mint_monotonic<uint32_t>(0)} {
        // The initializers state the three members, so the check is an oracle
        // of the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, capacity_.value() == initial_capacity.value()
                                                                            && slots_.size() == initial_capacity.value()
                                                                            && size_.get() == 0);
    }

    [[nodiscard, gnu::pure]] static constexpr bool semantic_equal_(const NumericalRecipe& a,
                                                                   const NumericalRecipe& b) noexcept {
        // The hash field is deliberately not compared. The stored one is
        // derived from the fields below, and the argument's is ignored.
        return a.accum_dtype == b.accum_dtype && a.out_dtype == b.out_dtype && a.reduction_algo == b.reduction_algo
            && a.rounding == b.rounding && a.scale_policy == b.scale_policy && a.softmax == b.softmax
            && a.determinism == b.determinism && a.flags == b.flags;
    }

    // Installs the recipe in the slot of key.
    [[nodiscard]] RecipeRef install_(::foundation::effects::Alloc a, uint64_t key, const NumericalRecipe& fields,
                                     RecipeHash h) {
        const auto recipe = arena_->make<NumericalRecipe>(a, fields);
        recipe->hash = h;

        slots_.set_masked(key, Slot{.hash = h.raw(), .recipe = ::fixy::some(RecipeRef{recipe})});
        size_.bump();
        return recipe;
    }

    [[gnu::cold, gnu::noinline]]
    void grow_(::foundation::effects::Alloc a) {
        const uint32_t old_size = size_.get();
        const uint32_t new_cap = capacity_.value() * 2;
        ::fixy::MaskedArray<Slot> grown = ::fixy::mint_masked_array<Slot>(
            a, ::fixy::MaskedCount::check(new_cap).expect("the doubled capacity of a RecipePool is at most 2^31"));

        // Each probe reads its slot of the new table, and the first empty slot
        // takes the slot of the old table.
        uint32_t reinserted = 0;
        for (const Slot& s : slots_.view()) {
            for (const RecipeRef stored : s.recipe) {
                for (uint32_t probe = 0; probe < new_cap; ++probe) {
                    if (grown.at_masked(s.hash + probe).recipe.is_some()) continue;
                    grown.set_masked(s.hash + probe, Slot{.hash = s.hash, .recipe = ::fixy::some(stored)});
                    ++reinserted;
                    break;
                }
            }
        }
        // The new table takes the place of the old one, whose storage ends here.
        slots_ = std::move(grown);
        capacity_ = ::fixy::mint_power_of_two<RecipeCapacityTag>(new_cap).expect(
            "the doubled capacity of a RecipePool fits 32 bits");
        CRUCIBLE_POST(0, reinserted == old_size);
        size_.advance(reinserted);
    }

    ArenaBorrow arena_;
    ::fixy::MaskedArray<Slot, ::fixy::UntilReplaced> slots_;
    Capacity capacity_;
    Size size_;
};

}  // namespace crucible

// Copyright (c) Grigory Evko
// Licensed under the Apache License, Version 2.0
//
// The two admission axes compose differently: tolerance is a chain, and
// recipe family is a partial order with a bottom and a wildcard top. Most of
// what follows probes the places where that difference shows.

#include <crucible/NumericalRecipe.h>
#include <crucible/RecipePool.h>
#include <crucible/RecipeRegistry.h>
#include <fixy/Bands.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <fixy/check/Check.h>
#include <array>
#include <type_traits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using crucible::NumericalRecipe;
using crucible::RecipeError;
using crucible::RecipeHash;
using crucible::RecipePool;
using crucible::RecipeRegistry;
using crucible::ReductionAlgo;
using crucible::ReductionDeterminism;
using crucible::ScalarType;
using crucible::recipe_family_of;
using crucible::tolerance_of;
using ::fixy::BumpArena;
using crucible::RecipeArena;
using ::fixy::RecipeFamily;
using ::fixy::RecipeFamilyLattice;
using ::fixy::RecipeSpec;
using ::fixy::Tolerance;
using ::fixy::ToleranceLattice;

namespace names = crucible::recipe_names;

auto g_test = ::foundation::effects::testing::test();
inline ::foundation::effects::Alloc alloc_cap() noexcept { return g_test.alloc; }
inline ::foundation::effects::Init init_cap() noexcept { return ::foundation::effects::testing::init(); }

// A context whose row is empty, which each read of the registry admits.
[[nodiscard]] constexpr ::fixy::HotFgCtx grant_pure() noexcept { return ::foundation::effects::testing::foreground(); }

[[nodiscard]] inline auto entries_view(const RecipeRegistry& reg) noexcept { return reg.entries(grant_pure()).value(); }

using RecipeRef = RecipeRegistry::RecipeRef;

// Two specs are the same when the recipe and both axes agree.
[[nodiscard]] bool same_spec(RecipeSpec<RecipeRef> const& lhs, RecipeSpec<RecipeRef> const& rhs) noexcept {
    return ::fixy::same_object(lhs.peek(), rhs.peek()) && lhs.grade() == rhs.grade();
}

// The value of a lookup that hits.  A miss ends the test.
template <class Found>
[[nodiscard]] auto hit(Found found) noexcept {
    return std::move(found).expect("the lookup hits");
}

// The error of a lookup that misses.  A hit ends the test.
template <class Found>
[[nodiscard]] RecipeError miss(Found found) noexcept {
    return std::move(found).err().expect("the lookup misses");
}

}  // namespace

[[gnu::cold]] int main() {
    // A concrete recipe always maps to one of the four named families. A
    // sentinel can only come out of the default arm.
    {
        NumericalRecipe r_pairwise{};
        r_pairwise.reduction_algo = ReductionAlgo::PAIRWISE;
        CRUCIBLE_TEST_ASSERT(kTest, recipe_family_of(r_pairwise) == RecipeFamily::Pairwise);

        NumericalRecipe r_linear{};
        r_linear.reduction_algo = ReductionAlgo::LINEAR;
        CRUCIBLE_TEST_ASSERT(kTest, recipe_family_of(r_linear) == RecipeFamily::Linear);

        NumericalRecipe r_kahan{};
        r_kahan.reduction_algo = ReductionAlgo::KAHAN;
        CRUCIBLE_TEST_ASSERT(kTest, recipe_family_of(r_kahan) == RecipeFamily::Kahan);

        NumericalRecipe r_block{};
        r_block.reduction_algo = ReductionAlgo::BLOCK_STABLE;
        CRUCIBLE_TEST_ASSERT(kTest, recipe_family_of(r_block) == RecipeFamily::BlockStable);

        static_assert(noexcept(recipe_family_of(std::declval<const NumericalRecipe&>())));
    }

    BumpArena<RecipeArena> arena =
        ::fixy::mint_bump_arena<RecipeArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 20});
    RecipePool pool{::fixy::to(arena), init_cap()};
    RecipeRegistry reg{::fixy::to(pool), alloc_cap()};

    {
        auto found = reg.by_name_spec(grant_pure(), names::kF32Strict);
        static_assert(std::is_same_v<decltype(found), ::fixy::Result<RecipeSpec<RecipeRef>, RecipeError>>);
        auto const spec = hit(std::move(found));
        CRUCIBLE_TEST_ASSERT(kTest, spec.peek()->determinism == ReductionDeterminism::BITEXACT_STRICT);
        CRUCIBLE_TEST_ASSERT(kTest, spec.peek()->reduction_algo == ReductionAlgo::PAIRWISE);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::tolerance_of(spec) == Tolerance::BITEXACT);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::recipe_family_of(spec) == RecipeFamily::Pairwise);
    }

    // The lookup pairs the recipe with its two axes and transforms neither, so
    // both must equal what the recipe yields on its own.
    {
        for (const auto& entry : entries_view(reg)) {
            auto const spec = hit(reg.by_name_spec(grant_pure(), entry.name));
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_object(spec.peek(), entry.recipe));
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::tolerance_of(spec) == tolerance_of(*entry.recipe));
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::recipe_family_of(spec) == recipe_family_of(*entry.recipe));
        }
    }

    // The spec is an additive overlay on the plain lookup, so an unknown key
    // surfaces the lookup error before either axis is examined.
    {
        CRUCIBLE_TEST_ASSERT(kTest,
                             miss(reg.by_name_spec(grant_pure(), "nonexistent_recipe")) == RecipeError::NameNotFound);
    }

    // FP16 tensor-core fragments give different bits on different vendors, so
    // this recipe is UNORDERED and lands at the bottom of the lattice.
    {
        const RecipeHash hash = hit(reg.by_name(grant_pure(), names::kF16F32AccumTc))->hash;

        auto const spec = hit(reg.by_hash_spec(grant_pure(), hash));
        CRUCIBLE_TEST_ASSERT(kTest, spec.peek()->hash == hash);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::tolerance_of(spec) == Tolerance::RELAXED);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::recipe_family_of(spec) == RecipeFamily::Pairwise);
    }

    {
        const RecipeHash bogus{0xFEEDFACEDEADBEEFULL};
        CRUCIBLE_TEST_ASSERT(kTest, miss(reg.by_hash_spec(grant_pure(), bogus)) == RecipeError::HashNotFound);
    }

    // A recovery path resolves by hash while a live registry resolves by name.
    // The two must produce equal specs, or recovery would silently admit a
    // different set of requests.
    {
        for (const auto& entry : entries_view(reg)) {
            auto const by_n = hit(reg.by_name_spec(grant_pure(), entry.name));
            auto const by_h = hit(reg.by_hash_spec(grant_pure(), entry.recipe->hash));
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_object(by_n.peek(), by_h.peek()));
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::tolerance_of(by_n) == ::fixy::tolerance_of(by_h));
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::recipe_family_of(by_n) == ::fixy::recipe_family_of(by_h));
            CRUCIBLE_TEST_ASSERT(kTest, same_spec(by_n, by_h));
        }
    }

    // A request is admitted when it sits at or below the spec on both axes.
    {
        auto spec = hit(reg.by_name_spec(grant_pure(), names::kF32Strict));

        // Exact match on both axes.
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(spec, Tolerance::BITEXACT, RecipeFamily::Pairwise));

        // A weaker tolerance request: ULP_FP8 sits below BITEXACT on the chain.
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(spec, Tolerance::ULP_FP8, RecipeFamily::Pairwise));

        // None is the family bottom, so a consumer that pins no family is
        // admitted by any producer.
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(spec, Tolerance::BITEXACT, RecipeFamily::None));
    }

    // The named families are siblings, incomparable in the partial order, so
    // agreeing on tolerance is not enough to be admitted.
    {
        auto spec = hit(reg.by_name_spec(grant_pure(), names::kF32Strict));
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::tolerance_of(spec) == Tolerance::BITEXACT);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::recipe_family_of(spec) == RecipeFamily::Pairwise);

        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(spec, Tolerance::BITEXACT, RecipeFamily::Kahan));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(spec, Tolerance::BITEXACT, RecipeFamily::BlockStable));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(spec, Tolerance::BITEXACT, RecipeFamily::Linear));
    }

    // The mirror case: a relaxed producer sits below a bit-exact request on the
    // tolerance chain, so agreeing on family is not enough either.
    {
        auto spec = hit(reg.by_name_spec(grant_pure(), names::kF32Ordered));
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::tolerance_of(spec) == Tolerance::RELAXED);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::recipe_family_of(spec) == RecipeFamily::Pairwise);

        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(spec, Tolerance::BITEXACT, RecipeFamily::Pairwise));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(spec, Tolerance::ULP_FP16, RecipeFamily::Pairwise));
    }

    {
        // No starter recipe carries a sentinel family, so both specs here are
        // synthesized. This one sits at the family bottom.
        RecipeSpec<const NumericalRecipe*> bottom_spec =
            ::fixy::mint_recipe_spec<const NumericalRecipe*>(nullptr, Tolerance::RELAXED, RecipeFamily::None);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(bottom_spec, Tolerance::RELAXED, RecipeFamily::None));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(bottom_spec, Tolerance::RELAXED, RecipeFamily::Pairwise));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(bottom_spec, Tolerance::ULP_FP16, RecipeFamily::None));

        // And this one at the family top.
        RecipeSpec<const NumericalRecipe*> top_spec =
            ::fixy::mint_recipe_spec<const NumericalRecipe*>(nullptr, Tolerance::BITEXACT, RecipeFamily::Any);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(top_spec, Tolerance::BITEXACT, RecipeFamily::Pairwise));
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(top_spec, Tolerance::BITEXACT, RecipeFamily::Kahan));
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(top_spec, Tolerance::BITEXACT, RecipeFamily::BlockStable));
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(top_spec, Tolerance::ULP_FP8, RecipeFamily::Linear));
    }

    // The join is idempotent on both axes.
    {
        auto a = hit(reg.by_name_spec(grant_pure(), names::kF32Strict));
        auto b = hit(reg.by_name_spec(grant_pure(), names::kF32Strict));
        auto c = a.compose(b);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::tolerance_of(c) == Tolerance::BITEXACT);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::recipe_family_of(c) == RecipeFamily::Pairwise);
    }

    // The composition of two specs claims what both claim: the looser tier,
    // and the family that the two share.  Two siblings share no named family,
    // and the result names none.  A composition that took the tighter tier
    // or the wildcard can claim more than either input.  Every starter recipe
    // is Pairwise, and the test synthesizes the second spec.
    {
        auto a = hit(reg.by_name_spec(grant_pure(), names::kF32Strict));
        RecipeSpec<RecipeRef> synth_kahan =
            ::fixy::mint_recipe_spec(a.peek(), Tolerance::ULP_FP16, RecipeFamily::Kahan);

        auto composed = a.compose(synth_kahan);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::tolerance_of(composed) == Tolerance::ULP_FP16);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::recipe_family_of(composed) == RecipeFamily::None);
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(composed, Tolerance::BITEXACT, RecipeFamily::None));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(composed, Tolerance::ULP_FP16, RecipeFamily::Pairwise));
    }

    // Both axes are runtime data, so neither can collapse away. One byte per
    // axis rides alongside the pointer.
    {
        using SpecPtr = RecipeSpec<RecipeRef>;
        static_assert(sizeof(SpecPtr) >= sizeof(RecipeRef) + 2);
        static_assert(!std::is_same_v<SpecPtr, RecipeSpec<int>>);
    }

    // The spec is a passive overlay, so it carries the interned pointer itself
    // rather than a copy of the recipe.
    {
        RecipeRef const expected_ref = hit(reg.by_name(grant_pure(), names::kF32Strict));

        auto spec = hit(reg.by_name_spec(grant_pure(), names::kF32Strict));
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_object(spec.peek(), expected_ref));

        RecipeRef const moved = std::move(spec).consume();
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_object(moved, expected_ref));
    }

    // Two specs are the same when the pointer and both axes agree. Repeated
    // lookups that carried any hidden state would fail here, which replay
    // depends on.
    {
        auto s1 = hit(reg.by_name_spec(grant_pure(), names::kBf16F32AccumTc));
        auto s2 = hit(reg.by_name_spec(grant_pure(), names::kBf16F32AccumTc));
        auto s3 = hit(reg.by_hash_spec(grant_pure(), s1.peek()->hash));
        CRUCIBLE_TEST_ASSERT(kTest, same_spec(s1, s2));
        CRUCIBLE_TEST_ASSERT(kTest, same_spec(s1, s3));

        // A different recipe must compare unequal, or the comparison would be
        // vacuous.
        auto s4 = hit(reg.by_name_spec(grant_pure(), names::kF32Strict));
        CRUCIBLE_TEST_ASSERT(kTest, !same_spec(s1, s4));
    }

    // Every cell of the grid is checked against the pointwise ordering on each
    // axis, so any drift between the admission body and the two lattices shows
    // up here. The sentinel families are left out and probed on their own.
    {
        constexpr Tolerance kTiers[] = {
            Tolerance::RELAXED,  Tolerance::ULP_INT8, Tolerance::ULP_FP8,  Tolerance::ULP_FP16,
            Tolerance::ULP_FP32, Tolerance::ULP_FP64, Tolerance::BITEXACT,
        };
        constexpr RecipeFamily kFamilies[] = {
            RecipeFamily::Linear,
            RecipeFamily::Pairwise,
            RecipeFamily::Kahan,
            RecipeFamily::BlockStable,
        };

        int total_decisions = 0;
        for (const auto& entry : entries_view(reg)) {
            auto spec = hit(reg.by_name_spec(grant_pure(), entry.name));
            const auto spec_tier = ::fixy::tolerance_of(spec);
            const auto spec_fam = ::fixy::recipe_family_of(spec);
            for (auto req_tier : kTiers) {
                for (auto req_fam : kFamilies) {
                    const bool tier_ok = ToleranceLattice::leq(req_tier, spec_tier);
                    const bool fam_ok = RecipeFamilyLattice::leq(req_fam, spec_fam);
                    const bool expected = tier_ok && fam_ok;
                    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(spec, req_tier, req_fam) == expected);
                    ++total_decisions;
                }
            }
        }
        CRUCIBLE_TEST_ASSERT(kTest, total_decisions == 8 * 7 * 4);
    }

    // Every unordered pair of distinct named families, taken in both
    // directions, must reject. Holding the tolerance tier equal isolates the
    // family axis.
    {
        constexpr RecipeFamily kFamilies[] = {
            RecipeFamily::Linear,
            RecipeFamily::Pairwise,
            RecipeFamily::Kahan,
            RecipeFamily::BlockStable,
        };

        int rejection_count = 0;
        for (size_t i = 0; i < 4; ++i) {
            for (size_t j = i + 1; j < 4; ++j) {
                RecipeSpec<const NumericalRecipe*> spec_i =
                    ::fixy::mint_recipe_spec<const NumericalRecipe*>(nullptr, Tolerance::BITEXACT, kFamilies[i]);
                RecipeSpec<const NumericalRecipe*> spec_j =
                    ::fixy::mint_recipe_spec<const NumericalRecipe*>(nullptr, Tolerance::BITEXACT, kFamilies[j]);
                CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(spec_i, Tolerance::BITEXACT, kFamilies[j]));
                CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(spec_j, Tolerance::BITEXACT, kFamilies[i]));
                rejection_count += 2;
            }
        }
        CRUCIBLE_TEST_ASSERT(kTest, rejection_count == 12);
    }

    // Every sibling pair composes to a spec that names no family, and the
    // tolerance axis, equal on the two sides, stays where it was.
    {
        constexpr RecipeFamily kFamilies[] = {
            RecipeFamily::Linear,
            RecipeFamily::Pairwise,
            RecipeFamily::Kahan,
            RecipeFamily::BlockStable,
        };

        auto base_recipe = hit(reg.by_name_spec(grant_pure(), names::kF32Strict)).peek();

        int join_count = 0;
        for (size_t i = 0; i < 4; ++i) {
            for (size_t j = i + 1; j < 4; ++j) {
                RecipeSpec<RecipeRef> spec_i = ::fixy::mint_recipe_spec(base_recipe, Tolerance::ULP_FP16, kFamilies[i]);
                RecipeSpec<RecipeRef> spec_j = ::fixy::mint_recipe_spec(base_recipe, Tolerance::ULP_FP16, kFamilies[j]);
                auto composed = spec_i.compose(spec_j);
                CRUCIBLE_TEST_ASSERT(kTest, ::fixy::tolerance_of(composed) == Tolerance::ULP_FP16);
                CRUCIBLE_TEST_ASSERT(kTest, ::fixy::recipe_family_of(composed) == RecipeFamily::None);
                ++join_count;
            }
        }
        CRUCIBLE_TEST_ASSERT(kTest, join_count == 6);  // one per unordered pair of four families
    }

    // The two caps of the family axis: the wildcard admits every named family,
    // and the bottom admits nothing but itself.
    {
        constexpr RecipeFamily kFamilies[] = {
            RecipeFamily::Linear,
            RecipeFamily::Pairwise,
            RecipeFamily::Kahan,
            RecipeFamily::BlockStable,
        };

        RecipeSpec<const NumericalRecipe*> any_spec =
            ::fixy::mint_recipe_spec<const NumericalRecipe*>(nullptr, Tolerance::BITEXACT, RecipeFamily::Any);
        for (auto fam : kFamilies) {
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(any_spec, Tolerance::BITEXACT, fam));
        }
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(any_spec, Tolerance::BITEXACT, RecipeFamily::None));

        RecipeSpec<const NumericalRecipe*> none_spec =
            ::fixy::mint_recipe_spec<const NumericalRecipe*>(nullptr, Tolerance::BITEXACT, RecipeFamily::None);
        for (auto fam : kFamilies) {
            CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(none_spec, Tolerance::BITEXACT, fam));
        }
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(none_spec, Tolerance::BITEXACT, RecipeFamily::None));
    }

    // A spec recovered from nothing but a persisted hash must admit exactly
    // what the live one admits. The second arena and registry below stand in
    // for a process that starts with no registry of its own.
    {
        constexpr Tolerance kTiers[] = {
            Tolerance::RELAXED,
            Tolerance::ULP_FP16,
            Tolerance::BITEXACT,
        };
        constexpr RecipeFamily kFamilies[] = {
            RecipeFamily::None,
            RecipeFamily::Pairwise,
            RecipeFamily::Kahan,
            RecipeFamily::Any,
        };

        // The persisted hash of each entry, and the second registry that
        // resolves it.
        BumpArena<RecipeArena> arena2 =
            ::fixy::mint_bump_arena<RecipeArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 20});
        RecipePool pool2{::fixy::to(arena2), init_cap()};
        RecipeRegistry reg2{::fixy::to(pool2), alloc_cap()};

        for (const auto& entry : entries_view(reg)) {
            const RecipeHash persisted = entry.recipe->hash;
            auto const live_spec = hit(reg.by_name_spec(grant_pure(), entry.name));
            auto const recovered = hit(reg2.by_hash_spec(grant_pure(), persisted));

            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::tolerance_of(live_spec) == ::fixy::tolerance_of(recovered));
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::recipe_family_of(live_spec) == ::fixy::recipe_family_of(recovered));

            for (auto t : kTiers) {
                for (auto f : kFamilies) {
                    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(live_spec, t, f) == ::fixy::admits(recovered, t, f));
                }
            }
        }
    }

    // The registry only ever hands out a Ref, which copies freely. A
    // move-only carrier is exercised here so the admission and join surface
    // stays honest for a payload that cannot be copied.
    {
        struct MoveOnlyT {
            int v{0};
            MoveOnlyT() = default;
            explicit MoveOnlyT(int x) : v{x} {}
            MoveOnlyT(MoveOnlyT&&) = default;
            MoveOnlyT& operator=(MoveOnlyT&&) = default;
            MoveOnlyT(MoveOnlyT const&) = delete;
            MoveOnlyT& operator=(MoveOnlyT const&) = delete;
        };

        static_assert(!std::is_copy_constructible_v<RecipeSpec<MoveOnlyT>>);
        static_assert(std::is_move_constructible_v<RecipeSpec<MoveOnlyT>>);

        RecipeSpec<MoveOnlyT> a = ::fixy::mint_recipe_spec(MoveOnlyT{42}, Tolerance::ULP_FP16, RecipeFamily::Kahan);
        RecipeSpec<MoveOnlyT> b = ::fixy::mint_recipe_spec(MoveOnlyT{99}, Tolerance::BITEXACT, RecipeFamily::Kahan);

        // The composition keeps the looser tier and the shared family, and it
        // keeps the left carrier.
        auto composed = std::move(a).compose(b);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::tolerance_of(composed) == Tolerance::ULP_FP16);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::recipe_family_of(composed) == RecipeFamily::Kahan);
        CRUCIBLE_TEST_ASSERT(kTest, composed.peek().v == 42);

        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(composed, Tolerance::ULP_FP8, RecipeFamily::Kahan));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(composed, Tolerance::BITEXACT, RecipeFamily::Kahan));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(composed, Tolerance::ULP_FP16, RecipeFamily::Pairwise));
    }

    // The sentinels on the request side, rather than on the spec side. A None
    // request sits at the bottom, so every spec admits it: that is a consumer
    // pinning no family at all. An Any request sits at the top and is below
    // nothing but itself, so only a wildcard spec admits it.
    {
        auto strict_spec = hit(reg.by_name_spec(grant_pure(), names::kF32Strict));
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::recipe_family_of(strict_spec) == RecipeFamily::Pairwise);

        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(strict_spec, Tolerance::BITEXACT, RecipeFamily::None));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(strict_spec, Tolerance::BITEXACT, RecipeFamily::Any));

        int none_admits = 0;
        int any_rejects = 0;
        for (const auto& entry : entries_view(reg)) {
            auto spec = hit(reg.by_name_spec(grant_pure(), entry.name));
            // The spec's own tier is the tightest one it admits, so probing at that
            // tier isolates the family axis.
            if (::fixy::admits(spec, ::fixy::tolerance_of(spec), RecipeFamily::None)) ++none_admits;
            if (!::fixy::admits(spec, ::fixy::tolerance_of(spec), RecipeFamily::Any)) ++any_rejects;
        }
        CRUCIBLE_TEST_ASSERT(kTest, none_admits == int{RecipeRegistry::STARTER_COUNT});
        CRUCIBLE_TEST_ASSERT(kTest, any_rejects == int{RecipeRegistry::STARTER_COUNT});

        // A wildcard spec admits both sentinel requests.
        RecipeSpec<const NumericalRecipe*> wildcard_spec =
            ::fixy::mint_recipe_spec<const NumericalRecipe*>(nullptr, Tolerance::BITEXACT, RecipeFamily::Any);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(wildcard_spec, Tolerance::BITEXACT, RecipeFamily::None));
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(wildcard_spec, Tolerance::BITEXACT, RecipeFamily::Any));

        // A bottom spec admits only the bottom request. An Any request is above
        // it, and the ordering runs from request to spec, so it is rejected.
        RecipeSpec<const NumericalRecipe*> none_spec =
            ::fixy::mint_recipe_spec<const NumericalRecipe*>(nullptr, Tolerance::BITEXACT, RecipeFamily::None);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::admits(none_spec, Tolerance::BITEXACT, RecipeFamily::None));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::admits(none_spec, Tolerance::BITEXACT, RecipeFamily::Any));
    }

    ::fixy::check::pass(kTest, "ok\n");
    return 0;
}

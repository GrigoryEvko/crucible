// Copyright (c) Grigory Evko
// Licensed under the Apache License, Version 2.0
//
// The registry interns its starter specifications into a pool at
// construction, so that every lookup of the same recipe yields one
// canonical pointer no matter which way it is reached.
//
// Two things about a recipe are durable and therefore cannot move
// silently.  Its name is what source code pins, and its hash is what
// persisted entries record.  Changing either breaks consumers that have
// already committed to it, so the fields of each starter recipe and the
// hash it produces are both pinned below.

#include <crucible/NumericalRecipe.h>
#include <crucible/RecipePool.h>
#include <crucible/RecipeRegistry.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>

#include <fixy/check/Check.h>
#include <cinttypes>
#include <type_traits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using crucible::NumericalRecipe;
using crucible::RecipeError;
using crucible::RecipePool;
using crucible::RecipeRegistry;
using crucible::ReductionAlgo;
using crucible::ReductionDeterminism;
using ::foundation::core::RoundingMode;
using crucible::ScalarType;
using crucible::ScalePolicy;
using crucible::SoftmaxRecurrence;
using fixy::BumpArena;
using crucible::RecipeArena;

namespace names = crucible::recipe_names;

// The block size of each arena of the test.
constexpr ::fixy::Quantity<::fixy::unit::Byte, size_t> kArenaBlock{size_t{1} << 20};

namespace eff = ::foundation::effects;

auto g_test = eff::testing::test();
inline eff::Alloc alloc_cap() noexcept { return g_test.alloc; }
inline eff::Init init_cap() noexcept { return eff::testing::init(); }

// The Ref that to() gives, with the fresh brand of its call.
using MintedPoolBorrow = decltype(::fixy::to(std::declval<RecipePool&>()));

// A context whose row is empty, which each read of the registry admits.  The
// reads take the row of the context, so a context that holds an effect does
// not pass.
[[nodiscard]] constexpr ::fixy::HotFgCtx grant_pure() noexcept { return eff::testing::foreground(); }

template <typename Ctx>
concept ReadsByName =
    requires(RecipeRegistry const& reg, Ctx const& ctx, ::fixy::TextView name) { reg.by_name(ctx, name); };
static_assert(ReadsByName<::fixy::HotFgCtx>);
static_assert(!ReadsByName<::fixy::TestRunnerCtx>);
static_assert(!ReadsByName<::fixy::ColdInitCtx>);

[[nodiscard]] inline auto entries_view(const RecipeRegistry& reg) noexcept { return reg.entries(grant_pure()).value(); }

}  // namespace

[[gnu::cold]] int main() {
    {
        // The registry holds interior pointers into the pool's arena, so
        // copying or moving it would leave those pointers behind.
        static_assert(!std::is_copy_constructible_v<RecipeRegistry>);
        static_assert(!std::is_copy_assignable_v<RecipeRegistry>);
        static_assert(!std::is_move_constructible_v<RecipeRegistry>);
        static_assert(!std::is_move_assignable_v<RecipeRegistry>);

        static_assert(RecipeRegistry::STARTER_COUNT == 8);
        static_assert(RecipeRegistry::size() == 8);
        static_assert(std::is_same_v<RecipeRegistry::PoolBorrow, ::fixy::Ref<RecipePool>>);
        static_assert(sizeof(RecipeRegistry::PoolBorrow) == sizeof(RecipePool*));
        static_assert(std::is_constructible_v<RecipeRegistry, MintedPoolBorrow, eff::Alloc>,
                      "RecipeRegistry takes the Ref that to() gives");
        static_assert(!std::is_constructible_v<RecipeRegistry, RecipeRegistry::PoolBorrow, eff::Alloc>,
                      "RecipeRegistry refuses a borrow that names no brand");
        using EntryView = ::fixy::View<RecipeRegistry::Entry const, RecipeRegistry::STARTER_COUNT>;
        static_assert(
            std::is_same_v<RecipeRegistry::Entries, ::fixy::Tagged<EntryView, ::fixy::tags::source::JsonRegistry>>);
        static_assert(sizeof(RecipeRegistry::Entries) == sizeof(EntryView));
        static_assert(!std::is_convertible_v<EntryView, RecipeRegistry::Entries>);
        static_assert(eff::Subrow<RecipeRegistry::pure_projection_row, eff::Row<>>);
        static_assert(!eff::Subrow<eff::Row<eff::Effect::IO>, RecipeRegistry::pure_projection_row>);
        static_assert(!eff::Subrow<eff::Row<eff::Effect::Init>, RecipeRegistry::pure_projection_row>);

        static_assert(crucible::detail_recipe_registry::kStarterRecipes.size() == RecipeRegistry::STARTER_COUNT);
    }

    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap()};
        RecipeRegistry reg{::fixy::to(pool), alloc_cap()};

        CRUCIBLE_TEST_ASSERT(kTest, entries_view(reg).size() == RecipeRegistry::STARTER_COUNT);
        CRUCIBLE_TEST_ASSERT(kTest, pool.size() == RecipeRegistry::STARTER_COUNT);

        for (const auto& e : entries_view(reg)) {
            CRUCIBLE_TEST_ASSERT(kTest, e.name.size() != 0);
            // The stored hash must be the one its own fields produce, not a
            // value copied in from the specification.
            CRUCIBLE_TEST_ASSERT(kTest, e.recipe->hash == crucible::compute_recipe_hash(*e.recipe).value());
            CRUCIBLE_TEST_ASSERT(kTest, e.recipe->accum_dtype == ScalarType::Float);
            // FP16 and BF16 tensor-core fragments are not bit-identical
            // across vendors, so no such recipe claims a bit-exact tier.
            bool const is_half_output =
                e.recipe->out_dtype == ScalarType::Half || e.recipe->out_dtype == ScalarType::BFloat16;
            CRUCIBLE_TEST_ASSERT(kTest, !is_half_output || !crucible::permits_tensor_cores(e.recipe->determinism)
                                            || !crucible::is_bitexact(e.recipe->determinism));
        }
    }

    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap()};
        RecipeRegistry reg{::fixy::to(pool), alloc_cap()};

        CRUCIBLE_TEST_ASSERT(kTest, entries_view(reg).size() == RecipeRegistry::STARTER_COUNT);

        // True when exactly one entry of the registry holds the recipe.
        const auto is_held_once = [&reg](RecipeRegistry::RecipeRef const& recipe) noexcept {
            std::size_t holders = 0;
            for (const auto& e : entries_view(reg)) {
                if (::fixy::same_object(e.recipe, recipe)) ++holders;
            }
            return holders == 1;
        };

        const ::fixy::FixedArray<::fixy::TextView, 8> known_names{
            names::kF32Strict,
            names::kF32Ordered,
            names::kF16F32AccumTc,
            names::kF16F32AccumOrdered,
            names::kBf16F32AccumTc,
            names::kBf16F32AccumOrdered,
            names::kFp8E4m3F32AccumMxOrd,
            names::kFp8E5m2F32AccumMxOrd,
        };

        for (auto n : known_names) {
            RecipeRegistry::RecipeRef const r = reg.by_name(grant_pure(), n).expect("a starter recipe lookup hits");
            // Lookup by name must land on a pointer the pool already owns,
            // not on a fresh copy of the same recipe.
            CRUCIBLE_TEST_ASSERT(kTest, is_held_once(r));
        }

        RecipeRegistry::RecipeRef const first =
            reg.by_name(grant_pure(), names::kF16F32AccumTc).expect("the starter is present");
        RecipeRegistry::RecipeRef const second =
            reg.by_name(grant_pure(), names::kF16F32AccumTc).expect("the starter is present");
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_object(first, second));
    }

    // Lookup by name is exact and case-sensitive, so the near-misses
    // below have to miss just as firmly as the nonsense ones.
    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap()};
        RecipeRegistry reg{::fixy::to(pool), alloc_cap()};

        const ::fixy::FixedArray<::fixy::TextView, 9> missing{
            ::fixy::TextView{"F32_STRICT"},  // wrong case
            ::fixy::TextView{"f32_Strict"},  // mixed case
            ::fixy::TextView{"f32-strict"},  // dash instead of underscore
            ::fixy::TextView{"f32_strict "},  // trailing whitespace
            ::fixy::TextView{" f32_strict"},  // leading whitespace
            ::fixy::TextView{""},  // empty
            ::fixy::TextView{"this_recipe_does_not_exist"},  // bogus
            ::fixy::TextView{"f32"},  // truncated
            ::fixy::TextView{"f32_strict_unknown_suffix"},  // extended
        };

        for (auto n : missing) {
            auto r = reg.by_name(grant_pure(), n);
            CRUCIBLE_TEST_ASSERT(kTest, r.is_err() && "missing recipe must not hit");
            CRUCIBLE_TEST_ASSERT(kTest, std::move(r).err().expect("the lookup missed") == RecipeError::NameNotFound);
        }
    }

    // A name is a contract.  Swapping the dtype or the determinism tier
    // behind an existing name changes what every consumer that pinned it
    // receives, without any of them changing a line.
    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap()};
        RecipeRegistry reg{::fixy::to(pool), alloc_cap()};

        {
            auto r = reg.by_name(grant_pure(), names::kF32Strict);
            RecipeRegistry::RecipeRef const recipe = std::move(r).expect("the starter is present");
            const auto& x = *recipe;
            CRUCIBLE_TEST_ASSERT(kTest, x.accum_dtype == ScalarType::Float);
            CRUCIBLE_TEST_ASSERT(kTest, x.out_dtype == ScalarType::Float);
            CRUCIBLE_TEST_ASSERT(kTest, x.determinism == ReductionDeterminism::BITEXACT_STRICT);
            CRUCIBLE_TEST_ASSERT(kTest, x.scale_policy == ScalePolicy::NONE);
            CRUCIBLE_TEST_ASSERT(kTest, x.softmax == SoftmaxRecurrence::ONLINE_LSE);
            CRUCIBLE_TEST_ASSERT(kTest, crucible::is_bitexact(x.determinism));
            // The strictest determinism tier rules tensor cores out.
            CRUCIBLE_TEST_ASSERT(kTest, !crucible::permits_tensor_cores(x.determinism));
        }

        // FP16 and BF16 tensor-core fragments give different bits on
        // different vendors, so the two tensor-core recipes are UNORDERED.
        {
            auto r = reg.by_name(grant_pure(), names::kF16F32AccumTc);
            RecipeRegistry::RecipeRef const recipe = std::move(r).expect("the starter is present");
            const auto& x = *recipe;
            CRUCIBLE_TEST_ASSERT(kTest, x.accum_dtype == ScalarType::Float);
            CRUCIBLE_TEST_ASSERT(kTest, x.out_dtype == ScalarType::Half);
            CRUCIBLE_TEST_ASSERT(kTest, x.determinism == ReductionDeterminism::UNORDERED);
            CRUCIBLE_TEST_ASSERT(kTest, !crucible::is_bitexact(x.determinism));
            CRUCIBLE_TEST_ASSERT(kTest, crucible::permits_tensor_cores(x.determinism));
        }

        {
            auto r = reg.by_name(grant_pure(), names::kBf16F32AccumTc);
            RecipeRegistry::RecipeRef const recipe = std::move(r).expect("the starter is present");
            const auto& x = *recipe;
            CRUCIBLE_TEST_ASSERT(kTest, x.accum_dtype == ScalarType::Float);
            CRUCIBLE_TEST_ASSERT(kTest, x.out_dtype == ScalarType::BFloat16);
            CRUCIBLE_TEST_ASSERT(kTest, x.determinism == ReductionDeterminism::UNORDERED);
            CRUCIBLE_TEST_ASSERT(kTest, !crucible::is_bitexact(x.determinism));
        }

        {
            auto r = reg.by_name(grant_pure(), names::kFp8E4m3F32AccumMxOrd);
            RecipeRegistry::RecipeRef const recipe = std::move(r).expect("the starter is present");
            const auto& x = *recipe;
            CRUCIBLE_TEST_ASSERT(kTest, x.accum_dtype == ScalarType::Float);
            CRUCIBLE_TEST_ASSERT(kTest, x.out_dtype == ScalarType::Float8_e4m3fn);
            CRUCIBLE_TEST_ASSERT(kTest, x.scale_policy == ScalePolicy::PER_BLOCK_MX);
            CRUCIBLE_TEST_ASSERT(kTest, x.softmax == SoftmaxRecurrence::NAIVE);
            CRUCIBLE_TEST_ASSERT(kTest, x.determinism == ReductionDeterminism::ORDERED);
            // A block-scaled format cannot reach a bit-exact tier, because
            // the scale factor is itself derived per block.
            CRUCIBLE_TEST_ASSERT(kTest, !crucible::is_bitexact(x.determinism));
            CRUCIBLE_TEST_ASSERT(kTest, crucible::allows_block_scaled_formats(x.determinism));
        }

        {
            auto r = reg.by_name(grant_pure(), names::kFp8E5m2F32AccumMxOrd);
            RecipeRegistry::RecipeRef const recipe = std::move(r).expect("the starter is present");
            const auto& x = *recipe;
            CRUCIBLE_TEST_ASSERT(kTest, x.out_dtype == ScalarType::Float8_e5m2);
            CRUCIBLE_TEST_ASSERT(kTest, x.scale_policy == ScalePolicy::PER_BLOCK_MX);
            CRUCIBLE_TEST_ASSERT(kTest, x.determinism == ReductionDeterminism::ORDERED);
        }
    }

    // Lookup by name is a linear scan, so a duplicate name would not be
    // an error: the first match would win and the second recipe would
    // become unreachable without anything reporting it.
    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap()};
        RecipeRegistry reg{::fixy::to(pool), alloc_cap()};

        // Each name matches exactly one entry: its own.  O(STARTER_COUNT^2).
        for (const auto& e : entries_view(reg)) {
            std::size_t matches = 0;
            for (const auto& other : entries_view(reg)) {
                matches += other.name == e.name ? 1u : 0u;
            }
            CRUCIBLE_TEST_ASSERT(kTest, matches == 1 && "starter recipe name collision");
        }
    }

    // Interning is by content, so two starter specifications that ended
    // up with identical fields would collapse into one pooled recipe and
    // the pool would simply hold fewer entries than there are names.
    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap()};
        RecipeRegistry reg{::fixy::to(pool), alloc_cap()};

        // Each entry matches only itself, by its pooled object and by its
        // hash.  The entries are few, so each pair is compared.
        for (const auto& e : entries_view(reg)) {
            std::size_t same_objects = 0;
            std::size_t same_hashes = 0;
            for (const auto& other : entries_view(reg)) {
                if (::fixy::same_object(e.recipe, other.recipe)) ++same_objects;
                if (e.recipe->hash.raw() == other.recipe->hash.raw()) ++same_hashes;
            }
            CRUCIBLE_TEST_ASSERT(kTest, same_objects == 1 && "two starter recipes intern to the same pointer");
            CRUCIBLE_TEST_ASSERT(kTest, same_hashes == 1 && "two starter recipes share a Family-A hash");
        }

        CRUCIBLE_TEST_ASSERT(kTest, entries_view(reg).size() == RecipeRegistry::STARTER_COUNT);
    }

    // Persisted entries refer to a recipe by its hash, so these values
    // are a wire format.  A change to a recipe's fields moves its hash,
    // and a change to the hash function moves all of them; either way
    // anything already written refers to a recipe nothing can resolve.
    //
    // The failure message below says what to do once such a change has
    // been audited and accepted.
    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap()};
        RecipeRegistry reg{::fixy::to(pool), alloc_cap()};

        struct Golden {
            ::fixy::TextView name{};
            uint64_t expected = 0;
        };
        const ::fixy::FixedArray<Golden, 8> goldens{
            Golden{names::kF32Strict, 0xce0eb0cd5c376b79ULL},
            Golden{names::kF32Ordered, 0x493a001a4ad235a7ULL},
            Golden{names::kF16F32AccumTc, 0x8f46706bfc750adbULL},
            Golden{names::kF16F32AccumOrdered, 0xcc51530cf248c3e3ULL},
            Golden{names::kBf16F32AccumTc, 0x96517ac8a65db41fULL},
            Golden{names::kBf16F32AccumOrdered, 0xc674007dc8716618ULL},
            Golden{names::kFp8E4m3F32AccumMxOrd, 0x5ba4c6b1bdefc89dULL},
            Golden{names::kFp8E5m2F32AccumMxOrd, 0xb8e80f767e9cfb21ULL},
        };

        bool any_drift = false;
        for (auto g : goldens) {
            const uint64_t actual = reg.by_name(grant_pure(), g.name).expect("each golden names a starter")->hash.raw();
            if (actual != g.expected) {
                ::fixy::report(::fixy::Sink::Err, "recipe-hash golden DRIFT for {}: expected {}, got {}\n", g.name,
                               g.expected, actual);
                any_drift = true;
            }
        }
        if (any_drift) {
            ::fixy::report(::fixy::Sink::Err, "  update the pinned golden hashes\n"
                                              "  audit every persisted consumer of the drifted hashes\n"
                                              "  consider bumping the persisted-format version\n");
            CRUCIBLE_TEST_ASSERT(kTest, !any_drift && "recipe-hash golden mismatch");
        }
    }

    // The pool is the sole authority on recipe identity.  Interning a
    // starter's fields by hand has to reach the pointer the registry
    // already holds, rather than adding a second copy beside it.
    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap()};
        RecipeRegistry reg{::fixy::to(pool), alloc_cap()};

        for (const auto& spec : crucible::detail_recipe_registry::kStarterRecipes) {
            // Re-intern the starter spec's fields → must hit the canonical
            // pointer already stored by the registry.
            RecipeRegistry::RecipeRef const via_pool = pool.intern(alloc_cap(), spec.fields);
            RecipeRegistry::RecipeRef const via_reg =
                reg.by_name(grant_pure(), spec.name).expect("each starter is present");
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_object(via_pool, via_reg));
        }
        // An unchanged pool size is what proves every intern was a hit.
        CRUCIBLE_TEST_ASSERT(kTest, pool.size() == RecipeRegistry::STARTER_COUNT);
    }

    // Lookup by hash is how a persisted entry finds its recipe again, so
    // it has to reach the same pointer as lookup by name.
    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap()};
        RecipeRegistry reg{::fixy::to(pool), alloc_cap()};

        for (const auto& entry : entries_view(reg)) {
            RecipeRegistry::RecipeRef const via_hash =
                reg.by_hash(grant_pure(), entry.recipe->hash).expect("each hash resolves");
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_object(via_hash, entry.recipe));

            RecipeRegistry::RecipeRef const via_name =
                reg.by_name(grant_pure(), entry.name).expect("each name resolves");
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_object(via_hash, via_name));
        }

        // The two misses report different errors on purpose.  A name miss
        // is a caller's typo; a hash miss is a stored entry referring to a
        // recipe this build does not have, and the two want different
        // handling.
        const ::fixy::FixedArray<crucible::RecipeHash, 4> bogus_hashes{
            crucible::RecipeHash{0xDEADBEEFCAFEBABEULL},
            crucible::RecipeHash{0x0000000000000000ULL},
            crucible::RecipeHash{0x0000000000000001ULL},
            crucible::RecipeHash{0xFFFFFFFFFFFFFFFEULL},
        };
        for (auto h : bogus_hashes) {
            CRUCIBLE_TEST_ASSERT(kTest, reg.by_hash(grant_pure(), h).err().expect("a bogus hash misses")
                                            == RecipeError::HashNotFound);
        }

        // The sentinel value marks the end of a region, so a real recipe
        // resolving to it would make a region terminate early.
        CRUCIBLE_TEST_ASSERT(
            kTest, reg.by_hash(grant_pure(), crucible::RecipeHash::sentinel()).err().expect("the sentinel misses")
                       == RecipeError::HashNotFound);
    }

    // Identity is per pool and equality is by content.  Two registries
    // over separate pools therefore hand out different pointers for the
    // same recipe, and those recipes still hash alike.
    {
        BumpArena<RecipeArena> arena_a = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        BumpArena<RecipeArena> arena_b = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool_a{::fixy::to(arena_a), init_cap()};
        RecipePool pool_b{::fixy::to(arena_b), init_cap()};
        RecipeRegistry reg_a{::fixy::to(pool_a), alloc_cap()};
        RecipeRegistry reg_b{::fixy::to(pool_b), alloc_cap()};

        RecipeRegistry::RecipeRef const a =
            reg_a.by_name(grant_pure(), names::kF16F32AccumTc).expect("the starter is present");
        RecipeRegistry::RecipeRef const b =
            reg_b.by_name(grant_pure(), names::kF16F32AccumTc).expect("the starter is present");
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::same_object(a, b));
        CRUCIBLE_TEST_ASSERT(kTest, a->hash == b->hash);
        CRUCIBLE_TEST_ASSERT(kTest, a->out_dtype == b->out_dtype);
    }

    ::fixy::check::pass(kTest, "test_recipe_registry: all tests passed\n");
    return 0;
}

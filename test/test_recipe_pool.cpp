// Copyright (c) Grigory Evko
// Licensed under the Apache License, Version 2.0

#include <crucible/NumericalRecipe.h>
#include <crucible/RecipePool.h>
#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/Refined.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <cinttypes>
#include <cstdio>
#include <type_traits>
#include <unordered_set>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using crucible::NumericalRecipe;
using crucible::RecipeHash;
using crucible::RecipePool;
using crucible::ReductionAlgo;
using crucible::ReductionDeterminism;
using ::foundation::core::RoundingMode;
using crucible::ScalarType;
using crucible::ScalePolicy;
using crucible::SoftmaxRecurrence;
using fixy::BumpArena;
using crucible::RecipeArena;
using crucible::RecipeRef;

// The block size of each arena of the test.
constexpr ::fixy::Quantity<::fixy::unit::Byte, size_t> kArenaBlock{size_t{1} << 20};

// Other fields stay at their defaults.  These three vary enough to
// avoid hash collisions across the small matrices below.
[[nodiscard]] constexpr NumericalRecipe mk(ScalarType accum, ScalarType out, ReductionDeterminism det,
                                           ScalePolicy scale = ScalePolicy::NONE, uint8_t flags = 0) noexcept {
    NumericalRecipe r{};
    r.accum_dtype = accum;
    r.out_dtype = out;
    r.determinism = det;
    r.scale_policy = scale;
    r.flags = ::fixy::Bits<::crucible::RecipeFlags>::from_raw(flags);
    return r;
}

namespace eff = ::foundation::effects;

// A capability is minted through one of the context types rather than
// constructed directly.
auto g_test = eff::testing::test();
auto g_init = eff::testing::init();
inline eff::Alloc alloc_cap() noexcept { return g_test.alloc; }
inline eff::Init init_cap() noexcept { return g_init; }

}  // namespace

[[gnu::cold]] int main() {
    {
        // Interior pointers into the arena would dangle if the pool moved.
        static_assert(!std::is_copy_constructible_v<RecipePool>, "RecipePool must not be copy-constructible");
        static_assert(!std::is_copy_assignable_v<RecipePool>, "RecipePool must not be copy-assignable");
        static_assert(!std::is_move_constructible_v<RecipePool>, "RecipePool must not be move-constructible");
        static_assert(!std::is_move_assignable_v<RecipePool>, "RecipePool must not be move-assignable");
        static_assert(std::is_same_v<RecipePool::Capacity, ::fixy::PowerOfTwo<crucible::RecipeCapacityTag, uint32_t>>,
                      "RecipePool capacity must carry the power-of-two invariant");
        static_assert(std::is_same_v<RecipePool::Size, ::fixy::Monotonic<uint32_t>>,
                      "RecipePool size must carry the monotonic-growth invariant");
        static_assert(std::is_same_v<RecipePool::ArenaBorrow, ::fixy::Ref<BumpArena<RecipeArena>>>,
                      "RecipePool keeps an explicit borrow of its arena, whose class names the tag");
        static_assert(sizeof(RecipePool::Capacity) == sizeof(uint32_t),
                      "PowerOfTwo capacity wrapper must stay zero-cost");
        static_assert(sizeof(RecipePool::Size) == sizeof(uint32_t), "Monotonic size wrapper must stay zero-cost");
        static_assert(sizeof(RecipePool::ArenaBorrow) == sizeof(void*), "Ref<BumpArena> must stay pointer-sized");
        // The Ref that to() gives, with the fresh brand of its call.
        using MintedArenaBorrow = decltype(::fixy::to(std::declval<BumpArena<RecipeArena>&>()));
        static_assert(!std::is_same_v<MintedArenaBorrow, ::fixy::Ref<BumpArena<RecipeArena>, RecipeArena>>
                          && !std::is_same_v<MintedArenaBorrow, RecipePool::ArenaBorrow>,
                      "to() of an arena gives a fresh brand: the arena is no object of an arena of its tag");
        static_assert(std::is_constructible_v<RecipePool, MintedArenaBorrow, eff::Init>,
                      "RecipePool takes the Ref that to() gives");
        static_assert(!std::is_constructible_v<RecipePool, ::fixy::Ref<BumpArena<RecipeArena>>, eff::Init>,
                      "RecipePool refuses a borrow that names no brand of its arena");
        static_assert(eff::Subrow<RecipePool::init_required_row, eff::Row<eff::Effect::Init>>,
                      "RecipePool construction must admit Init callers");
        static_assert(!eff::Subrow<RecipePool::init_required_row, eff::Row<>>,
                      "pure callers cannot construct RecipePool");
        static_assert(!eff::Subrow<RecipePool::init_required_row, eff::Row<eff::Effect::Alloc>>,
                      "allocation authority alone is not the Init phase");
    }

    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap(), RecipePool::InitialCapacity<32>{}};
        CRUCIBLE_TEST_ASSERT(kTest, pool.size() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, pool.capacity() == 32);
    }

    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap(), RecipePool::InitialCapacity<32>{}};

        const NumericalRecipe fields = mk(ScalarType::Float, ScalarType::Half, ReductionDeterminism::BITEXACT_TC);

        const RecipeRef a = pool.intern(alloc_cap(), fields);
        const RecipeRef b = pool.intern(alloc_cap(), fields);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_object(a, b));
        CRUCIBLE_TEST_ASSERT(kTest, pool.size() == 1);

        CRUCIBLE_TEST_ASSERT(kTest, a->hash == crucible::compute_recipe_hash(fields).value());
        CRUCIBLE_TEST_ASSERT(kTest, a->accum_dtype == ScalarType::Float);
        CRUCIBLE_TEST_ASSERT(kTest, a->out_dtype == ScalarType::Half);
        CRUCIBLE_TEST_ASSERT(kTest, a->determinism == ReductionDeterminism::BITEXACT_TC);
    }

    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap(), RecipePool::InitialCapacity<32>{}};

        const RecipeRef r_f32_strict =
            pool.intern(alloc_cap(), mk(ScalarType::Float, ScalarType::Float, ReductionDeterminism::BITEXACT_STRICT));
        const RecipeRef r_f16_tc =
            pool.intern(alloc_cap(), mk(ScalarType::Float, ScalarType::Half, ReductionDeterminism::BITEXACT_TC));
        const RecipeRef r_bf16_ordered =
            pool.intern(alloc_cap(), mk(ScalarType::Float, ScalarType::BFloat16, ReductionDeterminism::ORDERED));

        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::same_object(r_f32_strict, r_f16_tc));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::same_object(r_f32_strict, r_bf16_ordered));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::same_object(r_f16_tc, r_bf16_ordered));
        CRUCIBLE_TEST_ASSERT(kTest, pool.size() == 3);
    }

    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap(), RecipePool::InitialCapacity<32>{}};

        NumericalRecipe poisoned = mk(ScalarType::Float, ScalarType::Half, ReductionDeterminism::ORDERED);
        poisoned.hash = RecipeHash{0xDEADBEEFCAFEBABEULL};

        const RecipeRef r = pool.intern(alloc_cap(), poisoned);
        // Stored hash is compute_recipe_hash of the semantic fields,
        // NOT the poisoned value supplied by the caller.
        CRUCIBLE_TEST_ASSERT(kTest, r->hash == crucible::compute_recipe_hash(poisoned).value());
        CRUCIBLE_TEST_ASSERT(kTest, r->hash != RecipeHash{0xDEADBEEFCAFEBABEULL});
    }

    // The probe comparison looks at the semantic fields only.  A refactor
    // that folded the stored hash into it would break this.
    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap(), RecipePool::InitialCapacity<32>{}};

        NumericalRecipe fresh = mk(ScalarType::Float, ScalarType::Float, ReductionDeterminism::BITEXACT_STRICT);
        const RecipeRef a = pool.intern(alloc_cap(), fresh);

        NumericalRecipe poisoned = fresh;
        poisoned.hash = RecipeHash{0xFFFFFFFFFFFFFFFFULL};
        const RecipeRef b = pool.intern(alloc_cap(), poisoned);

        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_object(a, b));
        CRUCIBLE_TEST_ASSERT(kTest, pool.size() == 1);
    }

    // Arena-owned recipes never move, so a Ref captured before a grow
    // stays valid after it.  Capacity 8 at 50% load grows after 4 entries,
    // so 10 insertions force two grows, to 16 and then 32.
    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap(), RecipePool::InitialCapacity<8>{}};
        CRUCIBLE_TEST_ASSERT(kTest, pool.capacity() == 8);

        constexpr unsigned N = 10;
        const NumericalRecipe keys[N] = {
            mk(ScalarType::Float, ScalarType::Float, ReductionDeterminism::BITEXACT_STRICT),
            mk(ScalarType::Float, ScalarType::Half, ReductionDeterminism::BITEXACT_TC),
            mk(ScalarType::Float, ScalarType::BFloat16, ReductionDeterminism::BITEXACT_TC),
            mk(ScalarType::Float, ScalarType::Half, ReductionDeterminism::ORDERED),
            mk(ScalarType::Float, ScalarType::BFloat16, ReductionDeterminism::ORDERED),
            mk(ScalarType::Float, ScalarType::Float8_e4m3fn, ReductionDeterminism::ORDERED, ScalePolicy::PER_BLOCK_MX),
            mk(ScalarType::Float, ScalarType::Float8_e5m2, ReductionDeterminism::ORDERED, ScalePolicy::PER_BLOCK_MX),
            mk(ScalarType::Float, ScalarType::Half, ReductionDeterminism::UNORDERED),
            mk(ScalarType::Float, ScalarType::BFloat16, ReductionDeterminism::UNORDERED),
            mk(ScalarType::Float, ScalarType::Float, ReductionDeterminism::ORDERED),
        };

        ::fixy::FixedList<RecipeRef, N> interned{};

        for (const NumericalRecipe& key : keys) {
            static_cast<void>(
                interned.append(pool.intern(alloc_cap(), key)).expect("the list holds one Ref for each key"));
        }

        CRUCIBLE_TEST_ASSERT(kTest, pool.capacity() >= 32);
        CRUCIBLE_TEST_ASSERT(kTest, pool.size() == N);

        for (unsigned i = 0; i < N; ++i) {
            for (unsigned j = i + 1; j < N; ++j) {
                CRUCIBLE_TEST_ASSERT(kTest, !::fixy::same_object(*interned.get(i).expect("each key has a Ref"),
                                                                 *interned.get(j).expect("each key has a Ref")));
            }
        }

        unsigned position = 0;
        for (const NumericalRecipe& key : keys) {
            const RecipeRef re = pool.intern(alloc_cap(), key);
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_object(re, *interned.get(position).expect("each key has a Ref")));
            ++position;
        }
        CRUCIBLE_TEST_ASSERT(kTest, pool.size() == N);  // no new entries on hits
    }

    // The 5 × 5 × 4 × 4 grid of dtype, dtype, determinism and scale gives
    // 400 distinct recipes.
    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap(), RecipePool::InitialCapacity<32>{}};

        const ScalarType dtypes[] = {
            ScalarType::Float,         ScalarType::Half,        ScalarType::BFloat16,
            ScalarType::Float8_e4m3fn, ScalarType::Float8_e5m2,
        };
        const ReductionDeterminism dets[] = {
            ReductionDeterminism::UNORDERED,
            ReductionDeterminism::ORDERED,
            ReductionDeterminism::BITEXACT_TC,
            ReductionDeterminism::BITEXACT_STRICT,
        };
        const ScalePolicy scales[] = {
            ScalePolicy::NONE,
            ScalePolicy::PER_TENSOR_POST,
            ScalePolicy::PER_BLOCK_MX,
            ScalePolicy::PER_BLOCK_NVFP4,
        };

        std::unordered_set<uint64_t> seen_hashes;

        for (auto accum : dtypes) {
            for (auto out : dtypes) {
                for (auto det : dets) {
                    for (auto sp : scales) {
                        const NumericalRecipe fields = mk(accum, out, det, sp);
                        const RecipeRef p = pool.intern(alloc_cap(), fields);
                        // A recipe that holds other fields is a recipe of a
                        // different key, so the pool aliased two keys.
                        const bool holds_the_fields = p->accum_dtype == accum && p->out_dtype == out
                                                   && p->determinism == det && p->scale_policy == sp;
                        CRUCIBLE_TEST_ASSERT(kTest, holds_the_fields && "pool aliased two distinct recipes");
                        const auto [it_h, inserted_h] = seen_hashes.insert(p->hash.raw());
                        CRUCIBLE_TEST_ASSERT(kTest, inserted_h && "two distinct recipes share a hash");
                    }
                }
            }
        }

        CRUCIBLE_TEST_ASSERT(kTest, pool.size() == 400);
        CRUCIBLE_TEST_ASSERT(kTest, seen_hashes.size() == 400);
        CRUCIBLE_TEST_ASSERT(kTest, pool.capacity() >= 1024);  // 400 @ 50% load requires capacity >= 800 → next pow2
    }

    // The identity of a recipe is a per-pool invariant, not a global one:
    // each pool owns its own arena storage.
    {
        BumpArena<RecipeArena> arena_a = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        BumpArena<RecipeArena> arena_b = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool_a{::fixy::to(arena_a), init_cap(), RecipePool::InitialCapacity<32>{}};
        RecipePool pool_b{::fixy::to(arena_b), init_cap(), RecipePool::InitialCapacity<32>{}};

        const NumericalRecipe fields = mk(ScalarType::Float, ScalarType::Float, ReductionDeterminism::BITEXACT_STRICT);

        const RecipeRef a = pool_a.intern(alloc_cap(), fields);
        const RecipeRef b = pool_b.intern(alloc_cap(), fields);

        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::same_object(a, b));
        CRUCIBLE_TEST_ASSERT(kTest, a->hash == b->hash);
        CRUCIBLE_TEST_ASSERT(kTest, a->accum_dtype == b->accum_dtype);
    }

    {
        BumpArena<RecipeArena> arena = ::fixy::mint_bump_arena<RecipeArena>(kArenaBlock);
        RecipePool pool{::fixy::to(arena), init_cap(), RecipePool::InitialCapacity<32>{}};
        const auto r =
            pool.intern(alloc_cap(), mk(ScalarType::Float, ScalarType::Float, ReductionDeterminism::ORDERED));
        static_assert(std::is_same_v<decltype(r), const RecipeRef>,
                      "RecipePool::intern gives a Ref, which is never null");
        CRUCIBLE_TEST_ASSERT(kTest, r->determinism == ReductionDeterminism::ORDERED);
    }

    ::fixy::check::pass(kTest, "test_recipe_pool: all tests passed\n");
    return 0;
}

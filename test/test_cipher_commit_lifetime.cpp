// Each Cipher commit entry point demands a minimum lifetime scope on the
// region it persists.  That is what stops per-request state from being
// written into a tier that outlives the request.
//
// Scopes order from narrowest to widest:
//
//   PER_REQUEST ⊑ PER_PROGRAM ⊑ PER_FLEET
//
// A band satisfies a requirement when its own scope is at least as wide
// as the requirement.  A PER_FLEET region can commit through any of the
// three entry points.  A PER_REQUEST region can commit only through the
// per-request one.  Reading that subsumption backwards
// is the defect this file exists to catch, so the accepted and the
// rejected directions are both pinned.

#include "cipher_root.h"
#include "cipher_stored.h"

#include <crucible/Cipher.h>
#include <crucible/MerkleDag.h>
#include <fixy/Bands.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PathText.h>

#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using Bytes = ::fixy::Quantity<::fixy::unit::Byte, size_t>;

// The block size of each arena of the test.
constexpr Bytes kArenaBlock{size_t{1} << 20};

}  // namespace

using crucible::DagArena;

// Opening the store and its open view need a context whose row admits IO
// and Block.
[[nodiscard]] inline ::fixy::TestRunnerCtx store_ctx() {
    return ::fixy::TestRunnerCtx{::foundation::effects::testing::test()};
}

using crucible::Cipher;
using crucible::ContentHash;
using crucible::StoreResult;
using crucible::test::hash_of_stored;
using crucible::RegionNode;
using ::fixy::CipherTierTag_v;
using ::fixy::Lifetime_v;
using ::fixy::OpaqueLifetime;
using ::fixy::cipher_tier::Cold;
using ::fixy::cipher_tier::Hot;
using ::fixy::cipher_tier::Warm;

static auto g_test = ::foundation::effects::testing::test();

// The region that a lifetime band holds.  A Ref is never null.
using RegionRef = crucible::DagRef<const RegionNode>;

// The root of the store of one test: a new temporary directory of the base,
// and the path of the store of the test in it.  The open of the store makes
// the directory of the store, and the end of the temporary directory removes
// it with each entry below it.
struct StoreRoot {
    ::fixy::fs::TemporaryDirectory directory{};
    ::foundation::os::PathText<Cipher::MAX_ROOT_PATH_BYTES> path{};
};

// The text of the root copies the characters of the path of the store.
[[nodiscard]] static Cipher open_cipher(StoreRoot const& dir) {
    ::foundation::core::GrowText root = ::foundation::core::mint_grow_text(Cipher::MAX_ROOT_PATH_BYTES);
    for (const char character : dir.path.c_text().view()) {
        root.append(g_test.alloc, character).expect("the text holds each character of the directory");
    }
    ::foundation::core::HeapText const root_path = ::foundation::core::freeze(std::move(root));
    return crucible::test::open_cipher_at(store_ctx(), g_test.alloc, root_path.view())
        .expect("the test opens its store");
}

// The band's door is the one site that asserts a lifetime.  A scope above
// PER_REQUEST is evidence for the commit doors, so its mint takes the key.
template <Lifetime_v Scope>
[[nodiscard]] static OpaqueLifetime<Scope, RegionRef> pinned(RegionRef region) {
    if constexpr (Scope == Lifetime_v::PER_REQUEST) {
        return ::fixy::mint_band<OpaqueLifetime<Scope, RegionRef>>(region);
    } else {
        return ::fixy::mint_band<OpaqueLifetime<Scope, RegionRef>>(::fixy::mint_opaque_lifetime_key(kTest), region);
    }
}

// The root of the store tag of one test.  The temporary directory has a new
// name, so a rerun on a machine that still holds the files of a previous run
// starts clean.
static StoreRoot tmp_root_for(::fixy::TextView tag) {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(store_ctx(), ::fixy::fs::RootPlan{});
    StoreRoot root{
        .directory = std::move(::fixy::fs::mint_temporary_directory(store_ctx(), roots.ref())
                                   .expect("the test makes a temporary directory"))
                         .consume(),
    };
    root.path.append(root.directory.path().view()).expect("the temporary directory fits the path of the store");
    root.path.append('/').expect("the path of the store holds its slash");
    root.path.append(::fixy::TextView{"crucible_commit_lifetime_"}).expect("the prefix fits the path of the store");
    root.path.append(tag).expect("the tag fits the path of the store");
    return root;
}

// Distinct hash_seed values give distinct schema hashes, and therefore
// distinct content hashes, so each test writes its own object file
// instead of colliding with a sibling's.
static crucible::DagRef<RegionNode> mint_region(::fixy::BumpArena<DagArena>& arena, uint64_t hash_seed) {
    return ::foundation::core::with_arena_frame(arena, [hash_seed](auto& frame) noexcept {
        auto ops_run = crucible::make_op_run(g_test.alloc, frame, 1);
        // A plain View of an arena run: the View carries no brand of its arena.
        const ::fixy::View<crucible::TraceEntry> ops = ops_run.view();
        crucible::TraceEntry& op = *ops.get(0).expect("the region holds one op");
        op.schema_hash = crucible::SchemaHash{hash_seed * 0x9E3779B97F4A7C15ULL};
        return crucible::make_region(g_test.alloc, frame, ops_run).weaken();
    });
}

static void test_commit_per_fleet_type_identity() {
    auto tmp = tmp_root_for("t01");
    Cipher c = open_cipher(tmp);
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 1);

    auto wrapped = pinned<Lifetime_v::PER_FLEET>(region);

    using Got = decltype(c.commit_per_fleet(c.mint_open_view(store_ctx()), std::declval<decltype(wrapped)&&>()));
    using Want = Cold<StoreResult>;
    static_assert(std::is_same_v<Got, Want>, "commit_per_fleet must return CipherTier<Cold, StoreResult>");
    static_assert(::fixy::band_tier_v<Got> == CipherTierTag_v::Cold);

    auto result = c.commit_per_fleet(c.mint_open_view(store_ctx()), pinned<Lifetime_v::PER_FLEET>(region));
    (void)std::move(result).consume();
}

static void test_commit_per_program_type_identity() {
    auto tmp = tmp_root_for("t02");
    Cipher c = open_cipher(tmp);
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 2);

    auto wrapped = pinned<Lifetime_v::PER_PROGRAM>(region);

    using Got =
        decltype(c.commit_per_program(store_ctx(), c.mint_open_view(store_ctx()), std::declval<decltype(wrapped)&&>()));
    using Want = Warm<StoreResult>;
    static_assert(std::is_same_v<Got, Want>, "commit_per_program must return CipherTier<Warm, StoreResult>");
    static_assert(::fixy::band_tier_v<Got> == CipherTierTag_v::Warm);

    auto result =
        c.commit_per_program(store_ctx(), c.mint_open_view(store_ctx()), pinned<Lifetime_v::PER_PROGRAM>(region));
    ContentHash hash = hash_of_stored(std::move(result).consume());
    // Warm is the tier with a real store behind it, so a hash comes back.
    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(hash));
}

static void test_commit_per_request_type_identity() {
    auto tmp = tmp_root_for("t03");
    Cipher c = open_cipher(tmp);
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 3);

    auto wrapped = pinned<Lifetime_v::PER_REQUEST>(region);

    using Got = decltype(c.commit_per_request(c.mint_open_view(store_ctx()), std::declval<decltype(wrapped)&&>()));
    using Want = Hot<StoreResult>;
    static_assert(std::is_same_v<Got, Want>, "commit_per_request must return CipherTier<Hot, StoreResult>");
    static_assert(::fixy::band_tier_v<Got> == CipherTierTag_v::Hot);
}

static void test_fleet_satisfies_request() {
    auto tmp = tmp_root_for("t04");
    Cipher c = open_cipher(tmp);
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 4);

    auto fleet_wrapped = pinned<Lifetime_v::PER_FLEET>(region);

    auto result = c.commit_per_request(c.mint_open_view(store_ctx()), std::move(fleet_wrapped));
    using Got = decltype(result);
    static_assert(std::is_same_v<Got, Hot<StoreResult>>,
                  "commit_per_request always returns Hot, regardless of input scope");
    (void)std::move(result).consume();
}

static void test_fleet_satisfies_program() {
    auto tmp = tmp_root_for("t05");
    Cipher c = open_cipher(tmp);
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 5);

    auto fleet_wrapped = pinned<Lifetime_v::PER_FLEET>(region);

    auto result = c.commit_per_program(store_ctx(), c.mint_open_view(store_ctx()), std::move(fleet_wrapped));
    static_assert(std::is_same_v<decltype(result), Warm<StoreResult>>);
    ContentHash hash = hash_of_stored(std::move(result).consume());
    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(hash));
}

static void test_program_satisfies_request() {
    auto tmp = tmp_root_for("t06");
    Cipher c = open_cipher(tmp);
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 6);

    auto program_wrapped = pinned<Lifetime_v::PER_PROGRAM>(region);

    auto result = c.commit_per_request(c.mint_open_view(store_ctx()), std::move(program_wrapped));
    static_assert(std::is_same_v<decltype(result), Hot<StoreResult>>);
    (void)std::move(result).consume();
}

static void test_program_self_match() {
    auto tmp = tmp_root_for("t07");
    Cipher c = open_cipher(tmp);
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 7);

    auto wrapped = pinned<Lifetime_v::PER_PROGRAM>(region);
    auto result = c.commit_per_program(store_ctx(), c.mint_open_view(store_ctx()), std::move(wrapped));
    static_assert(std::is_same_v<decltype(result), Warm<StoreResult>>);
    ContentHash hash = hash_of_stored(std::move(result).consume());
    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(hash));
}

static void test_single_open_view_type_identity() {
    auto tmp = tmp_root_for("t08");
    Cipher c = open_cipher(tmp);
    auto view = c.mint_open_view(store_ctx());
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 8);

    auto w_fleet = pinned<Lifetime_v::PER_FLEET>(region);
    auto w_program = pinned<Lifetime_v::PER_PROGRAM>(region);
    auto w_request = pinned<Lifetime_v::PER_REQUEST>(region);

    static_assert(
        std::is_same_v<decltype(c.commit_per_fleet(view, std::declval<decltype(w_fleet)&&>())), Cold<StoreResult>>);
    static_assert(
        std::is_same_v<decltype(c.commit_per_program(store_ctx(), view, std::declval<decltype(w_program)&&>())),
                       Warm<StoreResult>>);
    static_assert(
        std::is_same_v<decltype(c.commit_per_request(view, std::declval<decltype(w_request)&&>())), Hot<StoreResult>>);
}

static void test_round_trip_via_program_commit() {
    auto tmp = tmp_root_for("t09");
    Cipher c = open_cipher(tmp);
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 9);
    ContentHash original_hash = region->content_hash;
    auto view = c.mint_open_view(store_ctx());

    auto wrapped = pinned<Lifetime_v::PER_PROGRAM>(region);
    auto result = c.commit_per_program(store_ctx(), view, std::move(wrapped));
    ContentHash written = hash_of_stored(std::move(result).consume());
    CRUCIBLE_TEST_ASSERT(kTest, written == original_hash);

    ::fixy::BumpArena<DagArena> loader_arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> loaded =
        c.load_content_addressed(store_ctx(), view, g_test.alloc, written, loader_arena)
            .expect("the store loads the region it wrote")
            .get();
    CRUCIBLE_TEST_ASSERT(kTest, loaded->content_hash == original_hash);
}

// A band holds a Ref of its region, so no commit gets a null region.  A
// band over a raw pointer is refused at each of the three entry points,
// also at the scope that the band satisfies.
static void test_raw_pointer_band_rejected() {
    static_assert(!crucible::cipher::LifetimePinnedRegion<OpaqueLifetime<Lifetime_v::PER_FLEET, const RegionNode*>,
                                                          Lifetime_v::PER_REQUEST>);
    static_assert(!crucible::cipher::LifetimePinnedRegion<OpaqueLifetime<Lifetime_v::PER_FLEET, const RegionNode*>,
                                                          Lifetime_v::PER_PROGRAM>);
    static_assert(!crucible::cipher::LifetimePinnedRegion<OpaqueLifetime<Lifetime_v::PER_FLEET, const RegionNode*>,
                                                          Lifetime_v::PER_FLEET>);
    static_assert(
        crucible::cipher::LifetimePinnedRegion<OpaqueLifetime<Lifetime_v::PER_FLEET, RegionRef>, Lifetime_v::PER_FLEET>,
        "the same band over a Ref of the region passes the gate");
}

static void test_per_request_cannot_satisfy_per_fleet() {
    using PR = OpaqueLifetime<Lifetime_v::PER_REQUEST, int>;
    using PP = OpaqueLifetime<Lifetime_v::PER_PROGRAM, int>;
    using PF = OpaqueLifetime<Lifetime_v::PER_FLEET, int>;

    static_assert(::fixy::satisfies_v<PR, Lifetime_v::PER_REQUEST>);
    static_assert(!::fixy::satisfies_v<PR, Lifetime_v::PER_PROGRAM>);
    static_assert(!::fixy::satisfies_v<PR, Lifetime_v::PER_FLEET>);

    static_assert(::fixy::satisfies_v<PP, Lifetime_v::PER_REQUEST>);
    static_assert(::fixy::satisfies_v<PP, Lifetime_v::PER_PROGRAM>);
    static_assert(!::fixy::satisfies_v<PP, Lifetime_v::PER_FLEET>);

    static_assert(::fixy::satisfies_v<PF, Lifetime_v::PER_REQUEST>);
    static_assert(::fixy::satisfies_v<PF, Lifetime_v::PER_PROGRAM>);
    static_assert(::fixy::satisfies_v<PF, Lifetime_v::PER_FLEET>);
}

static void test_per_request_cannot_satisfy_per_program() {
    using PR = OpaqueLifetime<Lifetime_v::PER_REQUEST, RegionRef>;
    static_assert(!crucible::cipher::LifetimePinnedRegion<PR, Lifetime_v::PER_PROGRAM>,
                  "PER_REQUEST data cannot promise program-long persistence, so it "
                  "must not pass the per-program commit fence");
}

// A type that is not a lifetime band is refused at the band check
// rather than at the scope comparison.
static void test_non_opaque_lifetime_rejected() {
    static_assert(!::fixy::is_band_of_v<::fixy::DurabilityLattice, int>);
    static_assert(!::fixy::is_band_of_v<::fixy::DurabilityLattice, ContentHash>);
    static_assert(!::fixy::is_band_of_v<::fixy::DurabilityLattice, Cold<StoreResult>>);
    static_assert(::fixy::is_band_of_v<::fixy::DurabilityLattice, OpaqueLifetime<Lifetime_v::PER_FLEET, ContentHash>>);
    static_assert(!crucible::cipher::LifetimePinnedRegion<RegionRef, Lifetime_v::PER_REQUEST>);
    static_assert(!crucible::cipher::LifetimePinnedRegion<Cold<RegionRef>, Lifetime_v::PER_REQUEST>);
    static_assert(
        !crucible::cipher::LifetimePinnedRegion<OpaqueLifetime<Lifetime_v::PER_FLEET, int>, Lifetime_v::PER_REQUEST>,
        "a band over a value that is no region pointer is refused too");
}

static void test_layout_invariant() {
    static_assert(sizeof(OpaqueLifetime<Lifetime_v::PER_FLEET, RegionRef>) == sizeof(RegionRef));
    static_assert(sizeof(OpaqueLifetime<Lifetime_v::PER_PROGRAM, ContentHash>) == sizeof(ContentHash));
    static_assert(sizeof(OpaqueLifetime<Lifetime_v::PER_REQUEST, int>) == sizeof(int));
}

// Relaxing a band step by step down the lattice keeps it usable at the
// commit boundary.  The band has to survive narrowing without losing the
// property that makes it acceptable to the fence.
static void test_relax_down_then_commit_per_request() {
    auto tmp = tmp_root_for("t16");
    Cipher c = open_cipher(tmp);
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 16);

    auto fleet = pinned<Lifetime_v::PER_FLEET>(region);
    auto program = ::fixy::relax<Lifetime_v::PER_PROGRAM>(std::move(fleet));
    auto request = ::fixy::relax<Lifetime_v::PER_REQUEST>(std::move(program));

    static_assert(std::is_same_v<decltype(request), OpaqueLifetime<Lifetime_v::PER_REQUEST, RegionRef>>);

    auto result = c.commit_per_request(c.mint_open_view(store_ctx()), std::move(request));
    static_assert(std::is_same_v<decltype(result), Hot<StoreResult>>);
    (void)std::move(result).consume();
}

// The scope is read off the type, whether the site names the band or a
// reference to it.  Drift between the readings shows up as wrong
// diagnostics and wrong hash folds rather than as a build failure, so the
// readings are pinned equal.
static void test_reflective_trait_agreement() {
    using PR = OpaqueLifetime<Lifetime_v::PER_REQUEST, RegionRef>;
    using PP = OpaqueLifetime<Lifetime_v::PER_PROGRAM, RegionRef>;
    using PF = OpaqueLifetime<Lifetime_v::PER_FLEET, RegionRef>;

    static_assert(::fixy::band_tier_v<PR> == Lifetime_v::PER_REQUEST);
    static_assert(::fixy::band_tier_v<PP> == Lifetime_v::PER_PROGRAM);
    static_assert(::fixy::band_tier_v<PF> == Lifetime_v::PER_FLEET);

    // Band detection strips cv and reference qualifiers.
    static_assert(::fixy::band_tier_v<PR&> == Lifetime_v::PER_REQUEST);
    static_assert(::fixy::band_tier_v<PR const&> == Lifetime_v::PER_REQUEST);
    static_assert(::fixy::band_tier_v<PR&&> == Lifetime_v::PER_REQUEST);
}

// Persistence is content-addressed, so committing the same region twice
// has to produce the same hash and one file.  The lifetime overlay must
// contribute no salt of its own, or the persistence boundary stops being
// deterministic.
static void test_idempotent_commit_per_program() {
    auto tmp = tmp_root_for("t18");
    Cipher c = open_cipher(tmp);
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 18);

    auto first =
        c.commit_per_program(store_ctx(), c.mint_open_view(store_ctx()), pinned<Lifetime_v::PER_PROGRAM>(region));
    ContentHash first_hash = hash_of_stored(std::move(first).consume());

    auto second =
        c.commit_per_program(store_ctx(), c.mint_open_view(store_ctx()), pinned<Lifetime_v::PER_PROGRAM>(region));
    ContentHash second_hash = hash_of_stored(std::move(second).consume());

    CRUCIBLE_TEST_ASSERT(kTest, first_hash == second_hash);
    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(first_hash));
}

// A commit consumes the band by value, so the band moves into the call.
// A positive test cannot witness a refused copy, so it witnesses the
// trait shape the by-value parameter depends on instead.
static void test_move_only_witness() {
    using PF = OpaqueLifetime<Lifetime_v::PER_FLEET, RegionRef>;

    static_assert(std::is_move_constructible_v<PF>);

    // Trivial, because the substrate is an empty-collapsed wrap over a
    // Ref, which holds one pointer.  A non-trivial move here would mean
    // the band had stopped being zero-cost.
    static_assert(std::is_trivially_move_constructible_v<PF>);
}

// Dropping one of the three overloads would push callers around the
// lifetime fence entirely, which re-opens the leak class the fence
// exists to close.
static void test_api_completeness_matrix() {
    auto tmp = tmp_root_for("t20");
    Cipher c = open_cipher(tmp);
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 20);

    using PR = OpaqueLifetime<Lifetime_v::PER_REQUEST, RegionRef>;
    using PP = OpaqueLifetime<Lifetime_v::PER_PROGRAM, RegionRef>;
    using PF = OpaqueLifetime<Lifetime_v::PER_FLEET, RegionRef>;
    auto view = c.mint_open_view(store_ctx());

    static_assert(std::is_same_v<decltype(c.commit_per_request(view, std::declval<PR&&>())), Hot<StoreResult>>);
    static_assert(
        std::is_same_v<decltype(c.commit_per_program(store_ctx(), view, std::declval<PP&&>())), Warm<StoreResult>>);
    static_assert(std::is_same_v<decltype(c.commit_per_fleet(view, std::declval<PF&&>())), Cold<StoreResult>>);

    auto a = c.commit_per_request(view, pinned<Lifetime_v::PER_REQUEST>(region));
    auto b = c.commit_per_program(store_ctx(), view, pinned<Lifetime_v::PER_PROGRAM>(region));
    auto d = c.commit_per_fleet(view, pinned<Lifetime_v::PER_FLEET>(region));
    (void)std::move(a).consume();
    (void)std::move(b).consume();
    (void)std::move(d).consume();
}

static void test_content_hash_equality_across_overlay() {
    auto tmp = tmp_root_for("t15");
    Cipher c = open_cipher(tmp);
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kArenaBlock);
    const crucible::DagRef<RegionNode> region = mint_region(arena, 0xCAFEBABEULL);
    auto view = c.mint_open_view(store_ctx());
    ContentHash bare_hash = hash_of_stored(c.store(store_ctx(), view, Cipher::content_addressed(region)));

    // A second Cipher in a different directory, to show the hash does
    // not depend on the store it was written to.  The lifetime axis
    // lives only in the type, so the bytes are identical either way.
    auto tmp2 = tmp_root_for("t15b");
    Cipher c2 = open_cipher(tmp2);

    auto wrapped = pinned<Lifetime_v::PER_PROGRAM>(region);
    auto result = c2.commit_per_program(store_ctx(), c2.mint_open_view(store_ctx()), std::move(wrapped));
    ContentHash via_overlay = hash_of_stored(std::move(result).consume());

    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(bare_hash) && bare_hash == via_overlay);
}

int main() {
    test_commit_per_fleet_type_identity();
    test_commit_per_program_type_identity();
    test_commit_per_request_type_identity();
    test_fleet_satisfies_request();
    test_fleet_satisfies_program();
    test_program_satisfies_request();
    test_program_self_match();
    test_single_open_view_type_identity();
    test_round_trip_via_program_commit();
    test_raw_pointer_band_rejected();
    test_per_request_cannot_satisfy_per_fleet();
    test_per_request_cannot_satisfy_per_program();
    test_non_opaque_lifetime_rejected();
    test_layout_invariant();
    test_content_hash_equality_across_overlay();

    test_relax_down_then_commit_per_request();
    test_reflective_trait_agreement();
    test_idempotent_commit_per_program();
    test_move_only_witness();
    test_api_completeness_matrix();

    ::fixy::check::pass(kTest, "ok\n");
    return 0;
}

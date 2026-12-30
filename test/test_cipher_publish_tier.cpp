// Each publication entry point returns a value carrying its tier in the
// type, so a consumer that requires a particular tier rejects the wrong
// one at compile time.  The tiers order Hot above Warm above Cold, and a
// value may weaken its claim but never strengthen it.
//
// Only the warm path writes anything.  The hot and cold paths give
// tier_not_built in the band of their tier, which is enough to pin the type
// surface and the fence behaviour, and the assertions below say so
// wherever the result is read.

#include "cipher_root.h"
#include "cipher_stored.h"

#include <crucible/Cipher.h>
#include <crucible/MerkleDag.h>
#include <fixy/Bands.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Fixture.h>
#include <foundation/effects/Effect.h>

#include <cstdlib>
#include <filesystem>
#include <type_traits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using Bytes = ::fixy::Quantity<::fixy::unit::Byte, size_t>;

}  // namespace

using crucible::DagArena;

// Opening the store and its open view need a context whose row admits IO
// and Block.
[[nodiscard]] inline ::fixy::TestRunnerCtx store_ctx() {
    return ::fixy::TestRunnerCtx{::foundation::effects::testing::test()};
}

using crucible::Cipher;

// The text of the root copies the characters of the directory.
[[nodiscard]] static Cipher open_cipher(const char* dir) {
    ::foundation::core::GrowText root = ::foundation::core::mint_grow_text(Cipher::MAX_ROOT_PATH_BYTES);
    for (std::size_t index = 0; dir[index] != '\0'; ++index) {
        root.append(store_ctx().cap().alloc, dir[index]).expect("the text holds each character of the directory");
    }
    ::foundation::core::HeapText const root_path = ::foundation::core::freeze(std::move(root));
    return crucible::test::open_cipher_at(store_ctx(), store_ctx().cap().alloc, root_path.view())
        .expect("the test opens its store");
}

using crucible::ContentHash;
using crucible::StoreError;
using crucible::StoreResult;
using crucible::test::hash_of_stored;
using crucible::test::is_store_error;
using crucible::RegionNode;
using crucible::TraceEntry;
using crucible::SchemaHash;
using crucible::StorageSource;
using crucible::SlotId;
using crucible::TensorMeta;
using crucible::ScalarType;
using ::fixy::CipherTier;
using ::fixy::CipherTierTag_v;

static auto g_test = ::foundation::effects::testing::test();

// The tier of a band, read from its type.
template <typename W>
inline constexpr CipherTierTag_v tier_v = ::fixy::band_tier_v<W>;

// The seed varies the schema hash, so every test gets a region with its
// own content hash and writes its own file.  The ops, their arrays and the
// region are in dag_arena, and one frame on it builds them.
static crucible::DagRef<RegionNode> make_test_region(::fixy::BumpArena<DagArena>& dag_arena, uint32_t seed) {
    return ::foundation::core::with_arena_frame(dag_arena, [seed](auto& frame) noexcept {
        constexpr uint32_t NUM_OPS = 1;
        auto ops_run = crucible::make_op_run(g_test.alloc, frame, NUM_OPS);
        // A plain View of an arena run: the View carries no brand of its arena.
        const ::fixy::View<TraceEntry> ops = ops_run.view();
        TraceEntry& op = *ops.get(0).expect("the region holds one op");
        op.schema_hash = SchemaHash{0xCAFEBABE00000000ULL + seed};
        TensorMeta meta{};
        meta.set_shape(::crucible::vector_tensor_shape(::crucible::tensor_dim(16)));
        meta.dtype = ScalarType::Float;
        const auto holder = crucible::hold_op(ops_run, 0);
        TraceEntry::set_inputs(frame, holder, ::fixy::check::run_of(kTest, g_test.alloc, frame, meta),
                               ::fixy::check::run_of(kTest, g_test.alloc, frame, StorageSource{}),
                               ::fixy::check::run_of(kTest, g_test.alloc, frame, SlotId{}));
        TraceEntry::set_outputs(frame, holder, ::fixy::check::run_of(kTest, g_test.alloc, frame, meta),
                                ::fixy::check::run_of(kTest, g_test.alloc, frame, StorageSource{}),
                                ::fixy::check::run_of(kTest, g_test.alloc, frame, SlotId{seed}));
        return crucible::make_region(g_test.alloc, frame, ops_run).weaken();
    });
}

static void test_publish_warm_bit_equality(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 1);
    auto cipher = open_cipher(dir);
    auto view = cipher.mint_open_view(store_ctx());
    auto payload = Cipher::content_addressed(region);

    // The second write of the same region takes the already-exists
    // path, so publishing after storing must still report the hash the
    // raw store produced.
    ContentHash raw = hash_of_stored(cipher.store(store_ctx(), view, payload));
    auto warm = cipher.publish_warm(store_ctx(), view, payload);
    ContentHash via_wrapper = hash_of_stored(std::move(warm).consume());
    CRUCIBLE_TEST_ASSERT(kTest, raw == via_wrapper);
    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(raw));
}

static void test_publish_warm_type_identity(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 2);
    auto cipher = open_cipher(dir);
    auto view = cipher.mint_open_view(store_ctx());
    auto payload = Cipher::content_addressed(region);

    using Got = decltype(cipher.publish_warm(store_ctx(), view, payload));
    using Want = CipherTier<CipherTierTag_v::Warm, StoreResult>;
    static_assert(std::is_same_v<Got, Want>, "publish_warm must return CipherTier<Warm, StoreResult>");
    static_assert(tier_v<Got> == CipherTierTag_v::Warm);

    auto p = cipher.publish_warm(store_ctx(), view, payload);
    (void)std::move(p).consume();
}

static void test_publish_hot_type_identity(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 3);
    auto cipher = open_cipher(dir);
    auto view = cipher.mint_open_view(store_ctx());
    auto payload = Cipher::content_addressed(region);

    using Got = decltype(cipher.publish_hot(view, payload));
    using Want = CipherTier<CipherTierTag_v::Hot, StoreResult>;
    static_assert(std::is_same_v<Got, Want>, "publish_hot must return CipherTier<Hot, StoreResult>");
    static_assert(tier_v<Got> == CipherTierTag_v::Hot);

    // The store has no hot tier, and the result says so.
    auto p = cipher.publish_hot(view, payload);
    CRUCIBLE_TEST_ASSERT(kTest, is_store_error(std::move(p).consume(), StoreError::tier_not_built));
}

static void test_publish_cold_type_identity(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 4);
    auto cipher = open_cipher(dir);
    auto view = cipher.mint_open_view(store_ctx());
    auto payload = Cipher::content_addressed(region);

    using Got = decltype(cipher.publish_cold(view, payload));
    using Want = CipherTier<CipherTierTag_v::Cold, StoreResult>;
    static_assert(std::is_same_v<Got, Want>, "publish_cold must return CipherTier<Cold, StoreResult>");
    static_assert(tier_v<Got> == CipherTierTag_v::Cold);

    // The store has no cold tier, and the result says so.
    auto p = cipher.publish_cold(view, payload);
    CRUCIBLE_TEST_ASSERT(kTest, is_store_error(std::move(p).consume(), StoreError::tier_not_built));
}

static void test_view_and_payload_route(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 5);
    auto cipher = open_cipher(dir);

    auto view = cipher.mint_open_view(store_ctx());
    auto payload = Cipher::content_addressed(region);

    using WarmGot = decltype(cipher.publish_warm(store_ctx(), view, payload));
    static_assert(std::is_same_v<WarmGot, CipherTier<CipherTierTag_v::Warm, StoreResult>>);

    using HotGot = decltype(cipher.publish_hot(view, payload));
    static_assert(std::is_same_v<HotGot, CipherTier<CipherTierTag_v::Hot, StoreResult>>);

    using ColdGot = decltype(cipher.publish_cold(view, payload));
    static_assert(std::is_same_v<ColdGot, CipherTier<CipherTierTag_v::Cold, StoreResult>>);

    (void)std::move(cipher.publish_warm(store_ctx(), view, payload)).consume();
    (void)std::move(cipher.publish_hot(view, payload)).consume();
    (void)std::move(cipher.publish_cold(view, payload)).consume();
}

static void test_hot_satisfies_weaker_tiers() {
    using Hot = CipherTier<CipherTierTag_v::Hot, StoreResult>;

    static_assert(::fixy::satisfies_v<Hot, CipherTierTag_v::Hot>);
    static_assert(::fixy::satisfies_v<Hot, CipherTierTag_v::Warm>);
    static_assert(::fixy::satisfies_v<Hot, CipherTierTag_v::Cold>);
}

static void test_warm_rejected_at_hot_fence() {
    using Warm = CipherTier<CipherTierTag_v::Warm, StoreResult>;

    static_assert(::fixy::satisfies_v<Warm, CipherTierTag_v::Warm>);
    static_assert(::fixy::satisfies_v<Warm, CipherTierTag_v::Cold>);
    static_assert(!::fixy::satisfies_v<Warm, CipherTierTag_v::Hot>,
                  "Warm must not satisfy Hot.  The hot-tier reincarnation gate depends on this rejection.");
}

static void test_cold_rejected_at_higher_fences() {
    using Cold = CipherTier<CipherTierTag_v::Cold, StoreResult>;

    static_assert(::fixy::satisfies_v<Cold, CipherTierTag_v::Cold>);
    static_assert(!::fixy::satisfies_v<Cold, CipherTierTag_v::Warm>);
    static_assert(!::fixy::satisfies_v<Cold, CipherTierTag_v::Hot>);
}

static void test_relax_to_weaker_tiers(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 9);
    auto cipher = open_cipher(dir);
    auto view = cipher.mint_open_view(store_ctx());
    auto payload = Cipher::content_addressed(region);

    // Relaxing twice in succession, to show the weakening composes and
    // carries the same value the whole way down.
    auto hot = cipher.publish_hot(view, payload);
    auto warm = ::fixy::relax<CipherTierTag_v::Warm>(std::move(hot));
    static_assert(std::is_same_v<decltype(warm), CipherTier<CipherTierTag_v::Warm, StoreResult>>);

    auto cold = ::fixy::relax<CipherTierTag_v::Cold>(std::move(warm));
    static_assert(std::is_same_v<decltype(cold), CipherTier<CipherTierTag_v::Cold, StoreResult>>);

    CRUCIBLE_TEST_ASSERT(kTest, is_store_error(std::move(cold).consume(), StoreError::tier_not_built));
}

static void test_layout_invariant() {
    static_assert(sizeof(CipherTier<CipherTierTag_v::Hot, StoreResult>) == sizeof(StoreResult));
    static_assert(sizeof(CipherTier<CipherTierTag_v::Warm, StoreResult>) == sizeof(StoreResult));
    static_assert(sizeof(CipherTier<CipherTierTag_v::Cold, StoreResult>) == sizeof(StoreResult));
}

// The shape of the hot-tier reincarnation admission gate: the tier
// requirement is part of the signature, so a weaker value never reaches
// the body.
template <typename W>
    requires(::fixy::satisfies_v<W, CipherTierTag_v::Hot>)
static StoreResult hot_reshard_consumer(W wrapped) noexcept {
    return std::move(wrapped).consume();
}

static void test_e2e_hot_fence_consumer(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 11);
    auto cipher = open_cipher(dir);
    auto view = cipher.mint_open_view(store_ctx());
    auto payload = Cipher::content_addressed(region);

    auto pinned = cipher.publish_hot(view, payload);
    // Passing the gate is the property under test.  The store has no hot
    // tier, so the result holds no object.
    CRUCIBLE_TEST_ASSERT(kTest, is_store_error(hot_reshard_consumer(std::move(pinned)), StoreError::tier_not_built));
}

template <typename W>
    requires(::fixy::satisfies_v<W, CipherTierTag_v::Warm>)
static ContentHash warm_publish_consumer(W wrapped) noexcept {
    return hash_of_stored(std::move(wrapped).consume());
}

static void test_e2e_warm_fence_admits_hot_and_warm(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 12);
    auto cipher = open_cipher(dir);
    auto view = cipher.mint_open_view(store_ctx());
    auto payload = Cipher::content_addressed(region);

    auto warm_val = cipher.publish_warm(store_ctx(), view, payload);
    ContentHash h_warm = warm_publish_consumer(std::move(warm_val));
    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(h_warm));

    // A stronger tier passes the same gate.
    auto hot_val = cipher.publish_hot(view, payload);
    ContentHash h_hot = warm_publish_consumer(std::move(hot_val));
    (void)h_hot;
}

static void test_phase5_stub_semantics(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 13);
    auto cipher = open_cipher(dir);
    auto view = cipher.mint_open_view(store_ctx());
    auto payload = Cipher::content_addressed(region);

    static_assert(noexcept(cipher.publish_hot(view, payload)));
    static_assert(noexcept(cipher.publish_cold(view, payload)));

    // These two assertions hold only while the hot and cold paths write
    // nothing.  Giving either one a real backend makes them fail, and
    // the check belongs with that change rather than here.
    auto hot = cipher.publish_hot(view, payload);
    auto cold = cipher.publish_cold(view, payload);
    CRUCIBLE_TEST_ASSERT(kTest, is_store_error(std::move(hot).consume(), StoreError::tier_not_built));
    CRUCIBLE_TEST_ASSERT(kTest, is_store_error(std::move(cold).consume(), StoreError::tier_not_built));
}

// Drift attribution has to tell a hot-tier problem apart from a
// cold-storage latency spike.  The tier is part of the type, so the
// classification happens at compile time and no runtime tag field is
// needed on the value.
template <typename W>
[[nodiscard]] static constexpr int classify_tier_for_drift_attribution() noexcept {
    if constexpr (tier_v<W> == CipherTierTag_v::Hot) return 1;
    if constexpr (tier_v<W> == CipherTierTag_v::Warm) return 2;
    if constexpr (tier_v<W> == CipherTierTag_v::Cold) return 3;
    return 0;
}

static void test_runtime_tier_reader_pattern(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 14);
    auto cipher = open_cipher(dir);
    auto view = cipher.mint_open_view(store_ctx());
    auto payload = Cipher::content_addressed(region);

    auto warm_v = cipher.publish_warm(store_ctx(), view, payload);
    auto hot_v = cipher.publish_hot(view, payload);
    auto cold_v = cipher.publish_cold(view, payload);

    static_assert(classify_tier_for_drift_attribution<decltype(warm_v)>() == 2);
    static_assert(classify_tier_for_drift_attribution<decltype(hot_v)>() == 1);
    static_assert(classify_tier_for_drift_attribution<decltype(cold_v)>() == 3);

    (void)std::move(warm_v).consume();
    (void)std::move(hot_v).consume();
    (void)std::move(cold_v).consume();
}

// Replay takes the opposite polarity from the hot-reshard gate.  Its
// canonical source is the cold archive, and a gate on the bottom of the
// lattice is the weakest one there is, so it admits every tier.
template <typename W>
    requires(::fixy::satisfies_v<W, CipherTierTag_v::Cold>)
static ContentHash replay_consumer(W wrapped) noexcept {
    return hash_of_stored(std::move(wrapped).consume());
}

static void test_replay_engine_admits_all_tiers(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 15);
    auto cipher = open_cipher(dir);
    auto view = cipher.mint_open_view(store_ctx());
    auto payload = Cipher::content_addressed(region);

    auto cold = cipher.publish_cold(view, payload);
    (void)replay_consumer(std::move(cold));

    auto warm = cipher.publish_warm(store_ctx(), view, payload);
    ContentHash h = replay_consumer(std::move(warm));
    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(h));

    auto hot = cipher.publish_hot(view, payload);
    (void)replay_consumer(std::move(hot));
}

// One region published to all three tiers in a single iteration, the
// way a real publication cycle does it.  Each call yields its own type,
// so the three results cannot be confused for one another even though
// they describe the same region.
static void test_sequential_three_tier_publish(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 16);
    auto cipher = open_cipher(dir);

    auto view = cipher.mint_open_view(store_ctx());
    auto payload = Cipher::content_addressed(region);

    // Publication runs from the fastest tier to the most durable, so
    // that a peer can serve the region before the archive write
    // finishes.
    auto h_pub = cipher.publish_hot(view, payload);
    auto w_pub = cipher.publish_warm(store_ctx(), view, payload);
    auto c_pub = cipher.publish_cold(view, payload);

    static_assert(!std::is_same_v<decltype(h_pub), decltype(w_pub)>);
    static_assert(!std::is_same_v<decltype(w_pub), decltype(c_pub)>);
    static_assert(!std::is_same_v<decltype(h_pub), decltype(c_pub)>);

    // Only the warm publication has written anything.
    CRUCIBLE_TEST_ASSERT(kTest, is_store_error(std::move(h_pub).consume(), StoreError::tier_not_built));
    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(hash_of_stored(std::move(w_pub).consume())));
    CRUCIBLE_TEST_ASSERT(kTest, is_store_error(std::move(c_pub).consume(), StoreError::tier_not_built));
}

// Relaxing weakens a claim, and no argument to it can strengthen one.
// The header asserts this too; the detector below re-derives it through
// substitution failure at a call site, which is how a caller would meet
// the rejection.
template <typename W, CipherTierTag_v T_target>
concept can_tighten = requires(W&& w) {
    { ::fixy::relax<T_target>(std::move(w)) };
};

static void test_cannot_tighten_to_stronger_tier() {
    using HotT = CipherTier<CipherTierTag_v::Hot, StoreResult>;
    using WarmT = CipherTier<CipherTierTag_v::Warm, StoreResult>;
    using ColdT = CipherTier<CipherTierTag_v::Cold, StoreResult>;

    static_assert(can_tighten<HotT, CipherTierTag_v::Warm>);
    static_assert(can_tighten<HotT, CipherTierTag_v::Cold>);
    static_assert(can_tighten<WarmT, CipherTierTag_v::Cold>);

    static_assert(can_tighten<HotT, CipherTierTag_v::Hot>);
    static_assert(can_tighten<WarmT, CipherTierTag_v::Warm>);
    static_assert(can_tighten<ColdT, CipherTierTag_v::Cold>);

    static_assert(!can_tighten<WarmT, CipherTierTag_v::Hot>);
    static_assert(!can_tighten<ColdT, CipherTierTag_v::Warm>);
    static_assert(!can_tighten<ColdT, CipherTierTag_v::Hot>);
}

static void test_content_addressed_publish_overloads(const char* dir) {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> region = make_test_region(dag_arena, 18);
    const auto payload = Cipher::content_addressed(region);
    auto cipher = open_cipher(dir);
    auto view = cipher.mint_open_view(store_ctx());

    using Payload = decltype(payload);
    static_assert(::fixy::session::ContentAddressedType<typename Payload::payload_type>);

    using WarmGot = decltype(cipher.publish_warm(store_ctx(), view, payload));
    using HotGot = decltype(cipher.publish_hot(view, payload));
    using ColdGot = decltype(cipher.publish_cold(view, payload));
    static_assert(std::is_same_v<WarmGot, CipherTier<CipherTierTag_v::Warm, StoreResult>>);
    static_assert(std::is_same_v<HotGot, CipherTier<CipherTierTag_v::Hot, StoreResult>>);
    static_assert(std::is_same_v<ColdGot, CipherTier<CipherTierTag_v::Cold, StoreResult>>);

    ContentHash warm_hash = hash_of_stored(std::move(cipher.publish_warm(store_ctx(), view, payload)).consume());
    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(warm_hash));
    (void)std::move(cipher.publish_hot(view, payload)).consume();
    (void)std::move(cipher.publish_cold(view, payload)).consume();
}

int main() {
    char tmpdir[] = "/tmp/crucible_cipher_publish_XXXXXX";
    char* dir = mkdtemp(tmpdir);
    CRUCIBLE_TEST_ASSERT(kTest, dir != nullptr);

    test_publish_warm_bit_equality(dir);
    test_publish_warm_type_identity(dir);
    test_publish_hot_type_identity(dir);
    test_publish_cold_type_identity(dir);
    test_view_and_payload_route(dir);
    test_hot_satisfies_weaker_tiers();
    test_warm_rejected_at_hot_fence();
    test_cold_rejected_at_higher_fences();
    test_relax_to_weaker_tiers(dir);
    test_layout_invariant();
    test_e2e_hot_fence_consumer(dir);
    test_e2e_warm_fence_admits_hot_and_warm(dir);
    test_phase5_stub_semantics(dir);
    test_runtime_tier_reader_pattern(dir);
    test_replay_engine_admits_all_tiers(dir);
    test_sequential_three_tier_publish(dir);
    test_cannot_tighten_to_stronger_tier();
    test_content_addressed_publish_overloads(dir);

    std::filesystem::remove_all(dir);
    ::fixy::check::pass(kTest, "ok\n");
    return 0;
}

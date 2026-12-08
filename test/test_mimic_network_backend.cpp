#include <crucible/mimic/_wip/am/network/Backend.h>
#include <crucible/mimic/_wip/broadcom/network/Backend.h>
#include <crucible/mimic/_wip/cpu/network/Backend.h>
#include <crucible/mimic/_wip/intel/network/Backend.h>
#include <crucible/mimic/_wip/mellanox/network/Backend.h>
#include <crucible/mimic/_wip/nv/network/Backend.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

#include <array>
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <cstdio>
#include <span>
#include <string_view>
#include <type_traits>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace cog = crucible::cog;
namespace ir = crucible::forge::ir001;
namespace net = crucible::forge::recipes;
namespace mb = crucible::mimic::_wip::network;

namespace {

// The CogMimic borrows its identity, as mint_cog_mimic does, so the helper
// refuses a temporary identity.
template <cog::CogKind Kind>
crucible::mimic::CogMimic<Kind> mimic_for(cog::CogIdentity const& identity CRUCIBLE_LIFETIMEBOUND) {
    return crucible::mimic::mint_cog_mimic<Kind>(
        ::fixy::ColdInitCtx{::foundation::effects::testing::init()},
        cog::KindedIdentity<Kind>::check(identity).expect("the identity of a test has the kind of its mimic"),
        cog::caps_for_t<Kind>{}, cog::OpcodeLatencyTable<Kind>{});
}
template <cog::CogKind Kind>
crucible::mimic::CogMimic<Kind> mimic_for(cog::CogIdentity const&& identity) =
    delete("the CogMimic borrows its identity, so a temporary dangles at the end of the full expression");

template <cog::CogKind Kind>
cog::CogIdentity identity_for(cog::Uuid uuid) {
    cog::CogIdentity identity{};
    identity.uuid = uuid;
    identity.kind = Kind;
    identity.level = cog::CogLevel::L0_Atomic;
    identity.firmware_revision = ::fixy::mint_tagged<::fixy::tags::source::Vendor, std::uint64_t>(7);
    return identity;
}

crucible::TensorMeta tensor() {
    crucible::TensorMeta meta{};
    meta.dtype = crucible::ScalarType::Float;
    meta.set_shape(crucible::vector_tensor_shape(crucible::tensor_dim(1024)));
    return meta;
}

crucible::NumericalRecipe recipe(crucible::ReductionDeterminism det) {
    crucible::NumericalRecipe r{};
    r.out_dtype = crucible::ScalarType::Float;
    r.accum_dtype = crucible::ScalarType::Float;
    r.determinism = det;
    return r;
}

::foundation::core::FixedArray<cog::CogIdentity, 4> peers() {
    ::foundation::core::FixedArray<cog::CogIdentity, 4> out{};
    for (auto const index : out.indices()) {
        out.update(index, [uuid = cog::Uuid{0x1111ULL, index.raw() + 1}](cog::CogIdentity& peer) noexcept {
            peer.uuid = uuid;
            peer.kind = cog::CogKind::NicPort;
            peer.level = cog::CogLevel::L0_Atomic;
        });
    }
    return out;
}

ir::AllReduceOp all_reduce(::fixy::View<cog::CogIdentity const> p, net::NetworkCollectiveAlgorithm algorithm) {
    ir::AllReduceOp node{};
    node.attrs.input.meta = tensor();
    node.attrs.input.slot = crucible::SlotId{1};
    node.attrs.output.meta = tensor();
    node.attrs.output.slot = crucible::SlotId{2};
    node.attrs.participants.peers = ::fixy::mint_tagged<::fixy::tags::source::Ir001>(p);
    node.attrs.participants.count =
        ::fixy::mint_refined<ir::kIr001ParticipantRange>(static_cast<std::uint16_t>(p.size()));
    node.attrs.recipe = recipe(crucible::ReductionDeterminism::ORDERED);
    node.attrs.algorithm = algorithm;
    return node;
}

ir::SendOp send_node() {
    ir::SendOp node{};
    node.attrs.payload.meta = tensor();
    node.attrs.payload.slot = crucible::SlotId{3};
    node.attrs.peer = cog::CogIdentity{
        .uuid = cog::Uuid{0x2222ULL, 1},
        .level = cog::CogLevel::L0_Atomic,
        .kind = cog::CogKind::NicPort,
    };
    return node;
}

void test_static_contracts() {
    static_assert(sizeof(mb::DeclaredNetworkKernel<mb::NetworkBackendVendor::Nv>) == sizeof(mb::NetworkKernelArtifact));
    static_assert(std::is_trivially_copyable_v<mb::NetworkKernelArtifact>);
    static_assert(mb::BackendAcceptsCog<mb::NetworkBackendVendor::Cpu, cog::CogKind::CpuSocket>);
    static_assert(mb::BackendAcceptsCog<mb::NetworkBackendVendor::Nv, cog::CogKind::Gpu>);
    static_assert(mb::BackendAcceptsCog<mb::NetworkBackendVendor::Mellanox, cog::CogKind::NicPort>);
    static_assert(!mb::BackendAcceptsCog<mb::NetworkBackendVendor::Broadcom, cog::CogKind::CpuSocket>);
    static_assert(std::same_as<crucible::mimic::_wip::nv::network::Backend<cog::CogKind::Gpu>,
                               mb::NetworkBackend<mb::NetworkBackendVendor::Nv, cog::CogKind::Gpu>>);

    // Every per-vendor header ships this same assertion. Mirroring all six
    // here means dropping one of those sentinels still reddens something.
    static_assert(!mb::network_backend_has_emit_path_v<mb::NetworkBackendVendor::Cpu>);
    static_assert(!mb::network_backend_has_emit_path_v<mb::NetworkBackendVendor::Nv>);
    static_assert(!mb::network_backend_has_emit_path_v<mb::NetworkBackendVendor::Am>);
    static_assert(!mb::network_backend_has_emit_path_v<mb::NetworkBackendVendor::Intel>);
    static_assert(!mb::network_backend_has_emit_path_v<mb::NetworkBackendVendor::Mellanox>);
    static_assert(!mb::network_backend_has_emit_path_v<mb::NetworkBackendVendor::Broadcom>);

    // The names come from the enumerators.  These are the spellings the
    // names had before, so a log or a cache key that holds one still reads.
    static_assert(mb::network_backend_vendor_name(mb::NetworkBackendVendor::Cpu) == "cpu");
    static_assert(mb::network_backend_vendor_name(mb::NetworkBackendVendor::Nv) == "nv");
    static_assert(mb::network_backend_vendor_name(mb::NetworkBackendVendor::Am) == "am");
    static_assert(mb::network_backend_vendor_name(mb::NetworkBackendVendor::Intel) == "intel");
    static_assert(mb::network_backend_vendor_name(mb::NetworkBackendVendor::Broadcom) == "broadcom");
    static_assert(mb::network_artifact_kind_name(mb::NetworkArtifactKind::SocketOracle) == "socket-oracle");
    static_assert(mb::network_artifact_kind_name(mb::NetworkArtifactKind::CudaAwareRdma) == "cuda-aware-rdma");
    static_assert(mb::network_artifact_kind_name(mb::NetworkArtifactKind::RocmAwareRdma) == "rocm-aware-rdma");
    static_assert(mb::network_artifact_kind_name(mb::NetworkArtifactKind::IntelIpuRdma) == "intel-ipu-rdma");
    static_assert(mb::network_artifact_kind_name(mb::NetworkArtifactKind::SwitchPipeline) == "switch-pipeline");
    static_assert(mb::network_backend_vendor_name(static_cast<mb::NetworkBackendVendor>(0xFF))
                  == "<unknown NetworkBackendVendor>");

    // The same names read at run time, from values the compiler cannot fold.
    volatile auto vendor = mb::NetworkBackendVendor::Mellanox;
    volatile auto artifact = mb::NetworkArtifactKind::DpuOffload;
    volatile auto error = mb::NetworkBackendError::BackendUnavailable;
    CRUCIBLE_TEST_ASSERT(kTest, mb::network_backend_vendor_name(vendor) == ::fixy::TextView{"mellanox"});
    CRUCIBLE_TEST_ASSERT(kTest, mb::network_artifact_kind_name(artifact) == ::fixy::TextView{"dpu-offload"});
    CRUCIBLE_TEST_ASSERT(kTest, mb::network_backend_error_name(error) == ::fixy::TextView{"BackendUnavailable"});

    ::fixy::check::pass(kTest, "  test_static_contracts: PASSED\n");
}

void test_cpu_stub_signals_unavailable() {
    // The refusal has to land at the planner boundary. A planner that admits
    // an artifact for a backend with no emitter fills the cache with entries
    // that look complete and emit nothing.
    auto p = peers();
    auto constraints = net::query_constraints(recipe(crucible::ReductionDeterminism::ORDERED),
                                              net::NetworkReductionLaws{.associative = true, .commutative = true});
    auto cpu_identity = identity_for<cog::CogKind::CpuSocket>(cog::Uuid{0xCAFEULL, 1});
    auto cpu = mimic_for<cog::CogKind::CpuSocket>(cpu_identity);
    auto planned = mb::plan_network_kernel<mb::NetworkBackendVendor::Cpu>(
        cpu, ir::admit_ir001_node(all_reduce(p.view(), net::NetworkCollectiveAlgorithm::Ring)), constraints);

    CRUCIBLE_TEST_ASSERT(kTest, planned.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, planned.err().value_or(mb::NetworkBackendError::None)
                                    == mb::NetworkBackendError::BackendUnavailable);

    // The trait that produced the rejection above is the same one the emit
    // path consults, so the two layers cannot disagree.
    static_assert(!mb::network_backend_has_emit_path_v<mb::NetworkBackendVendor::Cpu>);

    ::fixy::check::pass(kTest, "  test_cpu_stub_signals_unavailable: PASSED\n");
}

void test_gpu_stub_signals_unavailable() {
    // The same contract on the point-to-point path. Recipe and cog validation
    // both pass, so the trait is what rejects, not an earlier check.
    auto constraints = net::query_constraints(recipe(crucible::ReductionDeterminism::ORDERED));
    auto gpu_identity = identity_for<cog::CogKind::Gpu>(cog::Uuid{0xCAFEULL, 2});
    auto gpu = mimic_for<cog::CogKind::Gpu>(gpu_identity);
    auto planned =
        mb::plan_network_kernel<mb::NetworkBackendVendor::Nv>(gpu, ir::admit_ir001_node(send_node()), constraints);

    CRUCIBLE_TEST_ASSERT(kTest, planned.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, planned.err().value_or(mb::NetworkBackendError::None)
                                    == mb::NetworkBackendError::BackendUnavailable);

    static_assert(!mb::network_backend_has_emit_path_v<mb::NetworkBackendVendor::Nv>);

    ::fixy::check::pass(kTest, "  test_gpu_stub_signals_unavailable: PASSED\n");
}

void test_empty_content_hash_rejected_with_distinct_error() {
    // A caller must be able to tell a zero-hash node, which is a bug further
    // upstream, from a backend that has no emitter. Both arrive through the
    // same planner call, so they have to carry different error codes.
    auto p = peers();
    auto constraints = net::query_constraints(recipe(crucible::ReductionDeterminism::ORDERED),
                                              net::NetworkReductionLaws{.associative = true, .commutative = true});
    auto cpu_identity = identity_for<cog::CogKind::CpuSocket>(cog::Uuid{0xCAFEULL, 4});
    auto cpu = mimic_for<cog::CogKind::CpuSocket>(cpu_identity);

    // admit_ir001_node maps a zero hash to one, so the empty-hash path cannot
    // be reached through it. A node minted under the Ir001 tag without the
    // admission step keeps the hash it was built with, which is how a caller
    // that skips admission reaches the planner, and the pre-check must catch it.
    auto raw_node = all_reduce(p.view(), net::NetworkCollectiveAlgorithm::Ring);
    raw_node.content_hash = crucible::ContentHash{0};
    auto declared = ::fixy::mint_tagged<::fixy::tags::source::Ir001>(raw_node);

    auto planned = mb::plan_network_kernel<mb::NetworkBackendVendor::Cpu>(cpu, declared, constraints);

    CRUCIBLE_TEST_ASSERT(kTest, planned.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, planned.err().value_or(mb::NetworkBackendError::None)
                                    == mb::NetworkBackendError::EmptyContentHash);

    ::fixy::check::pass(kTest, "  test_empty_content_hash_rejected_with_distinct_error: "
                               "PASSED\n");
}

void test_recipe_rejection() {
    auto p = peers();
    auto strict = net::query_constraints(recipe(crucible::ReductionDeterminism::BITEXACT_STRICT),
                                         net::NetworkReductionLaws{.associative = true, .commutative = true});
    auto nic_identity = identity_for<cog::CogKind::NicPort>(cog::Uuid{0xCAFEULL, 3});
    auto nic = mimic_for<cog::CogKind::NicPort>(nic_identity);
    auto planned = mb::plan_network_kernel<mb::NetworkBackendVendor::Mellanox>(
        nic, ir::admit_ir001_node(all_reduce(p.view(), net::NetworkCollectiveAlgorithm::Sharp)), strict);

    CRUCIBLE_TEST_ASSERT(kTest, planned.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, planned.err().value_or(mb::NetworkBackendError::None)
                                    == mb::NetworkBackendError::RecipeForbidsAlgorithm);

    ::fixy::check::pass(kTest, "  test_recipe_rejection: PASSED\n");
}

void test_changed_identity_rejected() {
    // The mint checks the identity once.  Its owner can still zero the uuid
    // or change the kind afterwards, and the planner refuses either.
    auto p = peers();
    auto constraints = net::query_constraints(recipe(crucible::ReductionDeterminism::ORDERED),
                                              net::NetworkReductionLaws{.associative = true, .commutative = true});
    auto cpu_identity = identity_for<cog::CogKind::CpuSocket>(cog::Uuid{0xCAFEULL, 5});
    auto const cpu = mimic_for<cog::CogKind::CpuSocket>(cpu_identity);

    cpu_identity.uuid = cog::Uuid{};
    auto zeroed = mb::plan_network_kernel<mb::NetworkBackendVendor::Cpu>(
        cpu, ir::admit_ir001_node(all_reduce(p.view(), net::NetworkCollectiveAlgorithm::Ring)), constraints);
    CRUCIBLE_TEST_ASSERT(kTest, zeroed.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, zeroed.err().value_or(mb::NetworkBackendError::None)
                                    == mb::NetworkBackendError::UnsupportedCogKind);

    cpu_identity.uuid = cog::Uuid{0xCAFEULL, 5};
    cpu_identity.kind = cog::CogKind::CpuCore;
    auto rekinded = mb::plan_network_kernel<mb::NetworkBackendVendor::Cpu>(
        cpu, ir::admit_ir001_node(all_reduce(p.view(), net::NetworkCollectiveAlgorithm::Ring)), constraints);
    CRUCIBLE_TEST_ASSERT(kTest, rekinded.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, rekinded.err().value_or(mb::NetworkBackendError::None)
                                    == mb::NetworkBackendError::UnsupportedCogKind);

    ::fixy::check::pass(kTest, "  test_changed_identity_rejected: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_mimic_network_backend:\n");
    test_static_contracts();
    test_cpu_stub_signals_unavailable();
    test_gpu_stub_signals_unavailable();
    test_empty_content_hash_rejected_with_distinct_error();
    test_recipe_rejection();
    test_changed_identity_rejected();
    ::fixy::check::pass(kTest, "test_mimic_network_backend: all PASSED\n");
    return 0;
}

// The roster of the federated family (fixy/FederatedNumbers.h).
//
// The completeness checks read the base by reflection: each class and each
// class template of the namespaces of fixy/Tags.h, each predicate class of
// fixy/Predicates.h, and one wrapper of each layer of the canonical order
// (fixy/CanonicalOrder.h).  So a new tag, a new predicate or a new layer
// with no row fails the build here.  The golden table pins the number of
// each row, so a reorder, a renumber or a reuse of a number fails too: the
// roster is append-only.

#include <fixy/check/Check.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/FederatedNumbers.h>
#include <foundation/reflect/Refusal.h>

#include <cstddef>
#include <cstdint>
#include <meta>

namespace test_federated_numbers_types {

namespace fed = ::fixy::federation;
namespace lat = ::foundation::algebra::lattices;

// True when the member is a class or a class template.
consteval bool is_class_entity(std::meta::info member) {
    return std::meta::is_class_template(member)
        || (std::meta::is_type(member) && !std::meta::is_type_alias(member) && std::meta::is_class_type(member));
}

// Stops the evaluation with the name of the class when the class has no row.
consteval void require_a_row(std::meta::info entity) {
    if (fed::federated_number_of(entity) == 0) {
        ::foundation::reflect::refuse_at_compile_time(
            u8"a class of the base that a federated key can hold has no row of the "
            u8"federated roster (fixy/FederatedNumbers.h)",
            entity);
    }
}

// Each class and each class template of the namespace, and of each
// namespace inside it, has a row.  Complexity: linear in the members times
// the rows.
consteval bool has_a_row_for_each_class_of(std::meta::info scope) {
    for (const std::meta::info member :
         ::foundation::reflect::members_list(scope, std::meta::access_context::current())) {
        if (std::meta::is_namespace(member)) {
            static_cast<void>(has_a_row_for_each_class_of(member));
        } else if (is_class_entity(member)) {
            require_a_row(member);
        }
    }
    return true;
}

// Each class and each class template of the namespace that fixy/Predicates.h
// declares has a row.  Complexity: linear in the members times the rows.
consteval bool has_a_row_for_each_predicate_of(std::meta::info scope) {
    for (const std::meta::info member :
         ::foundation::reflect::members_list(scope, std::meta::access_context::current())) {
        if (is_class_entity(member) && ::foundation::reflect::is_declared_in(member, "fixy/Predicates.h")) {
            require_a_row(member);
        }
    }
    return true;
}

consteval bool has_a_row_for_each_tag() { return has_a_row_for_each_class_of(^^::fixy::tags); }

consteval bool has_a_row_for_each_predicate() {
    return has_a_row_for_each_predicate_of(^^::fixy) && has_a_row_for_each_predicate_of(^^::fixy::refined_algebra);
}

static_assert(has_a_row_for_each_tag());
static_assert(has_a_row_for_each_predicate());

// One wrapper of each layer of the canonical order.  The count is the count
// of the layers, each wrapper takes its own layer, and the numbered id of
// each reads only rows of the roster, so a new layer with no row fails.
using FromUser = ::fixy::tags::source::FromUser;
inline constexpr ::fixy::FixedArray<std::meta::info, 13> canonical_wrappers{
    ^^::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, int>,
    ^^::fixy::NumericalTier<::fixy::Tolerance::BITEXACT, int>,
    ^^::fixy::Vendor<::fixy::VendorBackend_v::NV, int>,
    ^^::fixy::ResidencyHeat<::fixy::ResidencyHeatTag_v::Hot, int>,
    ^^::fixy::CipherTier<::fixy::CipherTierTag_v::Hot, int>,
    ^^::fixy::AllocClass<::fixy::AllocClassTag_v::Arena, int>,
    ^^::fixy::Wait<::fixy::WaitStrategy_v::SpinPause, int>,
    ^^::fixy::Stale<int>,
    ^^::fixy::Tagged<int, FromUser>,
    ^^::fixy::Refined<::fixy::bounded_above<int{8}>, int>,
    ^^::fixy::Secret<int>,
    ^^::fixy::Linear<int>,
    ^^::foundation::effects::Computation<::foundation::effects::Row<::foundation::effects::Effect::Bg>, int>,
};

consteval bool has_a_row_for_each_canonical_layer() {
    int layer = 0;
    for (const std::meta::info wrapper : canonical_wrappers) {
        const int index = std::meta::extract<int>(
            std::meta::substitute(^^::fixy::canonical_order::canonical_layer_index_v, {wrapper}));
        if (index != layer) return false;
        static_cast<void>(::foundation::reflect::numbered_id(wrapper, fed::federated_identity_family));
        ++layer;
    }
    return layer == ::fixy::canonical_order::kCanonicalLayerCount;
}
static_assert(has_a_row_for_each_canonical_layer());

static_assert(fed::is_federated_roster_distinct());

// The golden table: the number of each row, as an offset from the base.
struct golden_row {
    std::meta::info entity{};
    std::uint64_t offset = 0;
};

inline constexpr ::fixy::FixedArray<golden_row, 120> golden{
    golden_row{^^::foundation::effects::Row, 1},
    golden_row{^^::foundation::effects::Computation, 2},
    golden_row{^^::foundation::algebra::Graded, 3},
    golden_row{^^::fixy::BandDoor, 4},
    golden_row{^^lat::DetSafeLattice::At, 5},
    golden_row{^^lat::ToleranceLattice::At, 6},
    golden_row{^^lat::VendorLattice::At, 7},
    golden_row{^^lat::ResidencyHeatLattice::At, 8},
    golden_row{^^lat::CipherTierLattice::At, 9},
    golden_row{^^lat::AllocClassLattice::At, 10},
    golden_row{^^lat::WaitLattice::At, 11},
    golden_row{^^::fixy::Stale, 12},
    golden_row{^^::fixy::Tagged, 13},
    golden_row{^^::fixy::Refinement, 14},
    golden_row{^^::fixy::Secret, 15},
    golden_row{^^::fixy::Qtt, 16},
    golden_row{^^::foundation::permissions::PermSet, 17},
    golden_row{^^lat::QttGrade, 18},
    golden_row{^^::fixy::tags::source::FromUser, 100},
    golden_row{^^::fixy::tags::source::FromDb, 101},
    golden_row{^^::fixy::tags::source::FromConfig, 102},
    golden_row{^^::fixy::tags::source::FromInternal, 103},
    golden_row{^^::fixy::tags::source::External, 104},
    golden_row{^^::fixy::tags::source::ABIBoundary, 105},
    golden_row{^^::fixy::tags::source::Sanitized, 106},
    golden_row{^^::fixy::tags::source::FormatVersion, 107},
    golden_row{^^::fixy::tags::source::Loaded, 108},
    golden_row{^^::fixy::tags::source::Interned, 109},
    golden_row{^^::fixy::tags::source::Arena, 110},
    golden_row{^^::fixy::tags::source::Singleton, 111},
    golden_row{^^::fixy::tags::source::Recorded, 112},
    golden_row{^^::fixy::tags::source::Replayed, 113},
    golden_row{^^::fixy::tags::source::Durable, 114},
    golden_row{^^::fixy::tags::source::Computed, 115},
    golden_row{^^::fixy::tags::source::Vendor, 116},
    golden_row{^^::fixy::tags::source::Calibrated, 117},
    golden_row{^^::fixy::tags::source::Hlc, 118},
    golden_row{^^::fixy::tags::source::Local, 119},
    golden_row{^^::fixy::tags::source::Gossiped, 120},
    golden_row{^^::fixy::tags::source::SwimMember, 121},
    golden_row{^^::fixy::tags::source::HyParView, 122},
    golden_row{^^::fixy::tags::source::Plumtree, 123},
    golden_row{^^::fixy::tags::source::IntegrityVerified, 124},
    golden_row{^^::fixy::tags::source::JsonRegistry, 125},
    golden_row{^^::fixy::tags::source::NetworkRecipeRegistry, 126},
    golden_row{^^::fixy::tags::source::Ir001, 127},
    golden_row{^^::fixy::tags::source::CcAlgorithm, 128},
    golden_row{^^::fixy::tags::source::QdiscConfig, 129},
    golden_row{^^::fixy::tags::source::Ring, 130},
    golden_row{^^::fixy::tags::source::Vigil, 131},
    golden_row{^^::fixy::tags::source::Meridian, 132},
    golden_row{^^::fixy::tags::source::RegionOps, 133},
    golden_row{^^::fixy::tags::source::IncastConfig, 134},
    golden_row{^^::fixy::tags::source::RoceConfig, 135},
    golden_row{^^::fixy::tags::source::Mtls, 136},
    golden_row{^^::fixy::tags::source::AdmissionDecision, 137},
    golden_row{^^::fixy::tags::source::ConnectionPool, 138},
    golden_row{^^::fixy::tags::source::Pingmesh, 139},
    golden_row{^^::fixy::tags::source::Ptp, 140},
    golden_row{^^::fixy::tags::source::PathSwap, 141},
    golden_row{^^::fixy::tags::source::TcpInfo, 142},
    golden_row{^^::fixy::tags::source::KernelTelemetry, 143},
    golden_row{^^::fixy::tags::source::Xdp, 144},
    golden_row{^^::fixy::tags::source::BpfMap, 145},
    golden_row{^^::fixy::tags::source::GossipMulticast, 146},
    golden_row{^^::fixy::tags::source::TcEbpf, 147},
    golden_row{^^::fixy::tags::source::SdcVerified, 148},
    golden_row{^^::fixy::tags::source::NicConfig, 149},
    golden_row{^^::fixy::tags::source::SrIov, 150},
    golden_row{^^::fixy::tags::source::TcamTable, 151},
    golden_row{^^::fixy::tags::source::TcamFlowRule, 152},
    golden_row{^^::fixy::tags::source::ForgePhase, 153},
    golden_row{^^::fixy::tags::source::TransportPosture, 154},
    golden_row{^^::fixy::tags::source::FromUserPath, 155},
    golden_row{^^::fixy::tags::source::FromEnvPath, 156},
    golden_row{^^::fixy::tags::source::FromConfigPath, 157},
    golden_row{^^::fixy::tags::source::CipherPath, 158},
    golden_row{^^::fixy::tags::source::ArchPinned, 159},
    golden_row{^^::fixy::tags::trust::Verified, 160},
    golden_row{^^::fixy::tags::trust::Tested, 161},
    golden_row{^^::fixy::tags::trust::Unverified, 162},
    golden_row{^^::fixy::tags::trust::Assumed, 163},
    golden_row{^^::fixy::tags::trust::External, 164},
    golden_row{^^::fixy::tags::access::RW, 165},
    golden_row{^^::fixy::tags::access::RO, 166},
    golden_row{^^::fixy::tags::access::WO, 167},
    golden_row{^^::fixy::tags::access::W1C, 168},
    golden_row{^^::fixy::tags::access::W1S, 169},
    golden_row{^^::fixy::tags::access::WriteOnce, 170},
    golden_row{^^::fixy::tags::access::AppendOnly, 171},
    golden_row{^^::fixy::tags::access::Unique, 172},
    golden_row{^^::fixy::tags::access::AutoIncrement, 173},
    golden_row{^^::fixy::tags::access::Deprecated, 174},
    golden_row{^^::fixy::tags::version::V, 175},
    golden_row{^^::fixy::tags::vessel_trust::FromPytorch, 176},
    golden_row{^^::fixy::tags::secret_policy::secret_policy_base, 177},
    golden_row{^^::fixy::tags::secret_policy::AuditedLogging, 178},
    golden_row{^^::fixy::tags::secret_policy::WireSerialize, 179},
    golden_row{^^::fixy::tags::secret_policy::HashForCompare, 180},
    golden_row{^^::fixy::tags::secret_policy::LengthOnly, 181},
    golden_row{^^::fixy::tags::secret_policy::UserDisplay, 182},
    golden_row{^^::fixy::tags::secret_policy::AuthorizedReplay, 183},
    golden_row{^^::fixy::IsPositive, 300},
    golden_row{^^::fixy::IsNonNegative, 301},
    golden_row{^^::fixy::IsNonZero, 302},
    golden_row{^^::fixy::IsZero, 303},
    golden_row{^^::fixy::IsNonNull, 304},
    golden_row{^^::fixy::IsPowerOfTwo, 305},
    golden_row{^^::fixy::IsNonEmpty, 306},
    golden_row{^^::fixy::Aligned, 307},
    golden_row{^^::fixy::InRange, 308},
    golden_row{^^::fixy::BoundedAbove, 309},
    golden_row{^^::fixy::LengthGe, 310},
    golden_row{^^::fixy::ExactSize, 311},
    golden_row{^^::fixy::BoundedBelow, 312},
    golden_row{^^::fixy::DivisibleBy, 313},
    golden_row{^^::fixy::refined_algebra::AllOf, 314},
    golden_row{^^::fixy::refined_algebra::AnyOf, 315},
    golden_row{^^::fixy::refined_algebra::Negate, 316},
    golden_row{^^::fixy::refined_algebra::Implies, 317},
};

// True when the roster has as many rows as the golden table, and each row
// of the table has its number in the roster.
consteval bool keeps_each_golden_number() {
    if (golden.size() != fed::federated_identity_family.roster_size) return false;
    for (const golden_row& row : golden) {
        if (fed::federated_number_of(row.entity) != fed::federation_number_base + row.offset) return false;
    }
    return true;
}
static_assert(keeps_each_golden_number());

// The federated row hash.  Two spellings of one row and two orders of one
// set of tags give one hash, inside a wrapper too.  A rename of a numbered
// class gives one hash.  The key with the toolchain folds the tag of the
// toolchain over the hash.
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;
using Effect = eff::Effect;
using FromDb = ::fixy::tags::source::FromDb;
using Verified = ::fixy::tags::trust::Verified;
using AllocIo = eff::Row<Effect::Alloc, Effect::IO>;
using IoAllocIo = eff::Row<Effect::IO, Effect::Alloc, Effect::IO>;

namespace before_rename {
struct[[= ::foundation::reflect::stable_number{7}]] Payload {};
}  // namespace before_rename

namespace after_rename {
struct[[= ::foundation::reflect::stable_number{7}]] Moved {};
}  // namespace after_rename

static_assert(fed::federated_form_of(^^IoAllocIo) == std::meta::dealias(^^AllocIo));
static_assert(fed::federated_form_of(^^eff::Computation<IoAllocIo, int> const*)
              == ^^eff::Computation<AllocIo, int> const*);
static_assert(fed::federated_form_of(^^eff::Computation<AllocIo, int>) == ^^eff::Computation<AllocIo, int>);

static_assert(fed::federated_row_hash_v<AllocIo> == fed::federated_row_hash_v<IoAllocIo>);
static_assert(fed::federated_row_hash_v<eff::Computation<AllocIo, int>>
              == fed::federated_row_hash_v<eff::Computation<IoAllocIo, int>>);
static_assert(fed::federated_row_hash_v<perm::PermSet<FromUser, FromDb, Verified>>
              == fed::federated_row_hash_v<perm::PermSet<Verified, FromUser, FromDb>>);
static_assert(fed::federated_row_hash_v<eff::Computation<eff::Row<>, perm::PermSet<FromDb, FromUser>>>
              == fed::federated_row_hash_v<eff::Computation<eff::Row<>, perm::PermSet<FromUser, FromDb>>>);
static_assert(fed::federated_row_hash_v<before_rename::Payload> == fed::federated_row_hash_v<after_rename::Moved>);

static_assert(fed::federated_row_hash_v<eff::Row<Effect::Alloc>> != fed::federated_row_hash_v<eff::Row<Effect::IO>>);
static_assert(fed::federated_row_hash_v<eff::Row<Effect::Alloc>> != fed::federated_row_hash_v<eff::Row<>>);
static_assert(fed::federated_row_hash_v<perm::PermSet<FromUser>>
              != fed::federated_row_hash_v<perm::PermSet<FromUser, FromDb>>);
static_assert(fed::federated_row_hash_v<eff::Computation<eff::Row<>, int>>
              != fed::federated_row_hash_v<eff::Computation<eff::Row<>, double>>);

static_assert(fed::federation_key_with_toolchain_v<AllocIo>
              == ::foundation::reflect::combine_ids(::foundation::diag::federation_toolchain_tag(),
                                                    fed::federated_row_hash_v<AllocIo>));
static_assert(fed::federation_key_with_toolchain_v<AllocIo> == fed::federation_key_with_toolchain_v<IoAllocIo>);
static_assert(fed::federation_key_with_toolchain_v<AllocIo> != fed::federated_row_hash_v<AllocIo>);

// The golden words of the federated row hash.  The hash reads numbers, the
// codes of the fundamental types and the values of the effects, so a change
// of a word is a change of the key that each peer reads.
static_assert(fed::federated_row_hash_v<eff::Row<>> == 0x5f14779fbc5f8cc8ULL);
static_assert(fed::federated_row_hash_v<AllocIo> == 0x3431b6495b2f6e2eULL);
static_assert(fed::federated_row_hash_v<eff::Computation<AllocIo, int>> == 0x423ca0267781aeccULL);
static_assert(fed::federated_row_hash_v<perm::PermSet<FromUser, FromDb, Verified>> == 0xc6cb7a1cd9b5898eULL);
static_assert(fed::federated_row_hash_v<::fixy::Refined<::fixy::positive, int>> == 0x493b77b6e086e380ULL);

}  // namespace test_federated_numbers_types

int main() {
    ::fixy::check::pass(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}, "test_federated_numbers: OK\n");
    return 0;
}

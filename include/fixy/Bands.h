#pragma once

// The consumed band wrappers, as spellings over Graded.  A band pins one
// tier of a chain lattice in the type of a value: DetSafe<Pure, T> is
// the Absolute carrier over DetSafeLattice::At<Pure>.  The grade is the
// pinned singleton, so the carrier costs sizeof(T) and the tier is read
// from the type alone.
//
// A band gives only what a consumer calls: the carrier's own peek and
// consume, the construction door, the admission query satisfies_v, the
// tier query, and relax.
//
// On the outer chain the substrate's weaken moves up, which would let a
// value claim a tier that its source did not earn.  The grade of a band
// is a one-element lattice, so weaken cannot change the tier at all.
// The one operation that changes the tier is relax, which rebinds the
// type and moves down the chain only.
//
// A band's tier is a claim about the bytes, and nothing checks it: a
// DetSafe<Pure, T> says a deterministic source produced the value.  So a
// band is built through one named door, mint_band<Band>(value), and a
// search for mint_band< lists every site that asserts a tier.  The
// substrate refuses the braces Band{value, {}} and a default value,
// because both would pair a value with the tier and name no authority.
// Each band names BandDoor as its door, the fourth argument of Graded.  So
// the keyed constructor of the substrate takes only the key of BandDoor,
// and only the members of BandDoor make one.  Those members are private,
// and they serve the doors of this header alone.  A file outside the base
// cannot build a band through a grade_key of a class of its own.  The mint
// of a band whose tier a gate reads takes a key as well, and the section of
// the keys below gives the rule.
//
// RecipeSpec is not a band.  It carries both numerical axes at run time,
// so the grade is stored beside the value and the caller decides
// admission with admits().  Its door is mint_recipe_spec.  On each axis
// up is the stronger claim.  The stored grade is the order dual, and the
// weaken() and compose() of the substrate can only relax a claim.
//
// Two bands pin a partial order rather than a chain.  ScopedFence's
// scopes form two trunks that meet only at the ends, so two scopes on
// different trunks are incomparable and neither satisfies the other.
// Vendor's named backends sit side by side between None and Portable, so
// two different named backends are incomparable in the same way.
// Nothing in the generic surface below changes for them: every operation
// here is written in terms of the outer lattice's leq alone, and leq is
// defined on a partial order.  satisfies_v answers no for an
// incomparable pair, and relax rejects one, so a cross-trunk move is a
// substitution failure by the same clause that rejects a move up.

#include <foundation/algebra/Graded.h>
#include <foundation/algebra/Modality.h>
#include <foundation/algebra/lattices/AllocClassLattice.h>
#include <foundation/algebra/lattices/ChainLattice.h>
#include <foundation/algebra/lattices/CipherTierLattice.h>
#include <foundation/algebra/lattices/ConfLattice.h>
#include <foundation/algebra/lattices/DetSafeLattice.h>
#include <foundation/algebra/lattices/DualLattice.h>
#include <foundation/algebra/lattices/HotPathLattice.h>
#include <foundation/algebra/lattices/LifetimeLattice.h>
#include <foundation/algebra/lattices/MemoryScopeLattice.h>
#include <foundation/algebra/lattices/PageBackingLattice.h>
#include <foundation/algebra/lattices/ProductLattice.h>
#include <foundation/algebra/lattices/RecipeFamilyLattice.h>
#include <foundation/algebra/lattices/ResidencyHeatLattice.h>
#include <foundation/algebra/lattices/ToleranceLattice.h>
#include <foundation/algebra/lattices/VendorLattice.h>
#include <foundation/algebra/lattices/WaitLattice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/reflect/ReflectionList.h>

#include <array>
#include <concepts>
#include <cstddef>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy {

// The enum of the tiers of each band, under the name that the band uses.
using DetSafeTier_v = ::foundation::algebra::lattices::DetSafeTier;
using AllocClassTag_v = ::foundation::algebra::lattices::AllocClassTag;
using PageBackingTag_v = ::foundation::algebra::lattices::PageBackingTag;
using HotPathTier_v = ::foundation::algebra::lattices::HotPathTier;
using CipherTierTag_v = ::foundation::algebra::lattices::CipherTierTag;
using WaitStrategy_v = ::foundation::algebra::lattices::WaitStrategy;
using Lifetime_v = ::foundation::algebra::lattices::Lifetime;
using MemoryScope_v = ::foundation::algebra::lattices::MemoryScope;
using VendorBackend_v = ::foundation::algebra::lattices::VendorBackend;
using ResidencyHeatTag_v = ::foundation::algebra::lattices::ResidencyHeatTag;
using ::foundation::algebra::lattices::RecipeFamily;
using ::foundation::algebra::lattices::Tolerance;

using ::foundation::algebra::lattices::AllocClassLattice;
using ::foundation::algebra::lattices::CipherTierLattice;
using ::foundation::algebra::lattices::DetSafeLattice;
using ::foundation::algebra::lattices::HotPathLattice;
using ::foundation::algebra::lattices::LifetimeLattice;
using ::foundation::algebra::lattices::MemoryScopeLattice;
using ::foundation::algebra::lattices::PageBackingLattice;
using ::foundation::algebra::lattices::RecipeFamilyLattice;
using ::foundation::algebra::lattices::ResidencyHeatLattice;
using ::foundation::algebra::lattices::ToleranceLattice;
using ::foundation::algebra::lattices::VendorLattice;
using ::foundation::algebra::lattices::WaitLattice;

// ── The generic band surface ────────────────────────────────────────
//
// Written once over every Graded<Absolute, L::At<v>, T, BandDoor>.  A
// per-band detector, tier query or relax would repeat the same five lines
// for every band, so none exists.

// The door of each band and of RecipeSpec.  Its definition stands after the
// mints that it serves are declared.
class BandDoor;

// A pinned grade: the At<v> of a lattice over a scoped enum, whose outer
// order puts the stronger claim higher.  relax moves a band down, and
// satisfies_v admits a band at or above a requirement.  The two
// directions are sound only for that orientation.  A pinned grade of an
// outer lattice that states another orientation, or none, is not a band.
template <typename L>
concept IsPinnedGrade = requires {
    typename L::outer_lattice;
    typename L::pinned_type;
    typename L::element_type;
    requires std::is_scoped_enum_v<typename L::pinned_type>;
    requires std::same_as<std::remove_const_t<decltype(L::pinned)>, typename L::pinned_type>;
    requires std::is_empty_v<typename L::element_type>;
    requires ::foundation::algebra::claim_orientation_t<typename L::outer_lattice>::value
                 == ::foundation::algebra::ClaimOrientation::stronger_is_higher;
};

// A band: the Absolute carrier over a pinned grade, with BandDoor as its
// door.  A Graded over a pinned grade with no door admits the key of each
// authority, so it is no band, and no gate reads its tier.  Top-level cv
// and reference are stripped, as every recognition trait in the project
// does.
template <typename B>
concept IsBand = ::foundation::algebra::IsGraded<B>
              && (std::remove_cvref_t<B>::modality == ::foundation::algebra::ModalityKind::Absolute)
              && IsPinnedGrade<typename std::remove_cvref_t<B>::lattice_type>
              && std::same_as<typename std::remove_cvref_t<B>::door_type, BandDoor>;

template <typename B>
inline constexpr bool is_band_v = IsBand<B>;

// The band over one outer lattice.  One query serves each band:
// is_band_of_v<DetSafeLattice, B> asks whether B is a DetSafe band.
template <typename L, typename B>
concept IsBandOf = IsBand<B> && std::same_as<typename std::remove_cvref_t<B>::lattice_type::outer_lattice, L>;

template <typename L, typename B>
inline constexpr bool is_band_of_v = IsBandOf<L, B>;

template <IsBand B>
using band_value_t = typename std::remove_cvref_t<B>::value_type;

template <IsBand B>
using band_lattice_t = typename std::remove_cvref_t<B>::lattice_type::outer_lattice;

template <IsBand B>
using band_tier_t = typename std::remove_cvref_t<B>::lattice_type::pinned_type;

// The tier a band pins, read from the type.
template <IsBand B>
inline constexpr band_tier_t<B> band_tier_v = std::remove_cvref_t<B>::lattice_type::pinned;

// The same tier, read from a value.  The argument is read for its type
// alone.
template <IsBand B>
[[nodiscard]] constexpr band_tier_t<B> tier_of(B const&) noexcept {
    return band_tier_v<B>;
}

// The band that pins another tier of the same outer lattice.
template <typename B, auto NewTier>
    requires IsBand<B> && std::same_as<decltype(NewTier), band_tier_t<B>>
using rebind_band_t =
    ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute,
                                  typename band_lattice_t<B>::template At<NewTier>, band_value_t<B>, BandDoor>;

// The admission query.  A band at tier t satisfies a consumer that
// requires r exactly when r sits at or below t in the outer chain, so a
// stronger provider serves a weaker requirement and never the reverse.
template <typename B, auto Required>
    requires IsBand<B> && std::same_as<decltype(Required), band_tier_t<B>>
inline constexpr bool satisfies_v = band_lattice_t<B>::leq(Required, band_tier_v<B>);

// A band spelled exactly, with no cv or reference.
template <typename B>
concept ExactBand = IsBand<B> && std::same_as<B, std::remove_cvref_t<B>>;

// ── The keys of the bands that a gate reads ─────────────────────────
//
// A gate reads the tier of four bands as evidence: ClaimsReplay of
// fixy/Collision.h reads DetSafe, ClaimsNoAllocation reads AllocClass,
// ClaimsUserSpaceWait reads Wait, and LifetimePinnedRegion of
// crucible/Cipher.h reads OpaqueLifetime.  The tier Huge of PageBacking is a
// fact that the census of a span measured, which a pool of huge pages reads.
// A tier above the bottom of such a band is a claim that the gate trusts
// and no check proves.  So the mint of such a band takes the key of its
// lattice first, as mint_band<det_safe::Pure<T>>(key, value).
//
// A key comes from two doors.  A door that computes a value whose claim
// holds takes its key from a grant: DetSafeKeyGrant<Grant> or
// AllocClassKeyGrant<Grant>.  This header declares each grant template and
// defines none.  Each header of such a door holds one specialization with its
// own grant tag, whose private member make_ names the doors of that header as
// its friends.  A home owner row of utils/rule-table.txt names the headers
// that hold a specialization, so a specialization in another file is a
// finding of the rule home.  A test takes its key from a context that owns
// Test (mint_det_safe_key(ctx) and the four others), and only the testing
// door of foundation/effects/Effect.h makes such a context.
//
// The bottom tier of the chain satisfies only the requirement that each
// band of the lattice satisfies.  It claims nothing that a band with no key
// could not claim, so its mint takes no key.  A refusal there would block
// correct code, such as a store that waits with a block.
//
// A key is an empty class with a private default constructor and a private
// copy constructor, both user-provided, and a deleted copy assignment.  So
// no bit copy and no lifetime start over bytes builds a key, and a key that
// a caller keeps in a variable passes to no mint.  A key is empty, and a
// mint inlines, so a key costs no instruction.

class DetSafeKey;
class AllocClassKey;
class WaitKey;
class OpaqueLifetimeKey;
class PageBackingKey;

// The grants of the keys of the doors that compute a value whose claim holds
// (above).  No definition: each header of such a door holds one
// specialization, which a home owner row names.
template <class Grant>
struct DetSafeKeyGrant;
template <class Grant>
struct AllocClassKeyGrant;

// A context of a test: it owns Test, which only the testing door of
// foundation/effects/Effect.h gives.
template <class Ctx>
concept CtxMintsTestBandKey = ::foundation::effects::IsCtx<Ctx>
                           && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>;

template <class Ctx>
    requires CtxMintsTestBandKey<Ctx>
[[nodiscard]] constexpr DetSafeKey mint_det_safe_key(Ctx const& ctx) noexcept;
template <class Ctx>
    requires CtxMintsTestBandKey<Ctx>
[[nodiscard]] constexpr AllocClassKey mint_alloc_class_key(Ctx const& ctx) noexcept;
template <class Ctx>
    requires CtxMintsTestBandKey<Ctx>
[[nodiscard]] constexpr WaitKey mint_wait_key(Ctx const& ctx) noexcept;
template <class Ctx>
    requires CtxMintsTestBandKey<Ctx>
[[nodiscard]] constexpr OpaqueLifetimeKey mint_opaque_lifetime_key(Ctx const& ctx) noexcept;
template <class Ctx>
    requires CtxMintsTestBandKey<Ctx>
[[nodiscard]] constexpr PageBackingKey mint_page_backing_key(Ctx const& ctx) noexcept;

// The key of a DetSafe band above NonDeterministicSyscall.
class [[nodiscard]] DetSafeKey final {
    template <class Grant>
    friend struct DetSafeKeyGrant;
    template <class Ctx>
        requires CtxMintsTestBandKey<Ctx>
    friend constexpr DetSafeKey mint_det_safe_key(Ctx const& ctx) noexcept;

    constexpr DetSafeKey() noexcept {}
    constexpr DetSafeKey(DetSafeKey const&) noexcept {}

public:
    DetSafeKey&
    operator=(DetSafeKey const&) = delete("a key of a band serves one call: make the key in the call of mint_band");
};

// The key of an AllocClass band above HugePage.
class [[nodiscard]] AllocClassKey final {
    template <class Grant>
    friend struct AllocClassKeyGrant;
    template <class Ctx>
        requires CtxMintsTestBandKey<Ctx>
    friend constexpr AllocClassKey mint_alloc_class_key(Ctx const& ctx) noexcept;

    constexpr AllocClassKey() noexcept {}
    constexpr AllocClassKey(AllocClassKey const&) noexcept {}

public:
    AllocClassKey&
    operator=(AllocClassKey const&) = delete("a key of a band serves one call: make the key in the call of mint_band");
};

// The key of a Wait band above Block.  No door of the tree computes such a
// value, so only a test makes the key.
class [[nodiscard]] WaitKey final {
    template <class Ctx>
        requires CtxMintsTestBandKey<Ctx>
    friend constexpr WaitKey mint_wait_key(Ctx const& ctx) noexcept;

    constexpr WaitKey() noexcept {}
    constexpr WaitKey(WaitKey const&) noexcept {}

public:
    WaitKey&
    operator=(WaitKey const&) = delete("a key of a band serves one call: make the key in the call of mint_band");
};

// The key of an OpaqueLifetime band above PER_REQUEST.  No door of the tree
// computes such a value, so only a test makes the key.
class [[nodiscard]] OpaqueLifetimeKey final {
    template <class Ctx>
        requires CtxMintsTestBandKey<Ctx>
    friend constexpr OpaqueLifetimeKey mint_opaque_lifetime_key(Ctx const& ctx) noexcept;

    constexpr OpaqueLifetimeKey() noexcept {}
    constexpr OpaqueLifetimeKey(OpaqueLifetimeKey const&) noexcept {}

public:
    OpaqueLifetimeKey& operator=(OpaqueLifetimeKey const&) =
        delete("a key of a band serves one call: make the key in the call of mint_band");
};

// The door of the admission of a span of huge pages.  Its one definition is
// in fixy/concurrent/HugePageBroker.h, beside the census of the span, and a
// home row names that header.
class PageBackingKeyDoor;

// The key of a PageBacking band above Base: the door above, which admits a
// span only when the census of its own range holds each unit huge, or a
// test.
class [[nodiscard]] PageBackingKey final {
    friend class PageBackingKeyDoor;
    template <class Ctx>
        requires CtxMintsTestBandKey<Ctx>
    friend constexpr PageBackingKey mint_page_backing_key(Ctx const& ctx) noexcept;

    constexpr PageBackingKey() noexcept {}
    constexpr PageBackingKey(PageBackingKey const&) noexcept {}

public:
    PageBackingKey&
    operator=(PageBackingKey const&) = delete("a key of a band serves one call: make the key in the call of mint_band");
};

// The test door of each key.
template <class Ctx>
    requires CtxMintsTestBandKey<Ctx>
[[nodiscard]] constexpr DetSafeKey mint_det_safe_key(Ctx const& /*ctx*/) noexcept {
    return DetSafeKey{};
}
template <class Ctx>
    requires CtxMintsTestBandKey<Ctx>
[[nodiscard]] constexpr AllocClassKey mint_alloc_class_key(Ctx const& /*ctx*/) noexcept {
    return AllocClassKey{};
}
template <class Ctx>
    requires CtxMintsTestBandKey<Ctx>
[[nodiscard]] constexpr WaitKey mint_wait_key(Ctx const& /*ctx*/) noexcept {
    return WaitKey{};
}
template <class Ctx>
    requires CtxMintsTestBandKey<Ctx>
[[nodiscard]] constexpr OpaqueLifetimeKey mint_opaque_lifetime_key(Ctx const& /*ctx*/) noexcept {
    return OpaqueLifetimeKey{};
}
template <class Ctx>
    requires CtxMintsTestBandKey<Ctx>
[[nodiscard]] constexpr PageBackingKey mint_page_backing_key(Ctx const& /*ctx*/) noexcept {
    return PageBackingKey{};
}

// The key that the mint of a band takes, or void for a band of a lattice
// that no gate reads.
template <IsBand B>
using band_key_t = std::conditional_t<
    IsBandOf<DetSafeLattice, B>, DetSafeKey,
    std::conditional_t<IsBandOf<AllocClassLattice, B>, AllocClassKey,
                       std::conditional_t<IsBandOf<WaitLattice, B>, WaitKey,
                                          std::conditional_t<IsBandOf<LifetimeLattice, B>, OpaqueLifetimeKey,
                                                             std::conditional_t<IsBandOf<PageBackingLattice, B>,
                                                                                PageBackingKey, void>>>>>;

// A band whose tier a gate reads as evidence: a band of a lattice with a
// key, at a tier above the bottom of its chain.
template <typename B>
concept EvidenceBand = ExactBand<B> && (!std::is_void_v<band_key_t<B>>)
                    && (!band_lattice_t<B>::leq(band_tier_v<B>, band_lattice_t<B>::bottom()));

// ── RecipeSpec ──────────────────────────────────────────────────────
//
// A value paired with the numerical strategy it was produced under: a
// tolerance tier and a reduction family, both carried at run time.  The
// tiers form a chain.  The families do not: two named families are
// incomparable siblings under a wildcard that stands for all of them.
//
// A tighter tier and a wider family are the stronger claims, and the
// grade is the product of the two order duals.  weaken() moves toward
// RELAXED and None, and compose() gives the looser tier and the common
// family.  RecipeSpec names BandDoor as its door, as a band does.

using RecipeSpecLattice =
    ::foundation::algebra::lattices::ProductLattice<::foundation::algebra::lattices::DualLattice<ToleranceLattice>,
                                                    ::foundation::algebra::lattices::DualLattice<RecipeFamilyLattice>>;

template <class T>
using RecipeSpec =
    ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute, RecipeSpecLattice, T, BandDoor>;

// A payload a RecipeSpec can hold: an object that moves into the carrier.
template <class T>
concept RecipeSpecPayload = std::is_object_v<T> && std::move_constructible<T>;

// ── The door of the bands ───────────────────────────────────────────

// The door that builds each band and each RecipeSpec.  Its one member is
// private, and the mints of this header are its friends.  So only those
// mints pair a value with a tier, and a search for them lists each site
// that asserts one.
class BandDoor final {
    // No code makes an object of the door.  The constructors are private
    // and user-provided, so no bit copy and no lifetime start over bytes
    // builds one either.
    constexpr BandDoor() noexcept {}
    constexpr BandDoor(BandDoor const&) noexcept {}

public:
    BandDoor& operator=(BandDoor const&) = delete("BandDoor has no object: its static member builds a band");

private:
    // Builds the value at the grade that the type pins, or at the stated
    // grade of a RecipeSpec.
    template <class G>
    [[nodiscard]] static constexpr G
    open_(typename G::value_type&& held,
          typename G::grade_type grade) noexcept(std::is_nothrow_move_constructible_v<typename G::value_type>) {
        return G{::foundation::algebra::grade_key<BandDoor>{}, std::move(held), grade};
    }

    template <ExactBand B>
        requires(!EvidenceBand<B>)
    friend constexpr B mint_band(band_value_t<B> value) noexcept(std::is_nothrow_move_constructible_v<band_value_t<B>>);

    template <ExactBand B>
        requires EvidenceBand<B>
    friend constexpr B mint_band(band_key_t<B>,
                                 band_value_t<B> value) noexcept(std::is_nothrow_move_constructible_v<band_value_t<B>>);

    template <auto WeakerTier, IsBand B>
        requires std::same_as<decltype(WeakerTier), band_tier_t<B>>
              && (band_lattice_t<B>::leq(WeakerTier, band_tier_v<B>)) && (!std::is_lvalue_reference_v<B>)
    friend constexpr rebind_band_t<B, WeakerTier>
    relax(B&& band) noexcept(std::is_nothrow_move_constructible_v<band_value_t<B>>);

    template <RecipeSpecPayload T>
    friend constexpr RecipeSpec<T>
    mint_recipe_spec(T value, Tolerance tier, RecipeFamily family) noexcept(std::is_nothrow_move_constructible_v<T>);
};

// The door through which a value takes a band's tier.  B names the band
// exactly, so the tier a site asserts is spelled at that site.  A band
// whose tier a gate reads takes the form with a key below.
template <ExactBand B>
    requires(!EvidenceBand<B>)
[[nodiscard]] constexpr B
mint_band(band_value_t<B> value) noexcept(std::is_nothrow_move_constructible_v<band_value_t<B>>) {
    return BandDoor::open_<B>(std::move(value), {});
}

// The door of a band whose tier a gate reads as evidence.  The key of its
// lattice comes first, from a call of its door in the same expression.
template <ExactBand B>
    requires EvidenceBand<B>
[[nodiscard]] constexpr B
mint_band(band_key_t<B>, band_value_t<B> value) noexcept(std::is_nothrow_move_constructible_v<band_value_t<B>>) {
    return BandDoor::open_<B>(std::move(value), {});
}

// A band whose tier a gate reads takes the key of its lattice.  The deleted
// twin gives the reason.
template <ExactBand B>
    requires EvidenceBand<B>
B mint_band(band_value_t<B> value) =
    delete("a gate reads the tier of this band as evidence, so its mint takes the key of its lattice first.  Only "
           "the grant of a door that computes the value, or a test context, makes a key: take the band from such a "
           "door, relax a stronger band, or mint the bottom tier, which claims nothing");

// relax moves a value down the chain and never up.  The requires clause
// is the whole gate: a target above the pinned tier is a substitution
// failure at the call site.  The const& form copies and so asks for a
// copy-constructible payload, which moves the failure for a move-only T
// out to overload resolution; the rvalue form moves.  The source band is
// the evidence of the weaker tier, so relax takes no key of its own.
template <auto WeakerTier, IsBand B>
    requires std::same_as<decltype(WeakerTier), band_tier_t<B>> && (band_lattice_t<B>::leq(WeakerTier, band_tier_v<B>))
          && std::copy_constructible<band_value_t<B>>
[[nodiscard]] constexpr rebind_band_t<B, WeakerTier>
relax(B const& band) noexcept(std::is_nothrow_copy_constructible_v<band_value_t<B>>
                              && std::is_nothrow_move_constructible_v<band_value_t<B>>) {
    return relax<WeakerTier>(B{band});
}

template <auto WeakerTier, IsBand B>
    requires std::same_as<decltype(WeakerTier), band_tier_t<B>> && (band_lattice_t<B>::leq(WeakerTier, band_tier_v<B>))
          && (!std::is_lvalue_reference_v<B>)
[[nodiscard]] constexpr rebind_band_t<B, WeakerTier>
relax(B&& band) noexcept(std::is_nothrow_move_constructible_v<band_value_t<B>>) {
    return BandDoor::open_<rebind_band_t<B, WeakerTier>>(std::move(band).consume(), {});
}

// ── The bands ───────────────────────────────────────────────────────

// How deterministic the source of the bytes is.  Stronger replay-safety
// is higher.
template <DetSafeTier_v Tier, class T>
using DetSafe =
    ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute, DetSafeLattice::At<Tier>, T, BandDoor>;

// Which allocation strategy produced the storage.  Cheaper is higher.
template <AllocClassTag_v Tag, class T>
using AllocClass = ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute,
                                                 AllocClassLattice::At<Tag>, T, BandDoor>;

// The pages that back the storage: base pages, or a huge page for each unit
// as the census of the span measured.  Huge pages are higher.
template <PageBackingTag_v Tag, class T>
using PageBacking = ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute,
                                                  PageBackingLattice::At<Tag>, T, BandDoor>;

// Where the persisted bytes live.  Faster recovery is higher.
template <CipherTierTag_v Tier, class T>
using CipherTier = ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute,
                                                 CipherTierLattice::At<Tier>, T, BandDoor>;

// How the producer waited for a cross-thread event.  Cheaper is higher.
template <WaitStrategy_v Strategy, class T>
using Wait = ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute, WaitLattice::At<Strategy>, T,
                                           BandDoor>;

// How far the computation can deviate from an exact result.  Tighter is
// higher.  There is no deduction from a value: every site names the
// tier, or it would acquire one it never stated.
template <Tolerance T_at, class T>
using NumericalTier = ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute,
                                                    ToleranceLattice::At<T_at>, T, BandDoor>;

// The lifetime the value was produced under.  The wider scope is
// higher: a fleet-scoped value is available inside any single request.
// relax narrows the scope; nothing widens it, because a request-scoped
// value dies with the request.
template <Lifetime_v Scope, class T>
using OpaqueLifetime = ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute,
                                                     LifetimeLattice::At<Scope>, T, BandDoor>;

// The memory-visibility scope a publication was released under.  The
// scopes form a partial order over two trunks that meet only at the
// ends: Warp ⊑ Cta ⊑ Cluster ⊑ Gpu on the accelerator side, Inner ⊑
// Outer on the ARM shareability side, with a shared bottom Thread and a
// shared top System.  Scopes on different trunks are incomparable — a
// block scope has no ordering relation to an inner-shareable domain, so
// neither one satisfies the other.
//
// S is the scope the fence publishes at.  Wider visibility is higher, so
// a consumer requirement R is met when S subsumes R, and a device-wide
// fence meets a block-scope requirement while a block-scope fence does
// not meet a device-wide one.
//
// relax narrows the scope, and is sound because a wider fence really does
// publish at every narrower scope it dominates: a device-wide fence has
// already made the writes visible at block scope, so re-labelling narrows
// where the value is offered and never overstates what the fence covered.
// Relaxing up, or across to an incomparable trunk, is a compile error.
// It would assert the value is visible to observers the fence never
// reached.
template <MemoryScope_v S, class T>
using ScopedFence = ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute,
                                                  MemoryScopeLattice::At<S>, T, BandDoor>;

// The backend that produced the value.  The order is partial: None is the
// bottom, Portable is the top, and the named backends between them are
// incomparable.  A portable value runs wherever a named one does, so
// Portable satisfies every requirement.  A named backend satisfies only
// itself and None, and two different named backends satisfy neither.
// relax narrows toward None.  A move up to Portable, or across to another
// named backend, is a compile error, because it would claim that the
// value runs on hardware its producer never built for.
template <VendorBackend_v Backend, class T>
using Vendor = ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute, VendorLattice::At<Backend>,
                                             T, BandDoor>;

// The cache level that holds the working set of the value.  Nearer the
// core is higher.  A Hot value serves a Warm requirement, because
// evicting it outward is always possible.  A Cold value does not serve a
// Hot one, because the consumer would pay a miss it did not budget for.
template <ResidencyHeatTag_v Tier, class T>
using ResidencyHeat = ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute,
                                                    ResidencyHeatLattice::At<Tier>, T, BandDoor>;

namespace det_safe {
template <typename T>
using Pure = DetSafe<DetSafeTier_v::Pure, T>;
template <typename T>
using PhiloxRng = DetSafe<DetSafeTier_v::PhiloxRng, T>;
template <typename T>
using MonoClock = DetSafe<DetSafeTier_v::MonotonicClockRead, T>;
template <typename T>
using WallClock = DetSafe<DetSafeTier_v::WallClockRead, T>;
template <typename T>
using EntropyRead = DetSafe<DetSafeTier_v::EntropyRead, T>;
template <typename T>
using FsMtime = DetSafe<DetSafeTier_v::FilesystemMtime, T>;
template <typename T>
using NDS = DetSafe<DetSafeTier_v::NonDeterministicSyscall, T>;
}  // namespace det_safe

namespace alloc_class {
template <typename T>
using Stack = AllocClass<AllocClassTag_v::Stack, T>;
template <typename T>
using Pool = AllocClass<AllocClassTag_v::Pool, T>;
template <typename T>
using Arena = AllocClass<AllocClassTag_v::Arena, T>;
template <typename T>
using Heap = AllocClass<AllocClassTag_v::Heap, T>;
template <typename T>
using Mmap = AllocClass<AllocClassTag_v::Mmap, T>;
template <typename T>
using HugePage = AllocClass<AllocClassTag_v::HugePage, T>;
}  // namespace alloc_class

namespace page_backing {
template <typename T>
using Base = PageBacking<PageBackingTag_v::Base, T>;
template <typename T>
using Huge = PageBacking<PageBackingTag_v::Huge, T>;
}  // namespace page_backing

namespace cipher_tier {
template <typename T>
using Hot = CipherTier<CipherTierTag_v::Hot, T>;
template <typename T>
using Warm = CipherTier<CipherTierTag_v::Warm, T>;
template <typename T>
using Cold = CipherTier<CipherTierTag_v::Cold, T>;
}  // namespace cipher_tier

namespace wait {
template <typename T>
using SpinPause = Wait<WaitStrategy_v::SpinPause, T>;
template <typename T>
using BoundedSpin = Wait<WaitStrategy_v::BoundedSpin, T>;
template <typename T>
using UmwaitC01 = Wait<WaitStrategy_v::UmwaitC01, T>;
template <typename T>
using AcquireWait = Wait<WaitStrategy_v::AcquireWait, T>;
template <typename T>
using Park = Wait<WaitStrategy_v::Park, T>;
template <typename T>
using Block = Wait<WaitStrategy_v::Block, T>;
}  // namespace wait

namespace numerical_tier {
template <typename T>
using Relaxed = NumericalTier<Tolerance::RELAXED, T>;
template <typename T>
using Int8 = NumericalTier<Tolerance::ULP_INT8, T>;
template <typename T>
using Fp8 = NumericalTier<Tolerance::ULP_FP8, T>;
template <typename T>
using Fp16 = NumericalTier<Tolerance::ULP_FP16, T>;
template <typename T>
using Fp32 = NumericalTier<Tolerance::ULP_FP32, T>;
template <typename T>
using Fp64 = NumericalTier<Tolerance::ULP_FP64, T>;
template <typename T>
using Bitexact = NumericalTier<Tolerance::BITEXACT, T>;
}  // namespace numerical_tier

namespace opaque_lifetime {
template <typename T>
using PerRequest = OpaqueLifetime<Lifetime_v::PER_REQUEST, T>;
template <typename T>
using PerProgram = OpaqueLifetime<Lifetime_v::PER_PROGRAM, T>;
template <typename T>
using PerFleet = OpaqueLifetime<Lifetime_v::PER_FLEET, T>;
}  // namespace opaque_lifetime

namespace scoped_fence {
template <typename T>
using Thread = ScopedFence<MemoryScope_v::Thread, T>;
template <typename T>
using Warp = ScopedFence<MemoryScope_v::Warp, T>;
template <typename T>
using Cta = ScopedFence<MemoryScope_v::Cta, T>;
template <typename T>
using Cluster = ScopedFence<MemoryScope_v::Cluster, T>;
template <typename T>
using Gpu = ScopedFence<MemoryScope_v::Gpu, T>;
template <typename T>
using Inner = ScopedFence<MemoryScope_v::Inner, T>;
template <typename T>
using Outer = ScopedFence<MemoryScope_v::Outer, T>;
template <typename T>
using System = ScopedFence<MemoryScope_v::System, T>;
}  // namespace scoped_fence

namespace vendor {
template <typename T>
using None = Vendor<VendorBackend_v::None, T>;
template <typename T>
using Cpu = Vendor<VendorBackend_v::CPU, T>;
template <typename T>
using Nv = Vendor<VendorBackend_v::NV, T>;
template <typename T>
using Amd = Vendor<VendorBackend_v::AMD, T>;
template <typename T>
using Tpu = Vendor<VendorBackend_v::TPU, T>;
template <typename T>
using Trn = Vendor<VendorBackend_v::TRN, T>;
template <typename T>
using Cer = Vendor<VendorBackend_v::CER, T>;
template <typename T>
using Portable = Vendor<VendorBackend_v::Portable, T>;
}  // namespace vendor

namespace residency_heat {
template <typename T>
using Cold = ResidencyHeat<ResidencyHeatTag_v::Cold, T>;
template <typename T>
using Warm = ResidencyHeat<ResidencyHeatTag_v::Warm, T>;
template <typename T>
using Hot = ResidencyHeat<ResidencyHeatTag_v::Hot, T>;
}  // namespace residency_heat

// Nothing checked that the alias namespaces above cover their
// enums.  An enumerator added to a lattice enum and not given an alias
// here is simply unreachable by the short spelling, silently, and the
// aliases cannot be generated because GCC 16 has no code injection.
// What can be done is to notice, so the walk below does.
//
// It reads each namespace for alias templates, instantiates each one at
// a probe type, and reads the tier back off the band.  That is the only
// route: an alias template is not a type until it is substituted, so
// the tier it names cannot be read from the declaration alone.
namespace detail {

// Any complete type does.  The walk reads the tier off the band and
// never the payload.
struct alias_probe {};

// Every enumerator of the enum reflected by EnumInfo has an alias in
// Ns.  EnumInfo is dealiased by the caller, because the enum spellings
// this header exports are using-declarations and a reflection of one
// is not a reflection of the enum.
//
// The walk expands the members of Ns one time.  Each alias template that
// gives a band of the enum marks each enumerator that holds its tier, in
// a plain loop.  Then each enumerator must hold a mark.  Complexity: the
// member count of Ns times the number of enumerators.
template <std::meta::info Ns, std::meta::info EnumInfo>
[[nodiscard]] consteval bool every_tier_has_an_alias() noexcept {
    using Enum = [:EnumInfo:];
    static constexpr ::foundation::reflect::ReflectionList tiers =
        ::foundation::reflect::reflection_list(std::meta::enumerators_of(EnumInfo));
    static constexpr ::foundation::reflect::ReflectionList members =
        ::foundation::reflect::reflection_list(std::meta::members_of(Ns, std::meta::access_context::unchecked()));
    std::array<bool, tiers.size()> is_named{};
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto member : members) {
        if constexpr (std::meta::is_template(member) && std::meta::can_substitute(member, {^^alias_probe})) {
            using B = [:std::meta::substitute(member, {^^alias_probe}):];
            if constexpr (IsBand<B> && std::same_as<band_tier_t<B>, Enum>) {
                for (std::size_t index = 0; index < tiers.size(); ++index) {
                    if (std::meta::extract<Enum>(std::meta::constant_of(tiers[index])) == band_tier_v<B>) {
                        is_named[index] = true;
                    }
                }
            }
        }
    }
#pragma GCC diagnostic pop
    for (const bool tier_is_named : is_named) {
        if (!tier_is_named) return false;
    }
    return true;
}

// The tier that the row R gives.  Each test names the atoms that a tier
// admits, so an atom that no test names makes the row cold.  Complexity:
// two subrow tests, each linear in the size of the row.
template <class R>
[[nodiscard]] consteval HotPathTier_v hot_path_tier_of_() noexcept {
    namespace fe = ::foundation::effects;
    if (fe::is_subrow(^^R, ^^fe::Row<fe::Effect::Nondet>)) return HotPathTier_v::Hot;
    if (fe::is_subrow(^^R, ^^fe::Row<fe::Effect::Alloc, fe::Effect::Nondet>)) return HotPathTier_v::Warm;
    return HotPathTier_v::Cold;
}

}  // namespace detail

// ── The tier of the hot path ────────────────────────────────────────
//
// The tier is a view of the effect row, and no value stores it.  The row
// gates each real call, so the row is the one source of the fact, and the
// tier only reads it:
//
//   Hot    the row is a subrow of Row<Nondet>
//   Warm   the row holds Alloc and is a subrow of Row<Alloc, Nondet>
//   Cold   each other row
//
// Nondet does not change the tier, because a clock read costs no
// allocation and no wait.  The atom of a context (Bg, Init or Test) makes
// the row cold.  The view names the atoms that each tier admits, so it
// fails closed on each other atom.
template <class R>
    requires ::foundation::effects::IsEffectRow<R>
inline constexpr HotPathTier_v hot_path_tier_v = detail::hot_path_tier_of_<R>();

// ── The reads of a RecipeSpec ───────────────────────────────────────

// The door through which a value takes a numerical strategy.  The two
// axes are a claim about how the value was produced, and nothing checks
// it, so it is made here by name, as a band's tier is made in mint_band.
template <RecipeSpecPayload T>
[[nodiscard]] constexpr RecipeSpec<T>
mint_recipe_spec(T value, Tolerance tier, RecipeFamily family) noexcept(std::is_nothrow_move_constructible_v<T>) {
    return BandDoor::open_<RecipeSpec<T>>(std::move(value), {tier, family});
}

// True when S is a RecipeSpec: the Absolute carrier over the product
// lattice with BandDoor as its door, whatever the payload.
template <typename S>
concept IsRecipeSpec = ::foundation::algebra::IsGraded<S>
                    && (std::remove_cvref_t<S>::modality == ::foundation::algebra::ModalityKind::Absolute)
                    && std::same_as<typename std::remove_cvref_t<S>::lattice_type, RecipeSpecLattice>
                    && std::same_as<typename std::remove_cvref_t<S>::door_type, BandDoor>;

template <typename S>
inline constexpr bool is_recipe_spec_v = IsRecipeSpec<S>;

template <class T>
[[nodiscard]] constexpr Tolerance tolerance_of(RecipeSpec<T> const& spec) noexcept {
    return spec.grade().first;
}

template <class T>
[[nodiscard]] constexpr RecipeFamily recipe_family_of(RecipeSpec<T> const& spec) noexcept {
    return spec.grade().second;
}

// The direction is request below claim on each axis: a request is
// admitted when the value's claim covers it, not the reverse.
template <class T>
[[nodiscard]] constexpr bool admits(RecipeSpec<T> const& spec, Tolerance req_tier, RecipeFamily req_family) noexcept {
    return ToleranceLattice::leq(req_tier, tolerance_of(spec))
        && RecipeFamilyLattice::leq(req_family, recipe_family_of(spec));
}

}  // namespace fixy

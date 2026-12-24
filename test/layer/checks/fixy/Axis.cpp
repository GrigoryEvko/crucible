// The compile-time checks of fixy/Axis.h.

#include <fixy/Axis.h>

#include <foundation/core/BuildText.h>
#include <foundation/core/ByteFacts.h>
#include <foundation/reflect/ConstevalText.h>

namespace fixy {

namespace detail {

// The message of the rule of the poles, with the name of each axis that breaks
// it.
[[nodiscard]] consteval ::foundation::core::BuildMessage weakest_claim_diagnostic_() {
    ::foundation::reflect::ConstevalText message{
        "fixy/Axis.h: the strict pole of each axis must be its weakest claim, and these axes break the rule: "};
    bool found = false;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto en : std::define_static_array(std::meta::enumerators_of(^^Axis))) {
        constexpr Axis axis = [:en:];
        if constexpr (!is_pole_the_weakest_claim<axis>()) {
            if (found) message.append(", ");
            ::foundation::core::append_text(message, axis_name(axis));
            found = true;
        }
    }
#pragma GCC diagnostic pop
    message.append(
        ".  An axis states its claim in its row of axis_record.  The pole of a Fact axis must claim nothing: "
        "pole::Unconstrained<A>, or the point of its vocabulary that states nothing.  The pole of a Right axis "
        "must grant no right, so it is never a pole that claims nothing.");
    return ::foundation::core::BuildMessage{::foundation::core::mint_static_text(message)};
}

}  // namespace detail

static_assert(every_axis_has_traits(),
              "fixy::Axis: an axis has no row in axis_record, or its row does not classify as exactly "
              "one of caller-supplied, strict or derived.  An axis whose grade is a Fact lattice "
              "discharged at the type level, with no wrapper, takes the default row and needs nothing "
              "else.  Any other axis needs a row of its own next to the others.");

static_assert(every_pole_is_the_weakest_claim(), detail::weakest_claim_diagnostic_());

// The check has the two answers, so the walk above cannot pass through a
// rule that always says yes.
static_assert(PoleFitsClaim<Claim::Fact, pole::Unconstrained<Axis::Lifetime>>);
static_assert(PoleFitsClaim<Claim::Fact, tags::trust::Unverified>);
static_assert(PoleFitsClaim<Claim::Right, ::foundation::effects::Row<>>);
static_assert(PoleFitsClaim<Claim::Right, pole::stale::Fresh>);
static_assert(!PoleFitsClaim<Claim::Right, pole::Unconstrained<Axis::Effect>>,
              "on a Right axis a pole that claims nothing would grant every right");
static_assert(!PoleFitsClaim<Claim::Fact, tags::source::FromInternal>,
              "on a Fact axis a pole that names a source would give every binding that source");
static_assert(!PoleFitsClaim<Claim::Fact, std::integral_constant<std::uint32_t, 1u>>,
              "on a Fact axis a pole that names a version would give every binding that version");

// The walk above rejects an axis only if the check it rests on can answer
// no.  A value one past the enum stands in for a value that no case of
// axis_record names.  Without this line the check could pass by being
// vacuous.
static_assert(!AxisIsClassified<static_cast<Axis>(axis_count)>,
              "fixy::Axis: the check must reject an axis that the table has no row for.  It answers yes "
              "for a value one past the enum, so a value with no row would get a pole that no author "
              "gave it.");
static_assert(!HasStrictPole<static_cast<Axis>(axis_count)> && !TakesDefaultTraits<static_cast<Axis>(axis_count)>,
              "fixy::Axis: a value with no row has no pole and does not take the default row.");

static_assert(std::is_same_v<strict_pole_t<Axis::Observability>, strict_pole_t<Axis::Effect>>,
              "Observability's derived pole must round-trip to Effect's strict pole.");
static_assert(axis_record(Axis::Observability).derived_from == Axis::Effect && HasDerivedPole<Axis::Observability>);

static_assert(axis_count == std::meta::enumerators_of(^^Axis).size(),
              "axis_count is a literal count of the enumerators of Axis, so that no includer of the header walks "
              "the enum.  Write the new count in its initializer.");

// The axis of each fact of the record of the bytes of a type
// (foundation/core/ByteFacts.h).  The record stands in foundation, which cannot
// name an axis, so the two vocabularies meet here.  A new fact of the record has
// no overload until this file gives it an axis.
namespace detail::byte_axes {

namespace core = ::foundation::core;

[[nodiscard]] consteval Axis axis_of(core::ByteKind) { return Axis::Representation; }
[[nodiscard]] consteval Axis axis_of(core::ByteSource source) {
    return source == core::ByteSource::secret ? Axis::Security : Axis::Provenance;
}
[[nodiscard]] consteval Axis axis_of(core::ByteMovement) { return Axis::Usage; }
[[nodiscard]] consteval Axis axis_of(core::OwnedStorage) { return Axis::Space; }

// True when each fact of one part of the record has an axis with a row of its
// own.
template <class Fact>
[[nodiscard]] consteval bool each_fact_has_an_axis() {
    template for (constexpr auto fact : std::define_static_array(std::meta::enumerators_of(^^Fact))) {
        if constexpr (!AxisIsClassified<axis_of([:fact:])>) return false;
    }
    return true;
}
static_assert(each_fact_has_an_axis<core::ByteKind>() && each_fact_has_an_axis<core::ByteSource>()
              && each_fact_has_an_axis<core::ByteMovement>() && each_fact_has_an_axis<core::OwnedStorage>());

}  // namespace detail::byte_axes

}  // namespace fixy

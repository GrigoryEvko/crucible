// Sentinel TU for fixy/Atom.h and the seven family headers under
// fixy/atoms/: every family's roster walks as atoms, every atom's axis
// is an enumerator of fixy::Axis, every OS atom lifts to an effect row,
// the halves of the recipe on their own are not atoms, and the atoms
// construct at runtime under the sanitizers.

#include <fixy/Atom.h>
#include <fixy/atoms/Ctrl.h>
#include <fixy/atoms/Dispatch.h>
#include <fixy/atoms/Global.h>
#include <fixy/atoms/Os.h>
#include <fixy/atoms/Stack.h>
#include <fixy/atoms/Stdio.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/Axis.h>

#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Lift.h>
#include <foundation/effects/Row.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>

#include <cstddef>
#include <meta>
#include <tuple>
#include <type_traits>
#include <utility>

// A tag with external linkage, the positive control for the identity read.
namespace atom_test_tags {
struct external_linkage_predicate final {};
}  // namespace atom_test_tags

namespace {

namespace fa = ::fixy::atom;
namespace fad = ::fixy::atom::detail;
namespace fe = ::foundation::effects;
using ::fixy::Axis;

// One roster per family, joined into one list.  The family rosters are
// the only hand lists; everything below derives from them.
using every_atom_roster =
    fad::roster_cat_t<fad::core_atom_roster, fad::ctrl_atom_roster, fad::dispatch_atom_roster, fad::global_atom_roster,
                      fad::stack_atom_roster, fad::stdio_atom_roster, fad::os_atom_roster>;

static_assert(std::tuple_size_v<every_atom_roster>
              == std::tuple_size_v<fad::core_atom_roster> + std::tuple_size_v<fad::ctrl_atom_roster>
                     + std::tuple_size_v<fad::dispatch_atom_roster> + std::tuple_size_v<fad::global_atom_roster>
                     + std::tuple_size_v<fad::stack_atom_roster> + std::tuple_size_v<fad::stdio_atom_roster>
                     + std::tuple_size_v<fad::os_atom_roster>);

// IsAtom for each family, and for the union.
static_assert(fad::every_roster_member_is_atom_<fad::core_atom_roster>());
static_assert(fad::every_roster_member_is_atom_<fad::ctrl_atom_roster>());
static_assert(fad::every_roster_member_is_atom_<fad::dispatch_atom_roster>());
static_assert(fad::every_roster_member_is_atom_<fad::global_atom_roster>());
static_assert(fad::every_roster_member_is_atom_<fad::stack_atom_roster>());
static_assert(fad::every_roster_member_is_atom_<fad::stdio_atom_roster>());
static_assert(fad::every_roster_member_is_atom_<fad::os_atom_roster>());
static_assert(fad::every_roster_member_is_atom_<every_atom_roster>());

// The name of an atom is its key in the row hash, so an atom whose
// argument has internal linkage is refused.  This namespace has no name,
// so the probe below has internal linkage.  The header walks the closure.
struct internal_linkage_probe final {};
static_assert(!fa::IsAtom<fa::from_source<internal_linkage_probe>>);
static_assert(!fa::IsAtom<fa::refined_with<internal_linkage_probe>>);
static_assert(!fa::IsAtom<fa::global::thread_local_<internal_linkage_probe>>);
static_assert(fa::IsAtom<fa::refined_with<atom_test_tags::external_linkage_predicate>>);
static_assert(fa::IsAtom<fa::from_source<atom_test_tags::external_linkage_predicate>>);

// Each single-axis family sits on its axis.
static_assert(fad::every_roster_member_on_axis_<fad::ctrl_atom_roster, Axis::ControlFlow>());
static_assert(fad::every_roster_member_on_axis_<fad::dispatch_atom_roster, Axis::CallShape>());
static_assert(fad::every_roster_member_on_axis_<fad::global_atom_roster, Axis::GlobalState>());
static_assert(fad::every_roster_member_on_axis_<fad::stack_atom_roster, Axis::StackUse>());
static_assert(fad::every_roster_member_on_axis_<fad::stdio_atom_roster, Axis::Stdio>());
static_assert(fad::every_roster_member_on_axis_<fad::os_atom_roster, Axis::SyscallSurface>());

// Every atom's axis is a real enumerator: a second walk over the enum,
// independent of the one inside the roster check.
[[nodiscard]] consteval bool every_atom_axis_is_an_enumerator() noexcept {
    static constexpr auto axes = std::define_static_array(std::meta::enumerators_of(^^::fixy::Axis));
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto member : fad::roster_members_v<every_atom_roster>) {
        using A = [:member:];
        bool found = false;
        template for (constexpr auto en : axes) {
            if (A::axis == [:en:]) found = true;
        }
        if (!found) return false;
    }
#pragma GCC diagnostic pop
    return true;
}
static_assert(every_atom_axis_is_an_enumerator());

// The atom is the sole surviving piece of a binding's axis claim, so
// the atom of a spelled axis and the axis's own name agree.
[[nodiscard]] consteval bool every_atom_axis_has_a_name() noexcept {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto member : fad::roster_members_v<every_atom_roster>) {
        using A = [:member:];
        if (::fixy::axis_name(A::axis) == ::foundation::core::TextView{"<unknown Axis>"}) return false;
    }
#pragma GCC diagnostic pop
    return true;
}
static_assert(every_atom_axis_has_a_name());

// An OS atom's lift is a Row, and the three families lift to IO and
// Block.  A system-call atom lifts to the row of its family, with Nondet
// only when the call itself reads a clock, the schedule or a peer.  A
// family lifts Nondet when one of its calls does.  fixy/atoms/Syscall.h
// runs the roster walks of that family.  The core families do not lift at
// all.
static_assert(fad::every_roster_member_lifts_<fad::os_atom_roster>());
static_assert(std::is_same_v<fe::lift_row_t<fa::syscall::per<fa::syscall::SyscallId::futex>>,
                             fe::Row<fe::Effect::Block, fe::Effect::Nondet>>);
static_assert(
    std::is_same_v<fe::lift_row_t<fa::syscall::per<fa::syscall::SyscallId::sched_yield>>, fe::Row<fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<fa::syscall::per<fa::syscall::SyscallId::clock_gettime>>,
                             fe::Row<fe::Effect::Nondet>>);
static_assert(std::is_same_v<fe::lift_row_t<fa::syscall::per<fa::syscall::SyscallId::clock_getres>>, fe::Row<>>);
static_assert(std::is_same_v<fe::lift_row_t<fa::syscall::per<fa::syscall::SyscallId::recvmsg>>,
                             fe::Row<fe::Effect::IO, fe::Effect::Block, fe::Effect::Nondet>>);
static_assert(std::is_same_v<fe::lift_row_t<fa::syscall::per<fa::syscall::SyscallId::sendmsg>>,
                             fe::Row<fe::Effect::IO, fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<fa::syscall::family<fa::syscall::SyscallFamily::VdsoOnly>>,
                             fe::Row<fe::Effect::Nondet>>);
static_assert(std::is_same_v<fe::lift_row_t<fa::syscall::family<fa::syscall::SyscallFamily::NetworkIo>>,
                             fe::Row<fe::Effect::IO, fe::Effect::Block, fe::Effect::Nondet>>);
static_assert(std::is_same_v<fe::lift_row_t<fa::syscall::family<fa::syscall::SyscallFamily::FileMutation>>,
                             fe::Row<fe::Effect::IO, fe::Effect::Block, fe::Effect::Nondet>>,
              "the family of the file calls names the reads of the clock below it on the chain");
static_assert(std::is_same_v<fe::lift_row_t<fa::io::engine<::fixy::io::engine::IoUring>>,
                             fe::Row<fe::Effect::IO, fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<fa::fs::mode<::fixy::fs::open_mode::ReadOnly>>,
                             fe::Row<fe::Effect::IO, fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<fa::mmap::trusted_jit>, fe::Row<fe::Effect::IO, fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<fa::mmap::faults_on_truncate>, fe::Row<fe::Effect::IO, fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<fa::leak::resource<fad::leak_sample_rationale>>, fe::Row<>>);
static_assert(!fe::LiftsToRow<fa::affine>);
static_assert(!fe::LiftsToRow<fa::ctrl::unreachable_ok>);
static_assert(!fad::every_roster_member_lifts_<fad::core_atom_roster>());

// The halves of the recipe on their own are not atoms.
struct not_final : fa::atom_of<Axis::Usage> {};
struct no_axis final : fa::atom_base {};
struct wrong_axis_type final : fa::atom_base {
    static constexpr int axis = 2;
};
struct axis_but_no_base final {
    [[maybe_unused]] static constexpr Axis axis = Axis::Usage;
};
static_assert(!fa::IsAtom<not_final>);
static_assert(!fa::IsAtom<no_axis>);
static_assert(!fa::IsAtom<wrong_axis_type>);
static_assert(!fa::IsAtom<axis_but_no_base>);
static_assert(!fa::IsAtom<fa::atom_base>);
static_assert(!fa::IsAtom<fa::atom_of<Axis::Usage>>);

// The gate rejects a cv-qualified or reference-qualified atom rather
// than stripping it.
static_assert(fa::IsAtom<fa::affine>);
static_assert(!fa::IsAtom<const fa::affine>);
static_assert(!fa::IsAtom<volatile fa::affine>);
static_assert(!fa::IsAtom<fa::affine&>);
static_assert(!fa::IsAtom<const fa::affine&>);
static_assert(!fa::IsAtom<fa::affine&&>);

// The same holds for every atom of every family.
template <typename A>
[[nodiscard]] consteval bool refuses_every_qualified_form() noexcept {
    return !fa::IsAtom<const A> && !fa::IsAtom<volatile A> && !fa::IsAtom<A&> && !fa::IsAtom<const A&>
        && !fa::IsAtom<A&&>;
}
template <typename Roster, std::size_t... Index>
[[nodiscard]] consteval bool every_qualified_atom_is_refused(std::index_sequence<Index...>) noexcept {
    return (refuses_every_qualified_form<std::tuple_element_t<Index, Roster>>() && ...);
}
static_assert(every_qualified_atom_is_refused<every_atom_roster>(
    std::make_index_sequence<std::tuple_size_v<every_atom_roster>>{}));

// A roster that lists a non-atom fails the walk, so the walk is a
// real check and not a restatement.
static_assert(!fad::every_roster_member_is_atom_<std::tuple<fa::affine, not_final>>());
static_assert(!fad::every_roster_member_on_axis_<std::tuple<fa::affine, fa::as_public>, Axis::Usage>());

// The parametric atoms keep their parameter in the type.
static_assert(!std::is_same_v<fa::with<fe::Effect::IO>, fa::with<fe::Effect::Bg>>);
static_assert(std::is_same_v<fa::with_io, fa::with<fe::Effect::IO>>);
static_assert(!std::is_same_v<fa::version<1>, fa::version<2>>);
static_assert(!std::is_same_v<fa::ctrl::abort<"a">, fa::ctrl::abort<"b">>);

// One atom constructs at runtime, is one byte, and names an axis the
// runtime name walk resolves.  Each atom gets a function of its own, which
// the build does not inline, so the walk below stays small.
template <typename A>
[[nodiscard]] CRUCIBLE_NOINLINE bool atom_constructs_at_runtime() noexcept {
    [[maybe_unused]] A atom{};
    [[maybe_unused]] A copied = atom;
    volatile Axis axis = A::axis;
    return ::fixy::axis_name(axis) != ::foundation::core::TextView{"<unknown Axis>"} && sizeof(A) == 1;
}

// The walk calls the function above for each atom of each family.
[[nodiscard]] bool every_atom_constructs_at_runtime() noexcept {
    bool all_named = true;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto member : fad::roster_members_v<every_atom_roster>) {
        using A = [:member:];
        all_named = atom_constructs_at_runtime<A>() && all_named;
    }
#pragma GCC diagnostic pop
    return all_named;
}

// ── The catalog is closed ────────────────────────────────────────────
//
// Three types with the whole shape of an atom, each refused by one read
// of IsAtom: a user namespace, a plant in a shipped family from this
// file, and a specialization of a shipped template written in this file.
namespace user_code {
struct forged_usage final : fa::atom_of<Axis::Usage> {};
struct private_stream final {};
}  // namespace user_code

}  // namespace

// The rule base-namespace of the quarantine plugin makes this declaration a
// compile error outside an opt-out region.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[atom-shipped-family]: the test plants an atom in a shipped family, and IsAtom must refuse it")
namespace fixy::atom::ctrl {
struct planted_flow final : atom_of<Axis::ControlFlow> {};
}  // namespace fixy::atom::ctrl
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The rule specialization-home of the quarantine plugin makes this
// specialization a compile error outside an opt-out region.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[forges-stdio-write]: the test forges stdio::write for a private stream, and IsAtom must refuse it")
template <>
struct fixy::atom::stdio::write<user_code::private_stream> final : fixy::atom::atom_of<Axis::Usage> {};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

using forged_usage = user_code::forged_usage;
using planted_flow = fa::ctrl::planted_flow;
using respecialized = fa::stdio::write<user_code::private_stream>;

static_assert(fad::HasAtomShape<forged_usage> && !fa::IsAtom<forged_usage>);
static_assert(fad::HasAtomShape<planted_flow> && !fa::IsAtom<planted_flow>);
static_assert(fad::HasAtomShape<respecialized> && !fa::IsAtom<respecialized>);
static_assert(fad::atom_refusal_of_(^^forged_usage) == fad::atom_refusal::outside_the_catalog);
static_assert(fad::atom_refusal_of_(^^planted_flow) == fad::atom_refusal::declared_outside_its_seal);
static_assert(fad::atom_refusal_of_(^^respecialized) == fad::atom_refusal::declared_outside_its_seal);

// The same template, specialized nowhere, is still an atom: the refusal
// is of the specialization, not of the family.
static_assert(fa::IsAtom<fa::stdio::write<fa::stdio::streams::Stderr>>);

// The refusal of each type, read at runtime through the text the
// diagnostic prints.
[[nodiscard]] bool every_forgery_is_refused_at_runtime() noexcept {
    constexpr ::foundation::core::TextView outside = fad::atom_refusal_text_(fad::atom_refusal_of_(^^forged_usage));
    constexpr ::foundation::core::TextView planted = fad::atom_refusal_text_(fad::atom_refusal_of_(^^planted_flow));
    volatile bool shipped_is_atom = fa::IsAtom<fa::affine>;
    return outside == "it is not declared directly in fixy::atom or in a family namespace of fixy/Atom.h"
        && planted == "it is declared in a file other than the one that seals its namespace" && shipped_is_atom;
}

}  // namespace

int main() {
    if (!every_atom_constructs_at_runtime()) return 1;
    if (!every_forgery_is_refused_at_runtime()) return 3;
    volatile Axis axis = fa::ctrl::unreachable_ok::axis;
    if (::fixy::axis_name(axis) != "ControlFlow") return 2;
    return 0;
}

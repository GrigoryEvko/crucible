// Attacks on the stable identity of a type.
//
// A stable id hashes the printed name of a type, so the name must be a
// function of the type alone: two types must never print one name, and
// one type must print one name in every translation unit.  Each attack
// below is legal C++ that tries to break one of the two.  An attack that
// the walk refuses is pinned by a static assertion here.  An attack that
// still succeeds is an entry of the ledger at the foot of this file, and
// the ledger only shrinks.

#include <foundation/Quarantine.h>
#include <foundation/core/StableIdentity.h>
#include <foundation/reflect/Hash.h>

#include <fixy/Core.h>

#include <cstdint>
#include <cstdlib>
#include <meta>
#include <stdfloat>

namespace identity_attacks {

using ::foundation::core::stable_name_text;
using ::foundation::reflect::HasStableIdentity;
using ::foundation::reflect::stable_type_id;

template <auto Value>
struct Holds {};
template <int& Reference>
struct HoldsReference {};
template <std::meta::info Named>
struct HoldsReflection {};
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[identity-walk-reads]: the identity walk reads a pointer, a member pointer and a bfloat16 value")
struct Address {
    int const* const pointer;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
struct Named {};

// A variable and a function with internal linkage.  Every translation
// unit has its own, and each prints the same name.
static int internal_counter = 0;
static int internal_helper(int value) { return value + internal_counter; }
int const internal_constant = 7;
inline int external_counter = 0;
inline int external_helper(int value) { return value; }

// ── Attacks that the walk refuses ────────────────────────────────────

// An object named by its address, by a reference, or inside a class
// value.  No query reads the object back to its variable, so the walk
// refuses the address whatever the linkage of the variable.
static_assert(!HasStableIdentity<Holds<&internal_counter>>);
static_assert(!HasStableIdentity<Holds<&internal_constant>>);
static_assert(!HasStableIdentity<Holds<&external_counter>>);
static_assert(!HasStableIdentity<HoldsReference<internal_counter>>);
static_assert(!HasStableIdentity<Holds<Address{&internal_constant}>>);

// A reflection names an entity, and the walk reads that entity.
static_assert(!HasStableIdentity<HoldsReflection<^^internal_counter>>);
static_assert(!HasStableIdentity<HoldsReflection<^^internal_helper>>);
static_assert(HasStableIdentity<HoldsReflection<^^external_counter>>);
static_assert(HasStableIdentity<HoldsReflection<^^external_helper>>);
static_assert(HasStableIdentity<HoldsReflection<^^Named>>);

// A function named by a pointer is read to the function.
static_assert(!HasStableIdentity<Holds<&internal_helper>>);
static_assert(HasStableIdentity<Holds<&external_helper>>);

// A class value arrives as a template parameter object, which prints the
// value, so the walk reads it as a value.  A reference to a constexpr
// variable of the same type prints the variable, and the walk refuses it.
struct Bound {
    int const limit;
};
inline constexpr Bound named_bound{4};
template <Bound const& Reference>
struct HoldsBoundReference {};
static_assert(HasStableIdentity<Holds<Bound{3}>>);
static_assert(HasStableIdentity<Holds<named_bound>>);
static_assert(!HasStableIdentity<HoldsBoundReference<named_bound>>);

// A number prints without its type: 1 and 1L print 1, a char16_t and an
// unsigned char print 65, a null data member pointer prints -1, and a
// bfloat16 prints as a double.  The stable name appends the type of each
// such value, so the ids differ.
struct Member {
    int field = 0;
};
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[null-member]: the identity walk reads a pointer, a member pointer and a bfloat16 value")
using NullMember = int Member::*;
inline constexpr NullMember null_member = nullptr;
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// Two different values that print one text: a NaN prints without its
// payload, and a union value without its active member.  The walk
// refuses both, and a class value that holds a union.
union Either {
    int first;
    int second;
};
struct HoldsEither {
    Either either;
};
inline constexpr double payload_nan = ::fixy::bit_cast<double>(std::uint64_t{0x7ff8000000001234});
static_assert(!HasStableIdentity<Holds<payload_nan>>);
static_assert(!HasStableIdentity<Holds<Either{.first = 1}>>);
static_assert(!HasStableIdentity<Holds<HoldsEither{Either{.second = 1}}>>);

// Two classes of one name in two blocks of one function print one name,
// also when one macro expansion declares the two.  The walk refuses each
// class that a function body declares.
inline void two_classes_one_name() {
    {
        struct Shadowed {
            int field = 0;
        };
        static_assert(!HasStableIdentity<Shadowed>);
    }
    struct Shadowed {
        double field = 0.0;
    };
    static_assert(!HasStableIdentity<Shadowed>);
}

#define IDENTITY_ATTACK_TWO_LOCALS               \
    {                                            \
        struct Twin {                            \
            int field = 0;                       \
        };                                       \
        static_assert(!HasStableIdentity<Twin>); \
    }                                            \
    {                                            \
        struct Twin {                            \
            double field = 0.0;                  \
        };                                       \
        static_assert(!HasStableIdentity<Twin>); \
    }

inline void two_classes_one_expansion() { IDENTITY_ATTACK_TWO_LOCALS }

// The local class of a function template specialization.  A class with
// internal linkage prints one name in each translation unit, so the
// local classes of f<Hidden> in two units print one name.
namespace {
struct Hidden {};
}  // namespace
template <class T>
inline auto local_of() {
    struct Local {};
    return Local{};
}
static_assert(!HasStableIdentity<decltype(local_of<Hidden>())>);
static_assert(!HasStableIdentity<decltype(local_of<Named>())>);

// ── The ledger ───────────────────────────────────────────────────────
//
// Each entry names an attack that still succeeds and the reason that no
// type or guard can refuse it.  It is empty, and it only shrinks.

struct KnownLimit {
    ::fixy::TextView attack;
    ::fixy::TextView reason;
};

inline constexpr ::fixy::View<KnownLimit const> kLedger{};

}  // namespace identity_attacks

int main() {
    using namespace identity_attacks;
    int failures = 0;
    const auto expect = [&failures](bool condition, ::fixy::TextView what) {
        if (!condition) {
            ::fixy::report(::fixy::Sink::Err, "FAIL: {}\n", what);
            ++failures;
        }
    };

    two_classes_one_name();
    two_classes_one_expansion();
    constexpr bool named_carries_no_position = ::fixy::find(stable_name_text<Named>(), " @").is_none();
    expect(named_carries_no_position, "a namespace class carries a position");
    expect(internal_helper(1) == 1, "the internal helper is used");
    expect(stable_type_id(^^Holds<Bound{3}>) != stable_type_id(^^Holds<Bound{4}>), "two class values share an id");
    expect(stable_type_id(^^Holds<named_bound>) == stable_type_id(^^Holds<Bound{4}>),
           "one class value gives two ids when a variable spells it");
    expect(stable_type_id(^^Holds<1>) != stable_type_id(^^Holds<1L>), "an int and a long of one value share an id");
    expect(stable_type_id(^^Holds<u'A'>) != stable_type_id(^^Holds<static_cast<unsigned char>(65)>),
           "a char16_t and an unsigned char of one value share an id");
    expect(stable_type_id(^^Holds<null_member>) != stable_type_id(^^Holds<-1>),
           "a null member pointer and the int -1 share an id");
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[main-identity-walk-reads-pointer]: the identity walk reads a pointer, a member pointer and a bfloat16 value")
    expect(stable_type_id(^^Holds<static_cast<std::bfloat16_t>(1.5)>) != stable_type_id(^^Holds<1.5>),
           "a bfloat16 and a double of one value share an id");
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    expect(stable_type_id(^^Holds<1>) == stable_type_id(^^Holds<1>), "one value gives two ids");

    if (failures != 0) return EXIT_FAILURE;
    ::fixy::report(::fixy::Sink::Out, "test_identity_attacks: every refused attack refused, {} ledger entries\n",
                   kLedger.size());
    return EXIT_SUCCESS;
}

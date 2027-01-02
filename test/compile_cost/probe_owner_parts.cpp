// The probe of the compile cost of the check of a plan of
// foundation/core/OwnerParts.h (test/compile_cost/check_ceilings.py).
//
// The owner has 128 members of one type, and each of four roles names all of them:
// it writes each fourth one and reads the others.  So the lists of the plan hold 512
// entries.  The check reads each list one time, and it asks the one type one time.  A
// check that reads the lists again for each member reads about 100,000 entries.  The
// compiler stops it at the limit of constant evaluation after 53.7 G instructions, more
// than ten times the count.
//
// measured: 4.937 G instructions

#include <foundation/core/Atomic.h>
#include <foundation/core/OwnerParts.h>

#include <cstddef>
#include <meta>
#include <vector>

namespace core = ::foundation::core;

namespace {

using Cell = core::Atomic<unsigned>;

struct Owner {
    Cell a0{0}, a1{0}, a2{0}, a3{0}, a4{0}, a5{0}, a6{0}, a7{0};
    Cell b0{0}, b1{0}, b2{0}, b3{0}, b4{0}, b5{0}, b6{0}, b7{0};
    Cell c0{0}, c1{0}, c2{0}, c3{0}, c4{0}, c5{0}, c6{0}, c7{0};
    Cell d0{0}, d1{0}, d2{0}, d3{0}, d4{0}, d5{0}, d6{0}, d7{0};
    Cell e0{0}, e1{0}, e2{0}, e3{0}, e4{0}, e5{0}, e6{0}, e7{0};
    Cell f0{0}, f1{0}, f2{0}, f3{0}, f4{0}, f5{0}, f6{0}, f7{0};
    Cell g0{0}, g1{0}, g2{0}, g3{0}, g4{0}, g5{0}, g6{0}, g7{0};
    Cell h0{0}, h1{0}, h2{0}, h3{0}, h4{0}, h5{0}, h6{0}, h7{0};
    Cell i0{0}, i1{0}, i2{0}, i3{0}, i4{0}, i5{0}, i6{0}, i7{0};
    Cell j0{0}, j1{0}, j2{0}, j3{0}, j4{0}, j5{0}, j6{0}, j7{0};
    Cell k0{0}, k1{0}, k2{0}, k3{0}, k4{0}, k5{0}, k6{0}, k7{0};
    Cell l0{0}, l1{0}, l2{0}, l3{0}, l4{0}, l5{0}, l6{0}, l7{0};
    Cell m0{0}, m1{0}, m2{0}, m3{0}, m4{0}, m5{0}, m6{0}, m7{0};
    Cell n0{0}, n1{0}, n2{0}, n3{0}, n4{0}, n5{0}, n6{0}, n7{0};
    Cell o0{0}, o1{0}, o2{0}, o3{0}, o4{0}, o5{0}, o6{0}, o7{0};
    Cell p0{0}, p1{0}, p2{0}, p3{0}, p4{0}, p5{0}, p6{0}, p7{0};
};

inline constexpr std::size_t kRoles = 4;

// The list of the members that the role writes, or of those that it reads.
consteval std::meta::info list_members(std::meta::info list, std::size_t role, bool is_write_list) {
    std::vector<std::meta::info> chosen;
    std::size_t place = 0;
    for (std::meta::info const member :
         std::meta::nonstatic_data_members_of(^^Owner, std::meta::access_context::unchecked())) {
        if ((place % kRoles == role) == is_write_list) chosen.push_back(std::meta::reflect_constant(member));
        ++place;
    }
    return std::meta::substitute(list, chosen);
}

template <std::size_t Role>
using RoleOf = core::PartRole<
    typename[:list_members(^^core::Writes, Role, true):], typename[:list_members(^^core::Reads, Role, false):]>;

using Plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, RoleOf<0>, RoleOf<1>, RoleOf<2>, RoleOf<3>>;
static_assert(core::holds_plan_facts_v<Plan>);

}  // namespace

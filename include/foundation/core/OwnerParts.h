#pragma once

// Parts of one owner that some threads share: each thread names the members
// that it writes and the members that it reads, and it reaches no other one.
//
// An object that some threads use at the same time, such as the owner of a
// pipeline of stages, holds the state of each thread beside the cells that
// two threads share.  A thread that holds a reference to the whole object
// reaches the state of each other thread, and only a comment tells which
// member is whose.  Here the class tells it, beside its members:
//
//     class Owner {
//         DetectState detect_; BuildState build_; ResetCells reset_; Log const log_; Atomic<bool> stop_; Thread thread_;
//         using Detect = PartRole<Writes<^^Owner::detect_, ^^Owner::reset_>, Reads<^^Owner::log_>>;
//         using Build = PartRole<Writes<^^Owner::build_>, Reads<^^Owner::log_, ^^Owner::reset_>>;
//     public:
//         using parts_plan =
//             PartPlan<Owner, Beside<Writes<^^Owner::stop_>>, AtRest<^^Owner::thread_>, Detect, Build>;
//     };
//
//     auto const parts = mint_owner_parts<Detect>(owner);
//     parts.get<^^Owner::detect_>()   // a reference that writes
//     parts.get<^^Owner::log_>()      // a reference to const
//     parts.get<^^Owner::build_>()    // does not compile
//
// One plan
//   The facts of a plan hold only when the owner has no second plan: each of two
//   plans can give one member a writer of its own.  So the class of the owner names
//   its plan as the public alias parts_plan, and mint_owner_parts takes no plan.  A
//   role of another plan gets no parts.  A derived class inherits the alias, but the
//   plan is not its plan, so it gets no parts either.
//
// Lists
//   Writes            the members that the role writes
//   WritesArenaLinks  a member that the role writes, whose links into an arena
//                     the store check sets aside (the store check)
//   WritesShared      the members that some threads write, each one in one atomic
//                     step, such as a count of refusals or an event count
//   Reads             the members that the role reads through const
//   Beside            the lists of the threads of no role that use the owner
//                     while the roles run, such as the thread that stops them.
//                     They have write lists and read lists, as a role has
//   AtRest            the members that code uses only while no role runs
//
// Facts of a plan
//   mint_owner_parts is the only door to the parts, and it proves five facts
//   of the plan at compile time.  Each refusal names the member.
//     (a) each member of the owner stands in a list, so a member with no home
//         does not compile, and each list names only members of the owner.  The
//         plan does not read the members of a base, so each base is empty
//     (b) no member stands in the write lists of two roles.  Some roles can name
//         one member in WritesShared, and then no role is its one writer.  The
//         type of such a member takes the write of each thread in one step
//         (the cell of many writers), and the plan asks the type for that
//     (c) a member that one thread writes and that another one uses has a type
//         that two threads can write (Synchronized of foundation/Transfer.h).
//         The threads beside the roles count too.  A mutable member counts as
//         written, because a const door of the owner can write it
//     (d) a member that two threads only read has a type that two threads can
//         read (Shareable), also when a const door of the type writes, as the
//         notify of a park word does.  A const member does not change, so (c) asks this
//         of a const member too.  A const Ref to an object that is not const
//         is Shareable only when two threads can write the object
//     (e) a member at rest stands in no other list, and a role names a member
//         one time
//   The lists of a role hold what its thread reaches through the parts,
//   because the parts give no other member.  The lists Beside and AtRest are
//   statements by hand: a door of the owner itself names a member with no list.
//
//   A member that only the threads beside the roles use counts as the member of
//   one thread, because the list Beside does not tell these threads apart.
//
//   A role stands for one thread, and no type counts its mints.  Two threads with
//   the parts of one role write its members together, so the owner mints each role
//   one time in the code that starts its threads.
//
// Cell of many writers
//   A cell of the base with a door that reads and writes in one atomic step for
//   each thread: an Atomic that each thread can write, a count, or a monotonic
//   counter of many writers.  A class of the base whose each part is such a cell
//   or const is one too, such as an event count, because its doors are the steps
//   of one protocol.  A class outside the base is none: some cells together give
//   no one step.  A cell of one writer has no such door, and neither does a class
//   that takes a proof.
//
// Store check
//   The store check of foundation/core/CaptureStore.h reads the lists of the
//   parts and not the owner.  So a body that holds the parts passes when no
//   member of its own write lists can keep a borrow of the frame of the body.
//   In a member of WritesArenaLinks a borrow whose owner is an arena tag is no
//   borrow slot.  One hole stays there: a role that makes an arena in its own
//   frame, with the tag of the arena of the owner, can keep a link into it.
//
// Use
//   A role takes each reference one time in the frame of its thread, and its
//   bodies capture the references:
//
//       DetectState& detect = parts.get<^^Owner::detect_>();
//       auto const step = [&detect] { detect.take_step(); };
//
//   In a lambda of a function template, GCC 16 reads parts.get<^^Owner::detect_>()
//   inside of a longer expression as a consteval call and refuses the lambda.  A
//   reference in a statement of its own compiles there too.
//
// The parts hold one reference to the owner, and get is the address of a
// member of it, so a role pays what a reference to the owner pays.
// Complexity: linear in the members of the owner times the listed members, one
// time for each plan, at compile time only.

#include <foundation/ByteSeal.h>
#include <foundation/Transfer.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>

namespace foundation::core {

template <std::meta::info... Members>
struct Writes final {};
template <std::meta::info... Members>
struct WritesArenaLinks final {};
template <std::meta::info... Members>
struct WritesShared final {};
template <std::meta::info... Members>
struct Reads final {};
template <std::meta::info... Members>
struct AtRest final {};

// The statement of a class template of the base that writes only with the proof of
// one thread, and whose other doors read its owner through const, such as a held
// side of a split (fixy/concurrent/SpscEnds.h).  The owner is its first type
// argument, and the plan asks that two threads can read the owner (Shareable).
// Two threads can use such a class.  A class that can state synchronized{} of
// foundation/Transfer.h states that, because the base checks it.  A side of a split
// cannot: its owner holds plain words that the protocol of the two sides guards.
// So this is a statement by hand.  The const doors of the owner answer for a plain
// word that they read while the other side writes, as they do for each holder of a
// side.
struct written_by_proof final {};

// A cell with a door that reads and writes in one atomic step for each thread: the
// exchange of an Atomic, the add of a count or the step of a monotonic counter.  The
// plan asks it only of a cell of the base (the cell of many writers).
template <class Cell>
concept StepsForEachThread = requires(Cell& cell, typename Cell::value_type value) { cell.exchange_acq_rel(value); }
                          || requires(Cell& cell, typename Cell::value_type value) { cell.fetch_add_relaxed(value); }
                          || requires(Cell& cell) { cell.bump(); };

// The members that one thread uses: some lists of Writes, WritesArenaLinks,
// WritesShared and Reads.
template <class... Lists>
struct PartRole final {};

// The members that the threads of no role use while the roles run.  No door gives
// them parts, so the lists are a statement by hand.
template <class... Lists>
struct Beside final {};

namespace detail {

// How a role uses a member.
enum class PartUse : unsigned char {
    none,
    reads,
    writes,
    writes_arena_links,
    writes_shared,
};

[[nodiscard]] consteval PartUse use_of_list_(std::meta::info list) {
    std::meta::info const kind = std::meta::template_of(list);
    if (kind == ^^Writes) return PartUse::writes;
    if (kind == ^^WritesArenaLinks) return PartUse::writes_arena_links;
    if (kind == ^^WritesShared) return PartUse::writes_shared;
    return kind == ^^Reads ? PartUse::reads : PartUse::none;
}

[[nodiscard]] consteval bool does_write_(PartUse use) {
    return use == PartUse::writes || use == PartUse::writes_arena_links || use == PartUse::writes_shared;
}

[[nodiscard]] consteval bool is_in_list_(std::meta::info list, std::meta::info member) {
    std::vector<std::meta::info> const listed = std::meta::template_arguments_of(list);
    for (std::size_t index = 0; index < listed.size(); ++index) {
        if (std::meta::extract<std::meta::info>(listed[index]) == member) return true;
    }
    return false;
}

// The use of the member in the role, and none for a member of no list of it.
[[nodiscard]] consteval PartUse use_in_role_(std::meta::info role, std::meta::info member) {
    std::vector<std::meta::info> const lists = std::meta::template_arguments_of(role);
    for (std::size_t index = 0; index < lists.size(); ++index) {
        std::meta::info const list = std::meta::dealias(lists[index]);
        if (is_in_list_(list, member)) return use_of_list_(list);
    }
    return PartUse::none;
}

// The answer of a concept of one type.  The compiler keeps the answer for each
// type, so the members of one type cost one question, and no unit can specialize a
// concept.
[[nodiscard]] consteval bool does_meet_(std::meta::info concept_of_type, std::meta::info type) {
    std::meta::info const arguments[] = {type};
    return std::meta::extract<bool>(std::meta::substitute(concept_of_type, arguments));
}

// True for a class of the base that states written_by_proof{} over an owner that
// two threads can read, and for a borrow of such a class.
[[nodiscard]] consteval bool writes_by_proof_(std::meta::info bare) {
    namespace refl = ::foundation::reflect;
    namespace transfer = ::foundation::transfer;
    if (!std::meta::is_class_type(bare) || !std::meta::is_complete_type(bare)) return false;
    std::meta::info target = bare;
    if (std::meta::has_template_arguments(bare) && transfer::detail::states(bare, ^^transfer::refers)) {
        target = refl::bare_type(std::meta::template_arguments_of(bare)[0]);
    }
    if (!std::meta::is_class_type(target) || !refl::is_class_of_the_base_(target)) return false;
    if (!std::meta::has_template_arguments(target) || !transfer::detail::states(target, ^^written_by_proof))
        return false;
    return does_meet_(^^transfer::Shareable, refl::bare_type(std::meta::template_arguments_of(target)[0]));
}

// True for a cell of many writers (the cell of many writers).  Complexity:
// linear in the parts of the type.
[[nodiscard]] consteval bool is_cell_of_many_writers_(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    namespace transfer = ::foundation::transfer;
    std::meta::info const bare = refl::bare_type(type);
    if (!std::meta::is_class_type(bare) || !std::meta::is_complete_type(bare)) return false;
    if (!refl::is_class_of_the_base_(bare)) return false;
    if (transfer::detail::states(bare, ^^transfer::payload_cell)) return does_meet_(^^StepsForEachThread, bare);
    bool has_cell = false;
    for (refl::TypeNode const& part : refl::member_components_of(refl::TypeNode{bare, true})) {
        if (!part.is_held_by_value) return false;
        if (part.was_const || std::meta::is_empty_type(part.type)) continue;
        if (!is_cell_of_many_writers_(part.type)) return false;
        has_cell = true;
    }
    return has_cell;
}

// True when two threads can use the member at the same time.  has_writer
// tells that one of them writes it.  A const member stays as it is, but a
// borrow in it names an object that a third member can name too, so the target
// of the borrow is an object that two threads can write (SendableBeside).  A
// reference member names an object that the plan does not read.
[[nodiscard]] consteval bool serves_two_threads_(std::meta::info member, bool has_writer) {
    namespace transfer = ::foundation::transfer;
    std::meta::info const type = std::meta::type_of(member);
    if (std::meta::is_reference_type(type)) return false;
    std::meta::info const bare = ::foundation::reflect::bare_type(type);
    if (has_writer && !std::meta::is_const_type(type)) return does_meet_(^^transfer::Synchronized, bare);
    if (writes_by_proof_(bare)) return true;
    return does_meet_(^^transfer::Shareable, bare) && does_meet_(^^transfer::SendableBeside, bare);
}

// The facts that a plan can break (the facts of a plan).
enum class PlanFault : unsigned char {
    none,
    base_with_data,
    stranger,
    no_home,
    two_places,
    two_writers,
    no_step_for_many,
    plain_beside_a_writer,
    plain_for_two_readers,
};

template <PlanFault Fault, std::meta::info Member>
consteval bool refuse_plan_() {
    static_assert(Fault != PlanFault::base_with_data,
                  "owner parts: a base of the owner holds data, and the plan reads only the members of the owner "
                  "itself.  Make the base a member, so that a list can name it.  The next message names the base "
                  "(foundation/core/OwnerParts.h)");
    static_assert(Fault != PlanFault::stranger,
                  "owner parts: a list of the plan names an entity that is no data member of the owner.  The next "
                  "message names it (foundation/core/OwnerParts.h)");
    static_assert(Fault != PlanFault::no_home,
                  "owner parts: a member of the owner stands in no list of the plan, so nothing tells which thread "
                  "uses it.  Add it to the role that uses it, to Beside or to AtRest.  The next message names the "
                  "member (foundation/core/OwnerParts.h)");
    static_assert(Fault != PlanFault::two_places,
                  "owner parts: a member stands two times in the lists of one role, or it is at rest and in a second "
                  "list.  Name it one time.  The next message names the member (foundation/core/OwnerParts.h)");
    static_assert(Fault != PlanFault::two_writers,
                  "owner parts: a member stands in the write lists of two roles, so two threads write one object.  "
                  "Give each role a member of its own, or let one role write and the other one read.  The next "
                  "message names the member (foundation/core/OwnerParts.h)");
    static_assert(Fault != PlanFault::no_step_for_many,
                  "owner parts: WritesShared names a member whose type does not take the write of each thread in one "
                  "atomic step.  Use an Atomic, a count or an event count of the base, or give each role a member of "
                  "its own.  The next message names the member (foundation/core/OwnerParts.h)");
    static_assert(Fault != PlanFault::plain_beside_a_writer,
                  "owner parts: one thread writes a member while another one uses it, and two threads cannot write "
                  "its type.  Use an Atomic, an end of a channel or a class that states synchronized{}.  The next "
                  "message names the member (foundation/core/OwnerParts.h)");
    static_assert(Fault != PlanFault::plain_for_two_readers,
                  "owner parts: two threads read a member, and its type is not Shareable.  The next message names the "
                  "member (foundation/core/OwnerParts.h)");
    static_assert(Fault == PlanFault::none, std::meta::display_string_of(Member));
    return Fault == PlanFault::none;
}

template <PlanFault Fault, std::meta::info Member>
inline constexpr bool refuses_plan_v = refuse_plan_<Fault, Member>();

[[nodiscard]] consteval bool report_plan_(PlanFault fault, std::meta::info member) {
    std::meta::info const arguments[] = {std::meta::reflect_constant(fault), std::meta::reflect_constant(member)};
    return std::meta::extract<bool>(std::meta::substitute(^^refuses_plan_v, arguments));
}

// The place of the lists in the template arguments of a plan: the owner, the
// list Beside, the list AtRest, and then each role.
inline constexpr std::size_t plan_beside_index = 1;
inline constexpr std::size_t plan_rest_index = 2;

// One entry of the lists of a plan: the member, the thread that names it, and
// what the thread does with it.  The thread is the place of its lists in the
// template arguments of the plan.
struct PlanEntry {
    std::meta::info member{};
    std::size_t thread = 0;
    PartUse use = PartUse::none;
};

// Each entry of each list of a plan, in the order of the threads.  The check
// reads the lists one time and then compares members, because one read of a list
// costs more than many compares.  It is a class and no std::vector for the reason
// of TypeNodeList (foundation/reflect/TypeComponents.h).
class PlanEntries final {
public:
    consteval explicit PlanEntries(std::vector<std::meta::info> const& plan) {
        for (std::size_t thread = plan_beside_index; thread < plan.size(); ++thread) {
            std::meta::info const held = std::meta::dealias(plan[thread]);
            if (thread == plan_rest_index) {
                add_list_(held, thread);
                continue;
            }
            std::vector<std::meta::info> const lists = std::meta::template_arguments_of(held);
            for (std::size_t index = 0; index < lists.size(); ++index) {
                add_list_(std::meta::dealias(lists[index]), thread);
            }
        }
    }
    PlanEntries(PlanEntries const&) = delete("the entries own their array, so a copy would free the array two times");
    PlanEntries& operator=(PlanEntries const&) = delete("the entries own their array, so a copy would free the array "
                                                        "two times");
    // A destructor cannot be consteval.  An entry holds a reflection, so the
    // entries exist only in a constant evaluation, and the branch is the only path.
    constexpr ~PlanEntries() {
        if consteval {
            delete[] entries_;
        }
    }

    [[nodiscard]] consteval PlanEntry const* begin() const noexcept { return entries_; }
    [[nodiscard]] consteval PlanEntry const* end() const noexcept { return entries_ + size_; }

private:
    consteval void add_list_(std::meta::info list, std::size_t thread) {
        PartUse const use = use_of_list_(list);
        std::vector<std::meta::info> const listed = std::meta::template_arguments_of(list);
        PlanEntry* const entries = new PlanEntry[size_ + listed.size()];
        for (std::size_t index = 0; index < size_; ++index)
            entries[index] = entries_[index];
        for (std::size_t index = 0; index < listed.size(); ++index)
            entries[size_ + index] = PlanEntry{std::meta::extract<std::meta::info>(listed[index]), thread, use};
        delete[] entries_;
        entries_ = entries;
        size_ += listed.size();
    }

    PlanEntry* entries_ = nullptr;
    std::size_t size_ = 0;
};

// The first fact that the plan breaks for one member of the owner.  The entries
// stand in the order of the threads, so two entries of one thread for the member
// follow each other.
[[nodiscard]] consteval PlanFault fault_of_member_(PlanEntries const& entries, std::meta::info member) {
    std::size_t rest = 0;
    std::size_t threads = 0;
    std::size_t last_thread = 0;
    std::size_t writing_roles = 0;
    bool is_shared = false;
    bool has_writer = std::meta::is_mutable_member(member);
    for (PlanEntry const& entry : entries) {
        if (entry.member != member) continue;
        if (entry.thread == plan_rest_index) {
            ++rest;
            continue;
        }
        if (entry.thread == last_thread) return PlanFault::two_places;
        last_thread = entry.thread;
        ++threads;
        if (!does_write_(entry.use)) continue;
        has_writer = true;
        if (entry.use == PartUse::writes_shared) {
            is_shared = true;
        } else if (entry.thread != plan_beside_index) {
            ++writing_roles;
        }
    }
    if (threads + rest == 0) return PlanFault::no_home;
    if (rest > 1 || (rest != 0 && threads != 0)) return PlanFault::two_places;
    if (writing_roles > 1 || (is_shared && writing_roles != 0)) return PlanFault::two_writers;
    if (is_shared && !is_cell_of_many_writers_(std::meta::type_of(member))) return PlanFault::no_step_for_many;
    if (threads < 2 || serves_two_threads_(member, has_writer)) return PlanFault::none;
    return has_writer ? PlanFault::plain_beside_a_writer : PlanFault::plain_for_two_readers;
}

// Proves the facts of the plan, or stops the build at the first member that
// breaks one.  plan_type is a specialization of PartPlan.
[[nodiscard]] consteval bool check_plan_(std::meta::info plan_type) {
    std::vector<std::meta::info> const plan = std::meta::template_arguments_of(plan_type);
    std::meta::info const owner = std::meta::dealias(plan[0]);
    std::vector<std::meta::info> const bases = std::meta::bases_of(owner, std::meta::access_context::unchecked());
    for (std::size_t index = 0; index < bases.size(); ++index) {
        std::meta::info const base = std::meta::dealias(std::meta::type_of(bases[index]));
        if (!std::meta::is_empty_type(base)) return report_plan_(PlanFault::base_with_data, base);
    }
    PlanEntries const entries{plan};
    for (PlanEntry const& entry : entries) {
        if (!std::meta::is_nonstatic_data_member(entry.member) || std::meta::parent_of(entry.member) != owner) {
            return report_plan_(PlanFault::stranger, entry.member);
        }
    }
    std::vector<std::meta::info> const members =
        std::meta::nonstatic_data_members_of(owner, std::meta::access_context::unchecked());
    for (std::size_t index = 0; index < members.size(); ++index) {
        PlanFault const fault = fault_of_member_(entries, members[index]);
        if (fault != PlanFault::none) return report_plan_(fault, members[index]);
    }
    return true;
}

}  // namespace detail

// The lists of each thread that uses the owner (the lists).
template <class Owner, class BesideList, class RestList, class... Roles>
struct PartPlan final {
    template <class Role>
    static constexpr bool has_role = (__is_same(Role, Roles) || ...);
};

namespace detail {

// True when the type is a plan of this owner.
[[nodiscard]] consteval bool is_plan_of_(std::meta::info plan, std::meta::info owner) {
    if (!std::meta::has_template_arguments(plan) || std::meta::template_of(plan) != ^^PartPlan) return false;
    return std::meta::dealias(std::meta::template_arguments_of(plan)[0]) == owner;
}

}  // namespace detail

// The class of an owner names its one plan as the public alias parts_plan, and the
// plan is the plan of this class (one plan).
template <class Owner>
concept NamesPartsPlan = requires {
    typename Owner::parts_plan;
} && detail::is_plan_of_(std::meta::dealias(^^typename Owner::parts_plan), std::meta::dealias(^^Owner));

// A role of the one plan of the owner.
template <class Owner, class Role>
concept RoleOfOwner = NamesPartsPlan<Owner> && Owner::parts_plan::template has_role<Role>;

// Reads the facts of the plan one time for each unit.  A plan that breaks one
// stops the build here, and not in a constraint, so the build gives one error.
template <class Plan>
inline constexpr bool holds_plan_facts_v = detail::check_plan_(std::meta::dealias(^^Plan));

// A member that the role writes, and a member that it reads.
template <class Role, std::meta::info Member>
concept WrittenPart = detail::does_write_(detail::use_in_role_(std::meta::dealias(^^Role), Member));
template <class Role, std::meta::info Member>
concept ReadPart = detail::use_in_role_(std::meta::dealias(^^Role), Member) == detail::PartUse::reads;

// The parts of the owner that the role uses.  The owner outlives them, as it
// outlives a reference to it.  They are a borrow of the owner (refers), so a
// thread takes them only from an owner that two threads can write.
template <class Owner, class Role>
class[[= ::foundation::transfer::refers{}]] OwnerParts final {
    Owner& owner_;
    // The seal makes the class no image of bytes, so no byte route builds parts with no plan.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr explicit OwnerParts(Owner& owner) noexcept : owner_{owner} {}

    template <class OtherRole, class OtherOwner>
        requires RoleOfOwner<OtherOwner, OtherRole>
    friend constexpr OwnerParts<OtherOwner, OtherRole> mint_owner_parts(OtherOwner& owner) noexcept;

public:
    template <std::meta::info Member>
        requires WrittenPart<Role, Member>
    [[nodiscard]] constexpr auto& get() const noexcept {
        return owner_.[:Member:];
    }

    template <std::meta::info Member>
        requires ReadPart<Role, Member>
    [[nodiscard]] constexpr auto const& get() const noexcept {
        return owner_.[:Member:];
    }

    template <std::meta::info Member>
        requires(!WrittenPart<Role, Member> && !ReadPart<Role, Member>)
    void get() const = delete("this role names the member in none of its lists: another thread uses it, or the role "
                              "must name it in Writes or in Reads (foundation/core/OwnerParts.h)");
};

// The one door to the parts of a role.  The plan is the one that the class of the owner names.
template <class Role, class Owner>
    requires RoleOfOwner<Owner, Role>
[[nodiscard]] constexpr OwnerParts<Owner, Role> mint_owner_parts(Owner& owner) noexcept {
    static_cast<void>(holds_plan_facts_v<typename Owner::parts_plan>);
    return OwnerParts<Owner, Role>{owner};
}

}  // namespace foundation::core

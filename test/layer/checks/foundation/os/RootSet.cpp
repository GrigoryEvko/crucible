// The compile-time checks of foundation/os/RootSet.h.

#include <foundation/os/RootSet.h>

#include <foundation/Transfer.h>
#include <foundation/reflect/ReflectionList.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace foundation::os {

// The host roots take the first slots, in the order of HostRoot.
static_assert(slot_of(HostRoot::proc).raw() == 0 && slot_of(HostRoot::dev).raw() == 1);
static_assert(slot_of(HostRoot::sys).raw() == 2 && slot_of(HostRoot::tmp).raw() == 3);
static_assert(kRootSlots == kHostRoots + kMaxPlannedRoots);

// The error of each refusal is the error of an open that the refusal stands
// for.
static_assert(error_of(RootRefusal::outside_every_root) == Errno::exdev);
static_assert(error_of(RootRefusal::lacks_rights) == Errno::eacces);
static_assert(error_of(RootRefusal::root_absent) == Errno::enoent);

// A word holds a word of fewer rights, and no word holds a right that it lacks.
static_assert(holds_rights(RootRightsWord{0b111}, RootRightsWord{0b101}));
static_assert(!holds_rights(RootRightsWord{0b101}, RootRightsWord{0b010}));
static_assert(holds_rights(RootRightsWord{0b101}, RootRightsWord{}));

// The entries of a set take an entry for each slot, and refuse one more.
[[nodiscard]] consteval bool fills_each_slot() {
    RootEntries entries{};
    for (std::size_t index = 0; index < kRootSlots; ++index) {
        if (!entries.append(RootEntry{})) return false;
    }
    return entries.size() == kRootSlots && !entries.append(RootEntry{});
}
static_assert(fills_each_slot());

// A set does not copy and does not move, only RootSetDoor makes one, and a
// borrow copies and has no assignment.
static_assert(!std::is_copy_constructible_v<RootSet> && !std::is_move_constructible_v<RootSet>);
static_assert(!std::is_constructible_v<RootSet, RootPlanId, RootEntries&&>);
static_assert(std::is_copy_constructible_v<RootSetRef> && !std::is_copy_assignable_v<RootSetRef>);
static_assert(!std::is_default_constructible_v<RootSetRef>);

// The transfer statement of a borrow: it moves to another thread, and two
// threads read one borrow at the same time.
static_assert(transfer::Sendable<RootSetRef> && transfer::Shareable<RootSetRef>);

// True when the member function takes its object as const: a const
// qualifier, or an explicit object parameter of a const type.
[[nodiscard]] consteval bool takes_const_object(std::meta::info function) {
    if (std::meta::is_const(function)) return true;
    reflect::ReflectionList const parameters = reflect::reflection_list(std::meta::parameters_of(function));
    if (parameters.is_empty() || !std::meta::is_explicit_object_parameter(parameters[0])) return false;
    return std::meta::is_const_type(std::meta::remove_reference(std::meta::type_of(parameters[0])));
}

// The count of the public member functions of type that can write its object:
// each one that is not a constructor, the destructor or deleted, and that
// takes its object as not const.  Only a friend reaches a private one.
// Complexity: linear in the count of the members.
[[nodiscard]] consteval std::size_t count_writing_functions(std::meta::info type) {
    std::size_t writing = 0;
    reflect::ReflectionList const members =
        reflect::reflection_list(std::meta::members_of(type, std::meta::access_context::unprivileged()));
    for (std::size_t index = 0; index < members.size(); ++index) {
        std::meta::info const member = members[index];
        if (!std::meta::is_function(member) || std::meta::is_static_member(member)) continue;
        if (std::meta::is_constructor(member) || std::meta::is_destructor(member) || std::meta::is_deleted(member)) {
            continue;
        }
        if (!takes_const_object(member)) ++writing;
    }
    return writing;
}

// The walk counts each door that writes its object, through a qualifier or
// through an explicit object parameter, and no door that reads it.
struct WritingStandin final {
    int value = 0;
    WritingStandin& operator=(WritingStandin const&) = delete("the standin counts only its named doors");
    void store(int next) noexcept { value = next; }
    void step(this WritingStandin& self) noexcept { ++self.value; }
    [[nodiscard]] int read() const noexcept { return value; }
    [[nodiscard]] int read_self(this WritingStandin const& self) noexcept { return self.value; }
};
static_assert(count_writing_functions(^^WritingStandin) == 2);

// True when the one mutable field of a set is its lend count.  The parts of
// foundation/reflect/TypeComponents.h hold each base and each field.
[[nodiscard]] consteval bool has_only_its_lends_mutable() {
    std::size_t mutable_fields = 0;
    reflect::TypeNodeList const parts =
        reflect::member_components_of(reflect::TypeNode{.type = ^^RootSet, .may_read_members = true});
    for (reflect::TypeNode const& part : parts) {
        if (!part.is_mutable) continue;
        if (part.type != reflect::bare_type(^^RootLends)) return false;
        ++mutable_fields;
    }
    return mutable_fields == 1;
}

// True when a borrow holds only a Ref to a const set and its lend, and no
// base.
[[nodiscard]] consteval bool reaches_a_const_set() {
    std::size_t index = 0;
    reflect::TypeNodeList const parts =
        reflect::member_components_of(reflect::TypeNode{.type = ^^RootSetRef, .may_read_members = true});
    for (reflect::TypeNode const& part : parts) {
        std::meta::info const expected = index == 0 ? reflect::bare_type(^^core::Ref<RootSet const, RootSetBrand>)
                                                    : reflect::bare_type(^^RootLends::Lend);
        if (index >= 2 || part.member == std::meta::info{} || part.type != expected) return false;
        ++index;
    }
    return index == 2;
}

// Fact 1 of the statement: no thread writes a field of a set after its make.
// No door of a set or of a borrow writes its object, the set has no
// assignment, the one mutable field of a set is its lend count, and a borrow
// reaches its set through a Ref to const.
static_assert(count_writing_functions(^^RootSet) == 0 && count_writing_functions(^^RootSetRef) == 0);
static_assert(!std::is_copy_assignable_v<RootSet> && !std::is_move_assignable_v<RootSet>);
static_assert(has_only_its_lends_mutable() && reaches_a_const_set());

// Fact 2 of the statement: the lend count takes atomic steps.
static_assert(std::is_same_v<RootLends, core::LendCount<std::uint32_t, core::LendCountStep::atomic>>);

// Fact 3 of the statement, the end of a set that refuses an open lend, is a
// fact of run time.  check_lent_end_dies of test/fixy/test_os_root_set.cpp
// ends a set while a borrow lives in a child process, and reads its fatal
// text.

}  // namespace foundation::os

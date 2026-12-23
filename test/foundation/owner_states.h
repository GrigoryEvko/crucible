#pragma once

// The states of the owners of the base, read by reflection from the home namespace
// of a layer (the roster of foundation/core/Owner.h).  members is the list that
// std::meta::members_of gives for the home.
//
//   storage_states_of(members)        each state that names the facts of its storage,
//                                     a template with some samples of its arguments
//   count_storage_states(members)     the count of them
//   count_silent_states(members)      the states that name no facts and do not say
//                                     that they hold no storage of the heap
//   count_unsampled_states(members)   the templates that no sample fits
//   proves_each_state(members)        true when each of the storage states holds the
//                                     facts of a storage state below
//
// No line of this header names an owner.  An owner of a later time puts its state
// into the home, because the roster of the owner probe asks for that, and each unit
// with a proof over the home then reads it.
//
// The unit with the proof calls members_of itself, and this header calls it for no
// home.  `loop derive walk-units` reads the check files and the headers of include/,
// and it reads no header of test/.  So it finds the walk only in the check file.
// test/layer then compiles that file again after each header of the tree, and a state
// of a new header gets the proof with no edit of a test.
//
// Facts of a storage state
//   - The facts are one of the templates of foundation/core/Storage.h, and the state
//     shows its blocks.
//   - The facts have the alignment and the secret of each element that a pointer of
//     the state names.  So an owner of an element with a secret cannot name facts
//     that deny it.
//   - The state is the sum of its members: it has no padding, and it keeps no token
//     and no right of a place.  So the door adds no byte to an owner.
//   - The state shows the block that it took (keeps_block_ of
//     foundation/core/Storage.h), at counts on the two sides of a size class, with the
//     start of each run of a block of some runs.  A constant evaluation answers this
//     for each state with one block, so a state that builds a pointer from bytes does
//     not compile here: the door gives each start.  A state that visits each of its
//     blocks takes them in its own way, and the tests of its owner hold them.
//
// Samples
//   A sample is a list of template arguments with a shape and no name of an owner:
//   nothing, a type, a type and one or two numbers, two types, one or two numbers, and
//   each of these with the place Alloc.  The last number after a type can be an
//   alignment, so it is at least the alignment of that type.  A state with arguments of
//   another shape gets no sample, and the count of the unsampled states then stops the
//   build.

#include <foundation/ByteSeal.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Storage.h>
#include <foundation/core/Zeroize.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <meta>
#include <type_traits>
#include <vector>

namespace crucible::test {

// The elements of the samples beside the scalar types: three words, a cache line, and
// a secret that no holder copies.
struct ThreeWordSample final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
};
struct alignas(64) LineSample final {
    std::uint64_t word = 0;
};
struct[[= ::foundation::core::secret_payload{}]] SecretSample final {
    std::uint64_t word = 0;

    constexpr SecretSample() noexcept {}
    SecretSample(SecretSample const&) = delete("a secret has one holder");
    SecretSample& operator=(SecretSample const&) = delete("a secret has one holder");
    constexpr SecretSample(SecretSample&& other) noexcept : word{other.word} { other.word = 0; }
    constexpr ~SecretSample() {}
};

namespace detail {

namespace door = ::foundation::core::detail;

// What a state says about its storage.
enum class StorageStatement : unsigned char {
    silent,
    no_heap_storage,
    facts,
};

template <class State>
[[nodiscard]] consteval StorageStatement read_storage_statement_() noexcept {
    if constexpr (::foundation::core::NamesItsFacts<State>) {
        return StorageStatement::facts;
    } else if constexpr (::foundation::core::HoldsNoHeapStorage<State>) {
        return StorageStatement::no_heap_storage;
    } else {
        return StorageStatement::silent;
    }
}
template <class State>
inline constexpr StorageStatement storage_statement_v = read_storage_statement_<State>();

[[nodiscard]] consteval StorageStatement statement_of(std::meta::info state) {
    return std::meta::extract<StorageStatement>(std::meta::substitute(^^storage_statement_v, {state}));
}

// The samples.  The first one that fits a template is of plain words, so a state that
// names no facts yet is read at that one alone.
[[nodiscard]] consteval std::vector<std::vector<std::meta::info>> state_samples() {
    std::vector<std::meta::info> const types{^^unsigned long,   ^^unsigned char, ^^void*,
                                             ^^ThreeWordSample, ^^LineSample,    ^^SecretSample};
    std::vector<std::size_t> const numbers{8, 64};
    std::vector<std::vector<std::meta::info>> shapes{{}};
    for (std::meta::info const type : types) {
        shapes.push_back({type});
        for (std::size_t const number : numbers) {
            if (number < std::meta::alignment_of(type)) continue;
            shapes.push_back({type, std::meta::reflect_constant(number)});
            for (std::size_t const count : numbers) {
                shapes.push_back({type, std::meta::reflect_constant(count), std::meta::reflect_constant(number)});
            }
        }
        shapes.push_back({type, ^^unsigned int});
        shapes.push_back({type, ^^unsigned char});
    }
    for (std::size_t const number : numbers) {
        shapes.push_back({std::meta::reflect_constant(number)});
        for (std::size_t const second : numbers) {
            shapes.push_back({std::meta::reflect_constant(number), std::meta::reflect_constant(second)});
        }
    }
    std::vector<std::vector<std::meta::info>> samples;
    for (std::vector<std::meta::info> const& shape : shapes) {
        samples.push_back(shape);
        samples.push_back(shape);
        samples.back().push_back(^^::foundation::core::Alloc);
    }
    return samples;
}

// True for a class or a class template, and false for each other member of a home.
[[nodiscard]] consteval bool is_state(std::meta::info member) {
    if (std::meta::is_class_template(member)) return true;
    return std::meta::is_type(member) && !std::meta::is_type_alias(member) && std::meta::is_class_type(member);
}

// The instances of a member at each sample that fits it, or at the first one alone.
[[nodiscard]] consteval std::vector<std::meta::info> instances_of(std::meta::info member, bool only_first) {
    if (!std::meta::is_class_template(member)) return {member};
    std::vector<std::meta::info> instances;
    for (std::vector<std::meta::info> const& sample : state_samples()) {
        if (!std::meta::can_substitute(member, sample)) continue;
        std::meta::info const instance = std::meta::dealias(std::meta::substitute(member, sample));
        bool is_known = false;
        for (std::meta::info const earlier : instances)
            is_known = is_known || earlier == instance;
        if (!is_known) instances.push_back(instance);
        if (only_first) break;
    }
    return instances;
}

// The alignment of the storage of the facts.
template <class Facts>
[[nodiscard]] consteval std::size_t alignment_of_facts() noexcept {
    if constexpr (door::ConstantStorage<Facts>) {
        return Facts::layout.alignment().value();
    } else {
        return Facts::layout_of(Facts::count::template constant<1>()).alignment().value();
    }
}

// The members of a class with a value, also those of each base, such as the directory of
// a SegmentList.  The walk of foundation/reflect/TypeComponents.h gives each base as a
// component with no member.
[[nodiscard]] consteval std::vector<std::meta::info> parts_of(std::meta::info type) {
    std::vector<std::meta::info> parts;
    for (::foundation::reflect::TypeNode const& component :
         ::foundation::reflect::member_components_of(::foundation::reflect::TypeNode{type, true, true})) {
        if (component.member != std::meta::info{}) {
            parts.push_back(component.member);
            continue;
        }
        for (std::meta::info const part : parts_of(component.type))
            parts.push_back(part);
    }
    return parts;
}

// True when the facts have the alignment and the secret of each element that a pointer
// of the holder names, also a pointer in an array.
template <class Holder, class Facts>
[[nodiscard]] consteval bool covers_each_pointer() {
    bool covers = true;
    template for (constexpr std::meta::info member : std::define_static_array(parts_of(^^Holder))) {
        constexpr std::meta::info type = std::meta::remove_all_extents(std::meta::type_of(member));
        if constexpr (std::meta::is_pointer_type(type)) {
            using Element = typename[:std::meta::remove_cv(std::meta::remove_pointer(type)):];
            if constexpr (!std::is_void_v<Element>) {
                covers = covers && alignof(Element) <= alignment_of_facts<Facts>();
                covers = covers && (!::foundation::core::HoldsSecret<Element> || Facts::holds_secret);
            }
        }
    }
    return covers;
}

// True when the state is the sum of its members, and no member is a token or a right.
template <class State>
[[nodiscard]] consteval bool is_sum_of_its_members() {
    std::size_t bytes = 0;
    for (std::meta::info const member : parts_of(^^State)) {
        std::meta::info const type = std::meta::dealias(std::meta::type_of(member));
        if (type == ^^::foundation::core::Alloc) return false;
        if (std::meta::has_template_arguments(type) && std::meta::template_of(type) == ^^door::PlaceRight) return false;
        if (!std::meta::is_empty_type(type)) bytes += std::meta::size_of(type);
    }
    return bytes == sizeof(State);
}

// Calls body with each count of a state with a count: the two sides of some size
// classes.
template <class Body>
constexpr void for_each_sample_count(Body const& body) noexcept {
    for (std::size_t const count : {1UL, 2UL, 7UL, 8UL, 9UL, 31UL, 32UL, 33UL, 511UL, 512UL, 513UL, 4096UL}) {
        body(count);
    }
}

// An object that gives an address in a constant evaluation: one for each run of a block,
// so two runs of one element have two addresses.  It has no definition, and no code
// reads it.
template <class Element, std::size_t Run = 0>
extern Element sample_object;

// The starts of the runs after the first one, at the sample objects.
template <class Facts, std::size_t... Others>
[[nodiscard]] constexpr typename Facts::other_starts sample_starts(std::index_sequence<Others...> /*others*/) noexcept {
    return typename Facts::other_starts{
        std::addressof(sample_object<typename Facts::template run<Others + 1>, Others + 1>)...};
}

// A block of the count, whose first element and whose other runs start at the sample
// objects.
template <class Facts>
[[nodiscard]] constexpr door::HeldBlock<Facts> sample_block(std::size_t count) noexcept {
    using Element = std::conditional_t<std::is_void_v<typename Facts::element>, unsigned char, typename Facts::element>;
    if constexpr (door::ConstantStorage<Facts>) {
        return door::HeldBlock<Facts>{std::addressof(sample_object<Element>)};
    } else if constexpr (door::SharedStorage<Facts>) {
        return door::HeldBlock<Facts>{std::addressof(sample_object<Element>), ::foundation::core::ElementCount{count},
                                      sample_starts<Facts>(std::make_index_sequence<Facts::run_count - 1>{})};
    } else {
        return door::HeldBlock<Facts>{std::addressof(sample_object<Element>), ::foundation::core::ElementCount{count}};
    }
}

// True when the state shows each block that it took.
template <class State>
[[nodiscard]] consteval bool keeps_each_block() {
    using Facts = typename State::facts;
    bool keeps = true;
    for_each_sample_count([&keeps](std::size_t count) noexcept {
        keeps = keeps && door::keeps_block_<State>(sample_block<Facts>(count));
    });
    return keeps;
}

// The facts of a storage state, one static assertion for each.
template <class State>
struct StorageStateProof final {
    static_assert(door::ConstantStorage<typename State::facts> || door::BoundedStorage<typename State::facts>,
                  "the facts of an owner state are one of the templates of foundation/core/Storage.h");
    static_assert(door::ShowsItsBlocks<State>, "an owner state that names facts shows the blocks of those facts");
    static_assert(covers_each_pointer<State, typename State::facts>(),
                  "the facts of an owner state deny the alignment or the secret of an element that the state names");
    static_assert(is_sum_of_its_members<State>(),
                  "an owner state has padding, or it keeps a token or the right of a place");

    [[nodiscard]] static consteval bool keeps_its_law() {
        if constexpr (door::ShowsOneBlock<State>) {
            return keeps_each_block<State>();
        } else {
            return true;
        }
    }
    static_assert(keeps_its_law(), "an owner state shows a different block than the one that it took");

    static constexpr bool holds = true;
};
template <class State>
inline constexpr bool state_proof_v = StorageStateProof<State>::holds;

}  // namespace detail

// The states of foundation that name no facts yet.  Each owner that moves onto the
// facts lowers the count, and no owner raises it.
inline constexpr std::size_t kSilentStates = 0;

[[nodiscard]] consteval std::vector<std::meta::info> storage_states_of(std::vector<std::meta::info> const& members) {
    std::vector<std::meta::info> states;
    for (std::meta::info const member : members) {
        if (!detail::is_state(member)) continue;
        std::vector<std::meta::info> const first = detail::instances_of(member, true);
        if (first.empty() || detail::statement_of(first.front()) != detail::StorageStatement::facts) continue;
        for (std::meta::info const instance : detail::instances_of(member, false))
            states.push_back(instance);
    }
    return states;
}

[[nodiscard]] consteval std::size_t count_storage_states(std::vector<std::meta::info> const& members) {
    return storage_states_of(members).size();
}

[[nodiscard]] consteval std::size_t count_silent_states(std::vector<std::meta::info> const& members) {
    std::size_t silent = 0;
    for (std::meta::info const member : members) {
        if (!detail::is_state(member)) continue;
        std::vector<std::meta::info> const first = detail::instances_of(member, true);
        if (!first.empty() && detail::statement_of(first.front()) == detail::StorageStatement::silent) ++silent;
    }
    return silent;
}

[[nodiscard]] consteval std::size_t count_unsampled_states(std::vector<std::meta::info> const& members) {
    std::size_t unsampled = 0;
    for (std::meta::info const member : members) {
        if (detail::is_state(member) && detail::instances_of(member, true).empty()) ++unsampled;
    }
    return unsampled;
}

[[nodiscard]] consteval bool proves_each_state(std::vector<std::meta::info> const& members) {
    for (std::meta::info const state : storage_states_of(members)) {
        if (!std::meta::extract<bool>(std::meta::substitute(^^detail::state_proof_v, {state}))) return false;
    }
    return true;
}

}  // namespace crucible::test

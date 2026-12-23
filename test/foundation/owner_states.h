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
#include <meta>
#include <type_traits>
#include <utility>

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
namespace reflect = ::foundation::reflect;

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

// True for a class or a class template, and false for each other member of a home.
[[nodiscard]] consteval bool is_state(std::meta::info member) {
    if (std::meta::is_class_template(member)) return true;
    return std::meta::is_type(member) && !std::meta::is_type_alias(member) && std::meta::is_class_type(member);
}

// Adds the instance of a template at the arguments, when they fit it and no earlier
// sample gave that instance.
template <class... Arguments>
consteval void add_instance(reflect::TypeNodeList& instances, std::meta::info member, Arguments... arguments) {
    if (!std::meta::can_substitute(member, {arguments...})) return;
    std::meta::info const instance = std::meta::dealias(std::meta::substitute(member, {arguments...}));
    for (reflect::TypeNode const& earlier : instances)
        if (earlier.type == instance) return;
    instances.push_back(reflect::TypeNode{instance});
}

// Adds the instances of one sample: the arguments, and the arguments with the place Alloc.
template <class... Arguments>
consteval void add_sample(reflect::TypeNodeList& instances, std::meta::info member, Arguments... arguments) {
    add_instance(instances, member, arguments...);
    add_instance(instances, member, arguments..., ^^::foundation::core::Alloc);
}

// Adds the samples of the leading arguments and one or two numbers, whose last one is the
// number.
template <class... Leading>
consteval void add_samples_of_number(reflect::TypeNodeList& instances, std::meta::info member, std::size_t number,
                                     Leading... leading) {
    std::meta::info const last = std::meta::reflect_constant(number);
    add_sample(instances, member, leading..., last);
    add_sample(instances, member, leading..., std::meta::reflect_constant(8UL), last);
    add_sample(instances, member, leading..., std::meta::reflect_constant(64UL), last);
}

// Adds the instances of the samples that start with the type.
consteval void add_samples_of_type(reflect::TypeNodeList& instances, std::meta::info member, std::meta::info type) {
    add_sample(instances, member, type);
    if (std::meta::alignment_of(type) <= 8) add_samples_of_number(instances, member, 8, type);
    if (std::meta::alignment_of(type) <= 64) add_samples_of_number(instances, member, 64, type);
    add_sample(instances, member, type, ^^unsigned int);
    add_sample(instances, member, type, ^^unsigned char);
}

// The instances of a member at each sample that fits it.  The first one is of plain
// words.  A class that is no template is its own instance.
[[nodiscard]] consteval reflect::TypeNodeList instances_of(std::meta::info member) {
    reflect::TypeNodeList instances;
    if (!std::meta::is_class_template(member)) {
        instances.push_back(reflect::TypeNode{member});
        return instances;
    }
    add_sample(instances, member);
    add_samples_of_type(instances, member, ^^unsigned long);
    add_samples_of_type(instances, member, ^^unsigned char);
    add_samples_of_type(instances, member, ^^void*);
    add_samples_of_type(instances, member, ^^ThreeWordSample);
    add_samples_of_type(instances, member, ^^LineSample);
    add_samples_of_type(instances, member, ^^SecretSample);
    add_samples_of_number(instances, member, 8);
    add_samples_of_number(instances, member, 64);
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
[[nodiscard]] consteval reflect::TypeNodeList parts_of(std::meta::info type) {
    reflect::TypeNodeList parts;
    for (reflect::TypeNode const& component : reflect::member_components_of(reflect::TypeNode{type, true, true})) {
        if (component.member != std::meta::info{}) {
            parts.push_back(component);
            continue;
        }
        for (reflect::TypeNode const& part : parts_of(component.type))
            parts.push_back(part);
    }
    return parts;
}

// True when the facts have the alignment and the secret of each element that a pointer
// of the holder names, also a pointer in an array.
template <class Holder, class Facts>
[[nodiscard]] consteval bool covers_each_pointer() {
    bool covers = true;
    template for (constexpr reflect::TypeNode part : std::define_static_array(parts_of(^^Holder))) {
        constexpr std::meta::info type = std::meta::remove_all_extents(std::meta::type_of(part.member));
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
    for (reflect::TypeNode const& part : parts_of(^^State)) {
        std::meta::info const type = std::meta::dealias(std::meta::type_of(part.member));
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
        __builtin_addressof(sample_object<typename Facts::template run<Others + 1>, Others + 1>)...};
}

// A block of the count, whose first element and whose other runs start at the sample
// objects.
template <class Facts>
[[nodiscard]] constexpr door::HeldBlock<Facts> sample_block(std::size_t count) noexcept {
    using Element = std::conditional_t<std::is_void_v<typename Facts::element>, unsigned char, typename Facts::element>;
    if constexpr (door::ConstantStorage<Facts>) {
        return door::HeldBlock<Facts>{__builtin_addressof(sample_object<Element>)};
    } else if constexpr (door::SharedStorage<Facts>) {
        return door::HeldBlock<Facts>{__builtin_addressof(sample_object<Element>),
                                      ::foundation::core::ElementCount{count},
                                      sample_starts<Facts>(std::make_index_sequence<Facts::run_count - 1>{})};
    } else {
        return door::HeldBlock<Facts>{__builtin_addressof(sample_object<Element>),
                                      ::foundation::core::ElementCount{count}};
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

// What one walk of a home finds.  A template without facts at its first instance is read
// at that one alone.
struct HomeReading final {
    reflect::TypeNodeList states;
    std::size_t silent = 0;
    std::size_t unsampled = 0;
};

template <class Members>
[[nodiscard]] consteval HomeReading read_home(Members const& members) {
    HomeReading reading;
    for (std::meta::info const member : members) {
        if (!is_state(member)) continue;
        reflect::TypeNodeList const instances = instances_of(member);
        if (instances.empty()) {
            ++reading.unsampled;
            continue;
        }
        StorageStatement const statement = statement_of(instances.begin()->type);
        if (statement == StorageStatement::silent) ++reading.silent;
        if (statement != StorageStatement::facts) continue;
        for (reflect::TypeNode const& instance : instances)
            reading.states.push_back(instance);
    }
    return reading;
}

}  // namespace detail

// The states of foundation that name no facts yet.  Each owner that moves onto the
// facts lowers the count, and no owner raises it.
inline constexpr std::size_t kSilentStates = 0;

template <class Members>
[[nodiscard]] consteval ::foundation::reflect::TypeNodeList storage_states_of(Members const& members) {
    return detail::read_home(members).states;
}

template <class Members>
[[nodiscard]] consteval std::size_t count_storage_states(Members const& members) {
    return detail::read_home(members).states.size();
}

template <class Members>
[[nodiscard]] consteval std::size_t count_silent_states(Members const& members) {
    return detail::read_home(members).silent;
}

template <class Members>
[[nodiscard]] consteval std::size_t count_unsampled_states(Members const& members) {
    return detail::read_home(members).unsampled;
}

template <class Members>
[[nodiscard]] consteval bool proves_each_state(Members const& members) {
    for (::foundation::reflect::TypeNode const& state : detail::read_home(members).states) {
        if (!std::meta::extract<bool>(std::meta::substitute(^^detail::state_proof_v, {state.type}))) return false;
    }
    return true;
}

}  // namespace crucible::test

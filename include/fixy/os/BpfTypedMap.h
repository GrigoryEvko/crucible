#pragma once

// The typed borrow of a map of an object.
//
//   mint_typed_bpf_map_ref<Key, Value>(map, records)
//       the borrow of the map of bytes map as a map of Key and Value, for
//       lookup_bpf_map and update_bpf_map of fixy/os/Bpf.h, or the refusal of
//       the first part that differs
//
// A program of an object gives the types of the key and of the value of its
// map in the type records of the object, and the process reads the map through
// C++ types.  The mint compares the two: a class member by member
// (find_layout_difference of fixy/os/BtfLayout.h), and an integer by its size
// and its sign.  So a change of a C struct that its C++ mirror does not follow
// is a refusal at the load, and no read of other bytes.
//
// records must be the type records that the make of map named.  An owner of a
// loaded object holds the map and its records together, so its callers cannot
// mix two objects.
//
// A per-CPU map holds one value for each possible CPU, and a typed lookup has
// the room of one, so such a map has no typed borrow.

#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfLayout.h>
#include <fixy/os/Handle.h>
#include <foundation/Lifetime.h>
#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>

#include <cstdint>

namespace fixy::bpf {

// The first part of a map that gives no typed borrow.
enum class MapTypeRefusal : std::uint8_t {
    closed_map = 1,
    per_cpu_map,
    // The make named no types, as for a map of stack traces.
    no_types,
    key_differs,
    value_differs,
};

// A key and a value that a lookup copies as bytes and that type records can
// describe.
template <class Key, class Value>
concept DescribedEntries =
    MapEntry<Key> && MapEntry<Value> && ::fixy::btf::DescribedType<Key> && ::fixy::btf::DescribedType<Value>;

namespace detail {

// The first part of map that differs from Key and Value, or no value.
// Complexity: linear in the members of Key and Value.
template <class Key, class Value>
    requires DescribedEntries<Key, Value>
[[nodiscard]] ::foundation::core::Option<MapTypeRefusal>
find_type_refusal(UntypedMap const& map, ::fixy::btf::TypeRecords const& records) noexcept {
    using ::foundation::core::some;
    if (is_per_cpu(map.type())) return some(MapTypeRefusal::per_cpu_map);
    ::fixy::btf::TypeId const none{0};
    if (map.key_type() == none || map.value_type() == none) return some(MapTypeRefusal::no_types);
    // The sizes of the kernel are the ones of the make.  A typed lookup gives
    // the room of the types, so a make whose sizes differ from its own types
    // must not pass.
    bool const has_key =
        ::fixy::btf::describes_type<Key>(records, map.key_type()) && map.key_bytes().raw() == sizeof(Key);
    if (!has_key) return some(MapTypeRefusal::key_differs);
    bool const has_value =
        ::fixy::btf::describes_type<Value>(records, map.value_type()) && map.value_bytes().raw() == sizeof(Value);
    if (!has_value) return some(MapTypeRefusal::value_differs);
    return ::foundation::core::none;
}

}  // namespace detail

// The borrow of map as a map of Key and Value, when records describe both.
// Complexity: linear in the members of Key and Value.
template <class Key, class Value>
    requires DescribedEntries<Key, Value>
[[nodiscard]] ::foundation::core::Result<MapRef<Key, Value, map_rights>, MapTypeRefusal>
mint_typed_bpf_map_ref(UntypedMap const& map CRUCIBLE_LIFETIMEBOUND, ::fixy::btf::TypeRecords const& records) noexcept {
    using ::fixy::os::detail::HandleDoor;
    for (MapTypeRefusal const refusal : detail::find_type_refusal<Key, Value>(map, records))
        return ::foundation::core::err(refusal);
    CRUCIBLE_TRY(number, HandleDoor::number_of(map.ref()).map_err(
                             [](::foundation::os::Errno /*error*/) noexcept { return MapTypeRefusal::closed_map; }));
    return HandleDoor::borrow_of_owned_number<::fixy::os::kind::BpfMap<Key, Value>, map_rights>(number.raw());
}

template <class Key, class Value>
void mint_typed_bpf_map_ref(UntypedMap const&& map, ::fixy::btf::TypeRecords const& records) =
    delete("the borrow of a temporary map dangles at the end of the full expression");

}  // namespace fixy::bpf

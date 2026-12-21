// The reads of the records and of the names of a format of the kernel ABI
// (foundation/os/AbiRecords.h).  It includes no system header.

#include <foundation/os/AbiRecords.h>

#include <foundation/core/Algorithms.h>
#include <foundation/core/Convert.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

namespace {

// True when strings holds the characters of name at offset, and one more byte
// after them.  Complexity: linear in the characters of name.
[[nodiscard]] bool has_characters_at(core::View<std::uint8_t const> strings, std::uint64_t offset,
                                     core::TextView name) noexcept {
    if (offset > strings.size() || strings.size() - offset <= name.size()) return false;
    std::uint8_t const* const first = first_of_(core::detail::BaseLayerRead{}, strings) + offset;
    std::size_t index = 0;
    for (char const character : name) {
        if (first[index] != core::bit_cast<std::uint8_t>(character)) return false;
        ++index;
    }
    return true;
}

}  // namespace

bool has_name_at(core::View<std::uint8_t const> strings, std::uint64_t offset, core::TextView name) noexcept {
    if (!has_characters_at(strings, offset, name)) return false;
    return first_of_(core::detail::BaseLayerRead{}, strings)[offset + name.size()] == 0;
}

bool has_name_prefix_at(core::View<std::uint8_t const> strings, std::uint64_t offset, core::TextView prefix) noexcept {
    if (!has_characters_at(strings, offset, prefix)) return false;
    std::uint8_t const* const first = first_of_(core::detail::BaseLayerRead{}, strings);
    for (std::uint64_t at = offset + prefix.size(); at < strings.size(); ++at) {
        if (first[at] == 0) return true;
    }
    return false;
}

bool has_bytes_at(core::View<std::uint8_t const> strings, std::uint64_t offset,
                  core::View<std::uint8_t const> start) noexcept {
    CRUCIBLE_LET_ELSE(found, strings.window(offset, start.size()), false);
    return core::equal(found, start);
}

core::Option<core::View<std::uint8_t const>> name_bytes_at(core::View<std::uint8_t const> strings,
                                                           std::uint64_t offset) noexcept {
    if (offset >= strings.size()) return core::none;
    std::uint8_t const* const first = first_of_(core::detail::BaseLayerRead{}, strings);
    for (std::uint64_t at = offset; at < strings.size(); ++at) {
        if (first[at] == 0) return strings.window(offset, at - offset);
    }
    return core::none;
}

}  // namespace foundation::os

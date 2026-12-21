#pragma once

// The reads of the records and of the names of a format of the kernel ABI,
// such as ELF or BTF, from a View of the bytes of an image.
//
//   read_record<Record>(bytes, offset)
//       a copy of the record at offset, or no value when the record crosses
//       the end of the View.  The copy needs no alignment of offset
//   has_name_at(strings, offset, name)
//       true when a table of zero-terminated names holds name at offset
//   has_name_prefix_at(strings, offset, prefix)
//       true when the name at offset starts with prefix and ends with a zero
//       inside the table
//   has_bytes_at(strings, offset, start)
//       true when the table holds the bytes start at offset, with no read of
//       the rest of the name
//   name_bytes_at(strings, offset)
//       the bytes of the name at offset, without its zero
//
// The ELF reader (foundation/os/Elf.h) and the BTF reader (fixy/os/Btf.h)
// read their records and their names with these reads.  No read reads a
// byte outside its View.  The platform is little-endian, as each format of
// the reads, so a record is a copy of its bytes.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  It includes
// no system header.

#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>

#include <cstdint>

namespace foundation::os {

// The record of type Record at offset in bytes, or no value when the record
// does not lie inside bytes.
template <class Record>
    requires(__is_trivially_copyable(Record))
[[nodiscard]] ::foundation::core::Option<Record> read_record(::foundation::core::View<std::uint8_t const> bytes,
                                                             std::uint64_t offset) noexcept {
    if (offset > bytes.size() || bytes.size() - offset < sizeof(Record)) return ::foundation::core::none;
    Record record{};
    __builtin_memcpy(&record, first_of_(::foundation::core::detail::BaseLayerRead{}, bytes) + offset, sizeof(Record));
    return ::foundation::core::Option<Record>::some(record);
}

// True when strings holds the characters of name at offset, and a zero after
// them.  Complexity: linear in the characters of name.
[[nodiscard]] bool has_name_at(::foundation::core::View<std::uint8_t const> strings, std::uint64_t offset,
                               ::foundation::core::TextView name) noexcept;

// True when strings holds the characters of prefix at offset, and a zero at
// or after their end.  Complexity: linear in the characters of the name.
[[nodiscard]] bool has_name_prefix_at(::foundation::core::View<std::uint8_t const> strings, std::uint64_t offset,
                                      ::foundation::core::TextView prefix) noexcept;

// True when strings holds the bytes of start at offset.  Complexity: linear in
// the bytes of start, whatever the length of the name at offset.
[[nodiscard]] bool has_bytes_at(::foundation::core::View<std::uint8_t const> strings, std::uint64_t offset,
                                ::foundation::core::View<std::uint8_t const> start) noexcept;

// The bytes of the name at offset of strings, without its zero, or no value
// when the name has no zero inside strings.  The bytes borrow strings.
// Complexity: linear in the bytes of the name.
[[nodiscard]] ::foundation::core::Option<::foundation::core::View<std::uint8_t const>>
name_bytes_at(::foundation::core::View<std::uint8_t const> strings, std::uint64_t offset) noexcept;

}  // namespace foundation::os

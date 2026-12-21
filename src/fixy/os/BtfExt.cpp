// The reader of the section .BTF.ext (fixy/os/BtfExt.h).  It reads its
// records with the reads of foundation/os/AbiRecords.h, and it includes no
// system header.

#include <fixy/os/BtfExt.h>

#include <foundation/core/Choice.h>
#include <foundation/os/AbiRecords.h>

#include <cstdint>

namespace fixy::btf {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

namespace {

using Bytes = core::View<std::uint8_t const>;

// The size of a header with the part of the CO-RE relocations.
constexpr std::uint64_t kRelocationHeaderBytes = sizeof(ExtHeader) + sizeof(ExtRelocationPart);

// The least size of the records of part.
[[nodiscard]] std::uint32_t least_record_bytes(ExtPart part) noexcept {
    switch (part) {
        case ExtPart::functions:
            return sizeof(FunctionRecord);
        case ExtPart::lines:
            return sizeof(LineRecord);
        case ExtPart::relocations:
        default:
            return sizeof(CoreRelocation);
    }
}

// The bytes of the part at offset of size after a header of header_bytes, or
// no value when they cross the end of bytes.
[[nodiscard]] core::Option<Bytes> part_at(Bytes bytes, std::uint32_t header_bytes, std::uint32_t offset,
                                          std::uint32_t size) noexcept {
    return bytes.window(std::uint64_t{header_bytes} + offset, size);
}

// Walks each block of the part bytes of the kind part in order, and calls
// visit with the offset of the name of its section and its run, until visit
// answers true.  Gives the refusal of a size of the records below the size
// of the record of the part, and of the first block that crosses the end of
// the part.  An empty part holds no block.  Complexity: linear in the blocks.
template <class Visit>
[[nodiscard]] core::Result<core::Unit, ExtRefusal> walk_blocks(Bytes bytes, ExtPart part, Visit&& visit) noexcept {
    if (bytes.size() == 0) return core::Unit{};
    CRUCIBLE_LET_ELSE(record_bytes, os::read_record<std::uint32_t>(bytes, 0), core::err(ExtRefusal::bad_record_size));
    if (record_bytes < least_record_bytes(part) || record_bytes % 4 != 0) {
        return core::err(ExtRefusal::bad_record_size);
    }
    std::uint64_t at = sizeof(std::uint32_t);
    while (at < bytes.size()) {
        CRUCIBLE_LET_ELSE(name, os::read_record<std::uint32_t>(bytes, at), core::err(ExtRefusal::block_past_the_part));
        CRUCIBLE_LET_ELSE(count, os::read_record<std::uint32_t>(bytes, at + 4),
                          core::err(ExtRefusal::block_past_the_part));
        std::uint64_t const run_bytes = std::uint64_t{count} * record_bytes;
        CRUCIBLE_LET_ELSE(run, bytes.window(at + 8, run_bytes), core::err(ExtRefusal::block_past_the_part));
        if (visit(name, RecordRun{.bytes = run, .record_bytes = record_bytes, .count = count})) break;
        at += 8 + run_bytes;
    }
    return core::Unit{};
}

}  // namespace

core::Result<ExtRecords::Checked, ExtRefusal> ExtRecords::check_(Bytes bytes) noexcept {
    CRUCIBLE_LET_ELSE(header, os::read_record<ExtHeader>(bytes, 0), core::err(ExtRefusal::header_past_the_bytes));
    if (header.magic != kMagic) return core::err(ExtRefusal::bad_magic);
    if (header.version != kVersion) return core::err(ExtRefusal::bad_version);
    if (header.header_bytes < sizeof(ExtHeader) || header.header_bytes > bytes.size()) {
        return core::err(ExtRefusal::bad_header_size);
    }
    ExtRelocationPart relocations{};
    if (header.header_bytes >= kRelocationHeaderBytes) {
        CRUCIBLE_LET_ELSE(part, os::read_record<ExtRelocationPart>(bytes, sizeof(ExtHeader)),
                          core::err(ExtRefusal::bad_header_size));
        relocations = part;
    }
    auto const keep_walking = [](std::uint32_t, RecordRun const&) noexcept { return false; };
    CRUCIBLE_LET_ELSE(functions, part_at(bytes, header.header_bytes, header.function_offset, header.function_bytes),
                      core::err(ExtRefusal::part_past_the_bytes));
    CRUCIBLE_TRY(functions_walked, walk_blocks(functions, ExtPart::functions, keep_walking));
    CRUCIBLE_LET_ELSE(lines, part_at(bytes, header.header_bytes, header.line_offset, header.line_bytes),
                      core::err(ExtRefusal::part_past_the_bytes));
    CRUCIBLE_TRY(lines_walked, walk_blocks(lines, ExtPart::lines, keep_walking));
    CRUCIBLE_LET_ELSE(relocation_bytes,
                      part_at(bytes, header.header_bytes, relocations.relocation_offset, relocations.relocation_bytes),
                      core::err(ExtRefusal::part_past_the_bytes));
    CRUCIBLE_TRY(relocations_walked, walk_blocks(relocation_bytes, ExtPart::relocations, keep_walking));
    static_cast<void>(functions_walked);
    static_cast<void>(lines_walked);
    static_cast<void>(relocations_walked);
    return Checked{.header = header, .relocations = relocations};
}

Bytes ExtRecords::part_bytes_(ExtPart part) const noexcept {
    switch (part) {
        case ExtPart::functions:
            return part_at(bytes_, header_.header_bytes, header_.function_offset, header_.function_bytes)
                .value_or(Bytes{});
        case ExtPart::lines:
            return part_at(bytes_, header_.header_bytes, header_.line_offset, header_.line_bytes).value_or(Bytes{});
        case ExtPart::relocations:
        default:
            return part_at(bytes_, header_.header_bytes, relocations_.relocation_offset, relocations_.relocation_bytes)
                .value_or(Bytes{});
    }
}

core::Option<RecordRun> ExtRecords::run_of(ExtPart part, TypeRecords const& names,
                                           core::TextView section) const noexcept {
    core::Option<RecordRun> found{};
    auto const is_section = [&found, &names, section](std::uint32_t name, RecordRun const& run) noexcept {
        if (!names.has_name(name, section)) return false;
        found = core::Option<RecordRun>::some(run);
        return true;
    };
    static_cast<void>(walk_blocks(part_bytes_(part), part, is_section));
    return found;
}

core::Option<RecordRun> ExtRecords::run_of(ExtPart part, TypeRecords const& names, Bytes section) const noexcept {
    core::Option<RecordRun> found{};
    auto const is_section = [&found, &names, section](std::uint32_t name, RecordRun const& run) noexcept {
        if (!names.has_name(name, section)) return false;
        found = core::Option<RecordRun>::some(run);
        return true;
    };
    static_cast<void>(walk_blocks(part_bytes_(part), part, is_section));
    return found;
}

}  // namespace fixy::btf

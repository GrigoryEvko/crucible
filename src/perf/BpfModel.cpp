// The reader of the model of a BPF object (crucible/perf/detail/BpfModel.h).
// It reads the object with the ELF reader and the BTF reader of the base, and
// it makes no call of the kernel and no call of libbpf.

#include <crucible/perf/detail/BpfModel.h>

#include <foundation/os/AbiRecords.h>
#include <foundation/os/Elf.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf::detail {

namespace bpf = ::fixy::bpf;
namespace btf = ::fixy::btf;
namespace elf = ::foundation::os::elf;
namespace os = ::foundation::os;

namespace {

using Alloc = ::foundation::effects::Alloc;
using Bytes = ::fixy::View<std::uint8_t const>;
using Status = ::fixy::Result<::fixy::Unit, ModelError>;

constexpr std::uint32_t kInstructionBytes = sizeof(bpf::Instruction);

// The relocation of a load of a 64-bit immediate: R_BPF_64_64 of the ELF ABI
// of BPF.
constexpr std::uint32_t kRelocationOfImmediate64 = 1;

// The opcode of a call, and the source register of a call of a function of
// the object (BPF_PSEUDO_CALL).
constexpr std::uint8_t kCall = 0x85;
constexpr std::uint8_t kSourceOfObjectCall = 1;

// The section index of a symbol that the object does not define (SHN_UNDEF).
constexpr std::uint16_t kUndefinedSection = 0;

// The size of a variable of the section .ksyms in the layout of the kernel.
constexpr std::uint32_t kKernelVariableBytes = 4;

// The names of the sections that the model reads.
constexpr ::fixy::TextView kTypesName = ".BTF";
constexpr ::fixy::TextView kRecordsName = ".BTF.ext";
constexpr ::fixy::TextView kMapsName = ".maps";
constexpr ::fixy::TextView kConstantsName = ".rodata";
constexpr ::fixy::TextView kKernelVariablesName = ".ksyms";
constexpr ::fixy::TextView kLicenseName = "license";

// The constant that holds the global id of the watched process
// (crucible/perf/bpf/common.h), and its size.
constexpr ::fixy::TextView kWatchedProcessName = "target_tgid";
constexpr std::uint32_t kWatchedProcessBytes = 4;

// The refusal reason of the whole object, of a section, of a symbol, and of
// the entity whose name lies at the offset name of the strings of the types.
[[nodiscard]] constexpr ModelError refuse_object(ModelRefusal reason) noexcept { return ModelError{.reason = reason}; }

[[nodiscard]] constexpr ModelError refuse_section(ModelRefusal reason, elf::SectionIndex section) noexcept {
    return ModelError{.reason = reason, .place = ModelPlace::section, .index = section.raw()};
}

[[nodiscard]] constexpr ModelError refuse_symbol(ModelRefusal reason, elf::SymbolIndex symbol) noexcept {
    return ModelError{.reason = reason, .place = ModelPlace::symbol, .index = symbol.raw()};
}

[[nodiscard]] constexpr ModelError refuse_name(ModelRefusal reason, std::uint32_t name) noexcept {
    return ModelError{.reason = reason, .place = ModelPlace::type_name, .index = name};
}

// Appends name to text, and cuts it at the room of text.  True when the whole
// name fits.  Complexity: linear in name.
[[nodiscard]] bool append_bytes(ModelName& text, Bytes name) noexcept {
    for (std::uint8_t const byte : name) {
        if (text.append(::fixy::bit_cast<char>(byte)).is_err()) return false;
    }
    return true;
}

// The name of bytes, or no value for a name that is too long.
[[nodiscard]] ::fixy::Option<ModelName> name_of(Bytes bytes) noexcept {
    ModelName name{};
    if (!append_bytes(name, bytes)) return ::fixy::none;
    return ::fixy::some(name);
}

// The image of an object and its symbol table.
struct Source final {
    elf::ElfImage image;
    elf::SectionHeader symbols{};

    [[nodiscard]] Bytes name_of_section(elf::SectionHeader const& section) const noexcept {
        return image.section_name(section).value_or(Bytes{});
    }
    [[nodiscard]] Bytes name_of_symbol(elf::Symbol const& symbol) const noexcept {
        return image.symbol_name(symbols, symbol).value_or(Bytes{});
    }
};

// The bytes of the section of name, or no value when the object has none.
[[nodiscard]] ::fixy::Option<Bytes> section_bytes(elf::ElfImage const& image, ::fixy::TextView name) noexcept {
    CRUCIBLE_LET_ELSE(index, image.find_section(name), ::fixy::none);
    CRUCIBLE_LET_ELSE(section, image.section(index), ::fixy::none);
    return image.contents(section);
}

// The first symbol table of image, or no value.  Complexity: linear in the
// sections.
[[nodiscard]] ::fixy::Option<elf::SectionHeader> find_symbols(elf::ElfImage const& image) noexcept {
    for (std::uint32_t index = 0; index < image.section_count(); ++index) {
        CRUCIBLE_LET_ELSE(section, image.section(elf::SectionIndex{index}), ::fixy::none);
        if (section.type == elf::SectionType::symbol_table) return ::fixy::some(section);
    }
    return ::fixy::none;
}

// The global symbol of the section of index whose name is the name at name of
// types.  Complexity: linear in the symbols.
[[nodiscard]] ::fixy::Option<elf::Symbol> find_variable(Source const& source, elf::SectionIndex index,
                                                        btf::TypeRecords const& types, std::uint32_t name) noexcept {
    std::uint32_t const count = source.image.symbol_count(source.symbols);
    for (std::uint32_t place = 0; place < count; ++place) {
        CRUCIBLE_LET_ELSE(symbol, source.image.symbol(source.symbols, elf::SymbolIndex{place}), ::fixy::none);
        bool const is_variable = elf::has_kind(symbol, elf::SymbolKind::object)
                              && !elf::has_binding(symbol, elf::SymbolBinding::local)
                              && std::uint32_t{symbol.section} == index.raw();
        if (is_variable && types.has_name(name, source.name_of_symbol(symbol))) return ::fixy::some(symbol);
    }
    return ::fixy::none;
}

// The layout of the data sections.

// The first integer of 32 bits of types, or no value.  Complexity: linear in
// the types.
[[nodiscard]] ::fixy::Option<btf::TypeId> find_word_type(btf::TypeRecords const& types) noexcept {
    for (std::uint32_t id = 1; id <= types.count(); ++id) {
        CRUCIBLE_LET_ELSE(type, types.type(btf::TypeId{id}), ::fixy::none);
        std::uint32_t const bits = types.integer_encoding(type).value_or(0) & 0xFFU;
        if (bits == 32) return ::fixy::some(btf::TypeId{id});
    }
    return ::fixy::none;
}

// Puts entry into the first count elements of entries, which are in the order
// of their offsets, so that the order holds.  Complexity: linear in count.
void put_in_order(::fixy::HeapArray<btf::SectionEntry>& entries, std::size_t count,
                  btf::SectionEntry const& entry) noexcept {
    std::size_t position = count;
    while (position > 0) {
        btf::SectionEntry const before = *entries.get(position - 1).expect("the position is below the count");
        if (before.offset <= entry.offset) break;
        entries.set(position, before);
        --position;
    }
    entries.set(position, entry);
}

// Makes each variable of the data section section a global integer of four
// bytes, one after the other.  A function of the kernel is no variable, and
// the model refuses it.
[[nodiscard]] Status place_kernel_variables(btf::TypeRecords& types, btf::Type const& section,
                                            ::fixy::HeapArray<btf::SectionEntry>& entries) noexcept {
    CRUCIBLE_LET_ELSE(word, find_word_type(types),
                      ::fixy::err(refuse_name(ModelRefusal::no_integer_type, section.name)));
    std::uint32_t offset = 0;
    for (std::uint32_t place = 0; place < section.record_count; ++place) {
        CRUCIBLE_LET_ELSE(entry, types.section_entry(section, place),
                          ::fixy::err(refuse_name(ModelRefusal::bad_types, section.name)));
        if (!types.set_global_variable(btf::TypeId{entry.type}, word)) {
            return ::fixy::err(refuse_name(ModelRefusal::kernel_function_not_supported, section.name));
        }
        entries.set(place, btf::SectionEntry{.type = entry.type, .offset = offset, .size = kKernelVariableBytes});
        offset += kKernelVariableBytes;
    }
    if (!types.set_section(section.id, offset, entries.view())) {
        return ::fixy::err(refuse_name(ModelRefusal::bad_types, section.name));
    }
    return ::fixy::Unit{};
}

// Gives the data section section the size of its ELF section, and each
// variable the offset of its symbol.
[[nodiscard]] Status place_variables(Source const& source, btf::TypeRecords& types, btf::Type const& section,
                                     ::fixy::HeapArray<btf::SectionEntry>& entries) noexcept {
    for (std::uint32_t index = 0; index < source.image.section_count(); ++index) {
        elf::SectionIndex const place_of_header{index};
        CRUCIBLE_LET_ELSE(header, source.image.section(place_of_header),
                          ::fixy::err(refuse_section(ModelRefusal::record_past_the_bytes, place_of_header)));
        if (!types.has_name(section.name, source.name_of_section(header))) continue;
        for (std::uint32_t place = 0; place < section.record_count; ++place) {
            CRUCIBLE_LET_ELSE(entry, types.section_entry(section, place),
                              ::fixy::err(refuse_name(ModelRefusal::bad_types, section.name)));
            CRUCIBLE_LET_ELSE(variable, types.type(btf::TypeId{entry.type}),
                              ::fixy::err(refuse_name(ModelRefusal::bad_types, section.name)));
            CRUCIBLE_LET_ELSE(symbol, find_variable(source, place_of_header, types, variable.name),
                              ::fixy::err(refuse_name(ModelRefusal::variable_without_symbol, variable.name)));
            CRUCIBLE_LET_ELSE(offset, ::fixy::narrow<std::uint32_t>(symbol.value),
                              ::fixy::err(refuse_name(ModelRefusal::record_past_the_bytes, variable.name)));
            put_in_order(entries, place, btf::SectionEntry{.type = entry.type, .offset = offset, .size = entry.size});
        }
        CRUCIBLE_LET_ELSE(size, ::fixy::narrow<std::uint32_t>(header.size),
                          ::fixy::err(refuse_section(ModelRefusal::record_past_the_bytes, place_of_header)));
        if (!types.set_section(section.id, size, entries.view())) {
            return ::fixy::err(refuse_name(ModelRefusal::bad_types, section.name));
        }
        return ::fixy::Unit{};
    }
    return ::fixy::err(refuse_name(ModelRefusal::data_section_without_bytes, section.name));
}

// Gives each data section of types the layout that the kernel takes.
// Complexity: linear in the types, and in the symbols for each variable.
[[nodiscard]] Status place_data_sections(Alloc alloc, Source const& source, btf::TypeRecords& types) noexcept {
    for (std::uint32_t id = 1; id <= types.count(); ++id) {
        CRUCIBLE_LET_ELSE(section, types.type(btf::TypeId{id}), ::fixy::err(refuse_object(ModelRefusal::bad_types)));
        if (section.kind != btf::Kind::data_section) continue;
        CRUCIBLE_LET_ELSE(
            entries,
            ::fixy::try_mint_heap_array_zeroed<btf::SectionEntry>(alloc, ::fixy::ElementCount{section.record_count})
                .ok(),
            ::fixy::err(refuse_name(ModelRefusal::no_storage, section.name)));
        bool const is_of_the_kernel = types.has_name(section.name, kKernelVariablesName);
        CRUCIBLE_TRY(_, is_of_the_kernel ? place_kernel_variables(types, section, entries)
                                         : place_variables(source, types, section, entries));
    }
    return ::fixy::Unit{};
}

// The maps.

// The attributes of a map definition, by the names that a program gives them.
enum class MapAttribute : std::uint8_t {
    type,
    max_entries,
    map_flags,
    key_size,
    value_size,
    key,
    value,
};

// The attribute of the name at name of types, or no value for a name of no
// attribute.  Complexity: linear in the attributes.
[[nodiscard]] ::fixy::Option<MapAttribute> attribute_of(btf::TypeRecords const& types, std::uint32_t name) noexcept {
    ::fixy::Option<MapAttribute> found{};
    ::fixy::for_each_enumerator_text<MapAttribute>([&](MapAttribute attribute, ::fixy::TextView text) noexcept {
        if (types.has_name(name, text)) found = ::fixy::some(attribute);
    });
    return found;
}

// The type that the member member points to, or no value for a type that the
// records do not have.  A definition gives a type as a member of the type
// pointer to it (__type of bpf_helpers.h).
[[nodiscard]] ::fixy::Option<btf::TypeId> pointed_type(btf::TypeRecords const& types,
                                                       btf::Member const& member) noexcept {
    CRUCIBLE_LET_ELSE(pointer, types.type(btf::TypeId{member.type}), ::fixy::none);
    if (pointer.kind != btf::Kind::pointer) return ::fixy::none;
    return types.type(btf::TypeId{pointer.size_or_type}).map([](btf::Type type) noexcept { return type.id; });
}

// The number of the member member.  A definition gives a number as the count
// of an array that the member points to (__uint of bpf_helpers.h).
[[nodiscard]] ::fixy::Option<std::uint32_t> pointed_number(btf::TypeRecords const& types,
                                                           btf::Member const& member) noexcept {
    CRUCIBLE_LET_ELSE(id, pointed_type(types, member), ::fixy::none);
    CRUCIBLE_LET_ELSE(type, types.type(id), ::fixy::none);
    CRUCIBLE_LET_ELSE(array, types.array(type), ::fixy::none);
    return ::fixy::some(array.count);
}

// The flags of the bits word, or no value for a bit that the door does not
// name.
[[nodiscard]] ::fixy::Option<bpf::MapFlags> flags_of(std::uint32_t word) noexcept {
    bpf::MapFlags flags = bpf::MapFlags::none;
    std::uint32_t left = word;
    ::fixy::for_each_enumerator_text<bpf::MapFlags>([&](bpf::MapFlags flag, ::fixy::TextView /*name*/) noexcept {
        std::uint32_t const bit = std::to_underlying(flag);
        if ((left & bit) == 0) return;
        flags = flags | flag;
        left &= ~bit;
    });
    if (left != 0) return ::fixy::none;
    return ::fixy::some(flags);
}

// Gives room the size bytes.  False when room holds another size: a definition
// can give the type and the size of a key, and both must agree.
[[nodiscard]] bool set_size(::fixy::ByteCount& room, std::uint64_t bytes) noexcept {
    bool const is_free = room == ::fixy::ByteCount{0} || room == ::fixy::ByteCount{bytes};
    if (is_free) room = ::fixy::ByteCount{bytes};
    return is_free;
}

// Reads the attribute member of a definition into map.
[[nodiscard]] Status read_attribute(btf::TypeRecords const& types, btf::Member const& member,
                                    MapDefinition& map) noexcept {
    ModelError const broken = refuse_name(ModelRefusal::map_attribute_broken, member.name);
    CRUCIBLE_LET_ELSE(attribute, attribute_of(types, member.name),
                      ::fixy::err(refuse_name(ModelRefusal::map_attribute_unknown, member.name)));
    if (attribute == MapAttribute::key || attribute == MapAttribute::value) {
        CRUCIBLE_LET_ELSE(type, pointed_type(types, member), ::fixy::err(broken));
        CRUCIBLE_LET_ELSE(size, types.size_of(type), ::fixy::err(broken));
        bool const is_key = attribute == MapAttribute::key;
        (is_key ? map.key : map.value) = type;
        if (!set_size(is_key ? map.key_bytes : map.value_bytes, size)) return ::fixy::err(broken);
        return ::fixy::Unit{};
    }
    CRUCIBLE_LET_ELSE(number, pointed_number(types, member), ::fixy::err(broken));
    switch (attribute) {
        case MapAttribute::type: {
            CRUCIBLE_LET_ELSE(type, ::fixy::enum_from<bpf::UntypedMapType>(number),
                              ::fixy::err(refuse_name(ModelRefusal::map_type_unknown, member.name)));
            map.type = type;
            return ::fixy::Unit{};
        }
        case MapAttribute::map_flags: {
            CRUCIBLE_LET_ELSE(flags, flags_of(number),
                              ::fixy::err(refuse_name(ModelRefusal::map_flag_unknown, member.name)));
            map.flags = flags;
            return ::fixy::Unit{};
        }
        case MapAttribute::max_entries:
            map.entries = bpf::EntryCount{number};
            return ::fixy::Unit{};
        case MapAttribute::key_size:
            if (!set_size(map.key_bytes, number)) return ::fixy::err(broken);
            return ::fixy::Unit{};
        case MapAttribute::value_size:
            if (!set_size(map.value_bytes, number)) return ::fixy::err(broken);
            return ::fixy::Unit{};
        case MapAttribute::key:
        case MapAttribute::value:
        default:
            ::fixy::unreachable();
    }
}

// The definition of the variable id of the section .maps: a struct whose members
// are the attributes of the map.
[[nodiscard]] ::fixy::Result<MapDefinition, ModelError> read_map(btf::TypeRecords const& types,
                                                                 btf::TypeId id) noexcept {
    CRUCIBLE_LET_ELSE(variable, types.type(id), ::fixy::err(refuse_object(ModelRefusal::bad_types)));
    CRUCIBLE_LET_ELSE(name, name_of(types.name_bytes(variable.name).value_or(Bytes{})),
                      ::fixy::err(refuse_name(ModelRefusal::name_too_long, variable.name)));
    ModelError const undefined = refuse_name(ModelRefusal::map_without_definition, variable.name);
    CRUCIBLE_LET_ELSE(definition_id, types.skip_qualifiers(btf::TypeId{variable.size_or_type}), ::fixy::err(undefined));
    CRUCIBLE_LET_ELSE(definition, types.type(definition_id), ::fixy::err(undefined));
    if (definition.kind != btf::Kind::structure) return ::fixy::err(undefined);
    MapDefinition map{.name = name};
    for (std::uint32_t place = 0; place < definition.record_count; ++place) {
        CRUCIBLE_LET_ELSE(member, types.member(definition, place), ::fixy::err(undefined));
        CRUCIBLE_TRY(_, read_attribute(types, member, map));
    }
    return map;
}

// Appends each map of the section .maps to the maps of model.
[[nodiscard]] Status read_defined_maps(Alloc alloc, Source const& source, ObjectModel& model) noexcept {
    CRUCIBLE_LET_ELSE(index, source.image.find_section(kMapsName), ::fixy::Unit{});
    ModelError const undefined = refuse_section(ModelRefusal::map_without_definition, index);
    CRUCIBLE_LET_ELSE(id, model.types.find(btf::Kind::data_section, kMapsName), ::fixy::err(undefined));
    CRUCIBLE_LET_ELSE(section, model.types.type(id), ::fixy::err(undefined));
    for (std::uint32_t place = 0; place < section.record_count; ++place) {
        CRUCIBLE_LET_ELSE(entry, model.types.section_entry(section, place), ::fixy::err(undefined));
        CRUCIBLE_TRY(map, read_map(model.types, btf::TypeId{entry.type}));
        model.maps.append(alloc, ObjectMap{map, Bytes{}});
    }
    return ::fixy::Unit{};
}

// The place of the watched process in the constants of map, the map at place, or
// no value for constants that name no process.  A constant of that name that is no
// word of 4 bytes inside the constants gives a refusal, because a write of the id
// would change a different constant.  Complexity: linear in the constants.
[[nodiscard]] ::fixy::Result<::fixy::Option<MapByte>, ModelError>
find_watched_process(btf::TypeRecords const& types, ObjectMap const& map, MapPlace place) noexcept {
    CRUCIBLE_LET_ELSE(section, types.type(map.value), ::fixy::Option<MapByte>{});
    if (section.kind != btf::Kind::data_section) return ::fixy::Option<MapByte>{};
    ModelError const broken = refuse_name(ModelRefusal::bad_types, section.name);
    for (std::uint32_t record = 0; record < section.record_count; ++record) {
        CRUCIBLE_LET_ELSE(entry, types.section_entry(section, record), ::fixy::err(broken));
        CRUCIBLE_LET_ELSE(variable, types.type(btf::TypeId{entry.type}), ::fixy::err(broken));
        if (!types.has_name(variable.name, kWatchedProcessName)) continue;
        bool const is_word =
            entry.size == kWatchedProcessBytes && map.constants.window(entry.offset, kWatchedProcessBytes).is_some();
        if (!is_word) return ::fixy::err(refuse_name(ModelRefusal::watched_process_broken, variable.name));
        return ::fixy::some(MapByte{.map = place, .offset = entry.offset});
    }
    return ::fixy::Option<MapByte>{};
}

// Appends the map of the constants to the maps of model, when the object has
// constants, and finds the watched process in them.
[[nodiscard]] Status read_constants(Alloc alloc, Source const& source, ObjectModel& model) noexcept {
    Bytes const constants = section_bytes(source.image, kConstantsName).value_or(Bytes{});
    if (constants.is_empty()) return ::fixy::Unit{};
    ObjectMap map{
        MapDefinition{.type = bpf::UntypedMapType::array,
                      .entries = bpf::EntryCount{1},
                      .flags = bpf::MapFlags::read_only_program,
                      .key_bytes = ::fixy::ByteCount{sizeof(std::uint32_t)},
                      .value_bytes = ::fixy::ByteCount{constants.size()},
                      .value = model.types.find(btf::Kind::data_section, kConstantsName).value_or(btf::TypeId{0})},
        constants};
    if (map.name.append(kConstantsName).is_err()) ::fixy::fatal("the name .rodata fits in a name of a model");
    MapPlace const place{::fixy::wrapping_narrow<std::uint32_t>(model.maps.size())};
    CRUCIBLE_TRY(watched, find_watched_process(model.types, map, place));
    model.watched_process = watched;
    model.maps.append(alloc, map);
    return ::fixy::Unit{};
}

// The programs.

// The program type and the attach of the sections of a name.  With an event,
// name is the start of the name of the section, and the rest names the event.  side
// counts for a program of many functions alone.
struct SectionForm final {
    ::fixy::TextView name{};
    bpf::ProgramType type = bpf::ProgramType::syscall;
    bpf::ExpectedAttach attach = bpf::ExpectedAttach::none;
    bpf::FunctionSide side = bpf::FunctionSide::entry;
    bool has_event = false;
};

constexpr ::fixy::FixedArray<SectionForm, 12> kSectionForms{
    SectionForm{.name = "tracepoint/", .type = bpf::ProgramType::tracepoint, .has_event = true},
    SectionForm{.name = "tp_btf/",
                .type = bpf::ProgramType::tracing,
                .attach = bpf::ExpectedAttach::raw_tracepoint,
                .has_event = true},
    SectionForm{.name = "fentry.multi/",
                .type = bpf::ProgramType::tracing,
                .attach = bpf::ExpectedAttach::function_entries,
                .side = bpf::FunctionSide::entry,
                .has_event = true},
    SectionForm{.name = "fexit.multi/",
                .type = bpf::ProgramType::tracing,
                .attach = bpf::ExpectedAttach::function_exits,
                .side = bpf::FunctionSide::exit,
                .has_event = true},
    SectionForm{.name = "kprobe.multi/",
                .type = bpf::ProgramType::kprobe,
                .attach = bpf::ExpectedAttach::many_functions,
                .side = bpf::FunctionSide::entry,
                .has_event = true},
    SectionForm{.name = "kretprobe.multi/",
                .type = bpf::ProgramType::kprobe,
                .attach = bpf::ExpectedAttach::many_functions,
                .side = bpf::FunctionSide::exit,
                .has_event = true},
    SectionForm{.name = "tc", .type = bpf::ProgramType::sched_cls},
    SectionForm{.name = "xdp", .type = bpf::ProgramType::xdp},
    SectionForm{.name = "sockops", .type = bpf::ProgramType::sock_ops},
    SectionForm{.name = "sk_msg", .type = bpf::ProgramType::sk_msg},
    SectionForm{.name = "perf_event", .type = bpf::ProgramType::perf_event},
    SectionForm{.name = "syscall", .type = bpf::ProgramType::syscall},
};

// The type, the attach and the event of the programs of the section section
// of index, as a program with no name and no instructions.  Complexity: linear
// in the forms.
[[nodiscard]] ::fixy::Result<ObjectProgram, ModelError> read_section_form(Source const& source, elf::SectionIndex index,
                                                                          elf::SectionHeader const& section) noexcept {
    Bytes const name = source.name_of_section(section);
    ModelError const unknown = refuse_section(ModelRefusal::program_section_unknown, index);
    for (SectionForm const& form : kSectionForms.view()) {
        bool const is_of_the_form = form.has_event ? source.image.has_section_prefix(section, form.name)
                                                   : source.image.is_section_named(section, form.name);
        if (!is_of_the_form) continue;
        ObjectProgram program{.type = form.type, .attach = form.attach, .side = form.side, .section = name};
        if (!form.has_event) return program;
        Bytes const event = name.window(form.name.size(), name.size() - form.name.size()).value_or(Bytes{});
        if (event.is_empty()) return ::fixy::err(unknown);
        CRUCIBLE_LET_ELSE(event_name, name_of(event), ::fixy::err(refuse_section(ModelRefusal::name_too_long, index)));
        program.event = event_name;
        return program;
    }
    return ::fixy::err(unknown);
}

// True when an instruction of instructions calls a function of the object.
// Complexity: linear in the instructions.
[[nodiscard]] bool calls_object_function(Bytes instructions) noexcept {
    for (std::size_t offset = 0; offset < instructions.size(); offset += kInstructionBytes) {
        bpf::Instruction const instruction =
            os::read_record<bpf::Instruction>(instructions, offset).value_or(bpf::Instruction{});
        if (instruction.opcode == kCall && bpf::source_register_of(instruction) == kSourceOfObjectCall) return true;
    }
    return false;
}

// The program of the function symbol symbol of index, whose section has the
// form form and holds the bytes text.
[[nodiscard]] ::fixy::Result<ObjectProgram, ModelError> read_program(Source const& source, ObjectProgram const& form,
                                                                     Bytes text, elf::SymbolIndex index,
                                                                     elf::Symbol const& symbol) noexcept {
    ModelError const past = refuse_symbol(ModelRefusal::program_past_the_section, index);
    CRUCIBLE_LET_ELSE(name, name_of(source.name_of_symbol(symbol)),
                      ::fixy::err(refuse_symbol(ModelRefusal::name_too_long, index)));
    CRUCIBLE_LET_ELSE(first, ::fixy::narrow<std::uint32_t>(symbol.value), ::fixy::err(past));
    CRUCIBLE_LET_ELSE(instructions, text.window(symbol.value, symbol.size), ::fixy::err(past));
    bool const is_whole =
        !instructions.is_empty() && first % kInstructionBytes == 0 && instructions.size() % kInstructionBytes == 0;
    if (!is_whole) return ::fixy::err(past);
    // A local function is a function that a program of the object calls.
    if (elf::has_binding(symbol, elf::SymbolBinding::local) || calls_object_function(instructions)) {
        return ::fixy::err(refuse_symbol(ModelRefusal::function_call_not_supported, index));
    }
    ObjectProgram program = form;
    program.name = name;
    program.first = first;
    program.instructions = instructions;
    return program;
}

// Appends each program of the section section of index to the programs of
// model.  Complexity: linear in the symbols and in the instructions.
[[nodiscard]] Status read_programs(Alloc alloc, Source const& source, elf::SectionIndex index,
                                   elf::SectionHeader const& section, ObjectModel& model) noexcept {
    CRUCIBLE_TRY(form, read_section_form(source, index, section));
    CRUCIBLE_LET_ELSE(text, source.image.contents(section),
                      ::fixy::err(refuse_section(ModelRefusal::record_past_the_bytes, index)));
    std::uint32_t const count = source.image.symbol_count(source.symbols);
    for (std::uint32_t place = 0; place < count; ++place) {
        elf::SymbolIndex const symbol_index{place};
        CRUCIBLE_LET_ELSE(symbol, source.image.symbol(source.symbols, symbol_index),
                          ::fixy::err(refuse_symbol(ModelRefusal::record_past_the_bytes, symbol_index)));
        bool const is_of_the_section =
            elf::has_kind(symbol, elf::SymbolKind::function) && std::uint32_t{symbol.section} == index.raw();
        if (!is_of_the_section) continue;
        CRUCIBLE_TRY(program, read_program(source, form, text, symbol_index, symbol));
        model.programs.append(alloc, program);
    }
    return ::fixy::Unit{};
}

// The uses.

// The place of the map of name in the maps of model.  Complexity: linear in
// the maps.
[[nodiscard]] ::fixy::Option<MapPlace> find_map(ObjectModel const& model, ::fixy::TextView name) noexcept {
    std::uint32_t place = 0;
    for (ObjectMap const& map : model.maps) {
        if (map.name.view() == name) return ::fixy::some(MapPlace{place});
        ++place;
    }
    return ::fixy::none;
}

// The variable of the section .ksyms whose name is name.  Complexity: linear
// in the types and in the variables.
[[nodiscard]] ::fixy::Option<btf::TypeId> find_kernel_variable(btf::TypeRecords const& types, Bytes name) noexcept {
    CRUCIBLE_LET_ELSE(id, types.find(btf::Kind::data_section, kKernelVariablesName), ::fixy::none);
    CRUCIBLE_LET_ELSE(section, types.type(id), ::fixy::none);
    for (std::uint32_t place = 0; place < section.record_count; ++place) {
        CRUCIBLE_LET_ELSE(entry, types.section_entry(section, place), ::fixy::none);
        CRUCIBLE_LET_ELSE(variable, types.type(btf::TypeId{entry.type}), ::fixy::none);
        if (types.has_name(variable.name, name)) return ::fixy::some(variable.id);
    }
    return ::fixy::none;
}

// What symbol names, for an instruction whose immediate is addend, or no value
// for a symbol of no map, no constant and no variable of the kernel.  The
// compiler leaves the offset inside the section in the immediate when it names
// the section in place of a variable.
[[nodiscard]] ::fixy::Option<UseTarget> read_target(Source const& source, ObjectModel const& model,
                                                    elf::Symbol const& symbol, std::uint64_t addend) noexcept {
    Bytes const name = source.name_of_symbol(symbol);
    if (symbol.section == kUndefinedSection) {
        CRUCIBLE_LET_ELSE(variable, find_kernel_variable(model.types, name), ::fixy::none);
        return ::fixy::some(UseTarget{KernelVariable{.variable = variable}});
    }
    CRUCIBLE_LET_ELSE(section, source.image.section(elf::SectionIndex{symbol.section}), ::fixy::none);
    if (source.image.is_section_named(section, kMapsName)) {
        CRUCIBLE_LET_ELSE(map_name, name_of(name), ::fixy::none);
        CRUCIBLE_LET_ELSE(map, find_map(model, map_name.view()), ::fixy::none);
        if (addend != 0) return ::fixy::none;
        return ::fixy::some(UseTarget{WholeMap{.map = map}});
    }
    if (!source.image.is_section_named(section, kConstantsName)) return ::fixy::none;
    CRUCIBLE_LET_ELSE(map, find_map(model, kConstantsName), ::fixy::none);
    CRUCIBLE_LET_ELSE(byte, ::fixy::checked_add(symbol.value, addend), ::fixy::none);
    if (byte >= section.size) return ::fixy::none;
    CRUCIBLE_LET_ELSE(offset, ::fixy::narrow<std::uint32_t>(byte), ::fixy::none);
    return ::fixy::some(UseTarget{MapByte{.map = map, .offset = offset}});
}

// The place in the programs of model, from the place first_program, of the
// program that holds the byte offset of their section.  Complexity: linear in
// those programs.
[[nodiscard]] ::fixy::Option<ProgramPlace> find_program(ObjectModel const& model, std::uint32_t first_program,
                                                        std::uint64_t offset) noexcept {
    std::uint32_t const count = ::fixy::wrapping_narrow<std::uint32_t>(model.programs.size());
    for (std::uint32_t place = first_program; place < count; ++place) {
        ObjectProgram const& program = *model.programs.get(place).expect("the place is below the count");
        bool const holds_byte = offset >= program.first && offset - program.first < program.instructions.size();
        if (holds_byte) return ::fixy::some(ProgramPlace{place});
    }
    return ::fixy::none;
}

// Appends the use of each relocation of the section relocations of index to
// the uses of model.  The programs of the section that it changes start at
// the place first_program.  Complexity: linear in the relocations, and for
// each one in the maps and in those programs.
[[nodiscard]] Status read_uses(Alloc alloc, Source const& source, elf::SectionIndex index,
                               elf::SectionHeader const& relocations, std::uint32_t first_program,
                               ObjectModel& model) noexcept {
    std::uint32_t const count = source.image.relocation_count(relocations);
    for (std::uint32_t entry = 0; entry < count; ++entry) {
        CRUCIBLE_LET_ELSE(relocation, source.image.relocation(relocations, entry),
                          ::fixy::err(refuse_section(ModelRefusal::record_past_the_bytes, index)));
        if (elf::type_of(relocation) != kRelocationOfImmediate64) {
            return ::fixy::err(refuse_section(ModelRefusal::relocation_unknown, index));
        }
        CRUCIBLE_LET_ELSE(place, find_program(model, first_program, relocation.offset),
                          ::fixy::err(refuse_section(ModelRefusal::relocation_past_the_programs, index)));
        ObjectProgram const& program = *model.programs.get(place.raw()).expect("the search gives a place of the list");
        std::uint32_t const offset = ::fixy::wrapping_narrow<std::uint32_t>(relocation.offset) - program.first;
        // The load takes two instructions.  A pair past the end of the program
        // reads as two zero instructions, which are no load.
        bpf::InstructionPair const load =
            os::read_record<bpf::InstructionPair>(program.instructions, offset).value_or(bpf::InstructionPair{});
        if (offset % kInstructionBytes != 0 || !bpf::is_plain_immediate_load(load)) {
            return ::fixy::err(refuse_section(ModelRefusal::relocation_of_another_instruction, index));
        }
        std::uint64_t const addend =
            std::uint64_t{load.first.immediate} | (std::uint64_t{load.second.immediate} << 32U);
        elf::SymbolIndex const symbol_index = elf::symbol_of(relocation);
        ModelError const unknown = refuse_symbol(ModelRefusal::relocation_symbol_unknown, symbol_index);
        CRUCIBLE_LET_ELSE(symbol, source.image.symbol(source.symbols, symbol_index), ::fixy::err(unknown));
        CRUCIBLE_LET_ELSE(target, read_target(source, model, symbol, addend), ::fixy::err(unknown));
        model.uses.append(
            alloc,
            ObjectUse{.program = place, .instruction = InstructionPlace{offset / kInstructionBytes}, .target = target});
    }
    return ::fixy::Unit{};
}

// The sections.

// True when the model reads the bytes of the data section section, or when
// the section gives the programs no byte.
[[nodiscard]] bool is_known_data(Source const& source, elf::SectionHeader const& section) noexcept {
    if (section.size == 0 || !elf::has_flag(section, elf::SectionFlag::allocate)) return true;
    return source.image.is_section_named(section, kMapsName) || source.image.is_section_named(section, kConstantsName)
        || source.image.is_section_named(section, kLicenseName);
}

// Reads the programs and the uses of the section section of index into model.
// The header comes by value, because the model keeps bytes of the object and no
// part of a header.  Complexity: linear in the sections, in the symbols and in
// the relocations.
[[nodiscard]] Status read_section(Alloc alloc, Source const& source, elf::SectionIndex index,
                                  elf::SectionHeader section, ObjectModel& model) noexcept {
    std::uint32_t const first_program = ::fixy::wrapping_narrow<std::uint32_t>(model.programs.size());
    CRUCIBLE_TRY(_, read_programs(alloc, source, index, section, model));
    for (std::uint32_t place = 0; place < source.image.section_count(); ++place) {
        elf::SectionIndex const relocations_index{place};
        CRUCIBLE_LET_ELSE(relocations, source.image.section(relocations_index),
                          ::fixy::err(refuse_section(ModelRefusal::record_past_the_bytes, relocations_index)));
        if (relocations.info != index.raw()) continue;
        if (relocations.type == elf::SectionType::relocations_with_addends) {
            return ::fixy::err(refuse_section(ModelRefusal::relocation_unknown, relocations_index));
        }
        if (relocations.type != elf::SectionType::relocations) continue;
        CRUCIBLE_TRY(_, read_uses(alloc, source, relocations_index, relocations, first_program, model));
    }
    return ::fixy::Unit{};
}

// The name at the offset name of the strings of the type records of image, or
// no value.  The read of the name of a refusal has no TypeRecords, because the
// refusal can be one of those records.
[[nodiscard]] ::fixy::Option<Bytes> read_type_name(elf::ElfImage const& image, std::uint32_t name) noexcept {
    CRUCIBLE_LET_ELSE(types, section_bytes(image, kTypesName), ::fixy::none);
    CRUCIBLE_LET_ELSE(header, os::read_record<btf::Header>(types, 0), ::fixy::none);
    return os::name_bytes_at(types, std::uint64_t{header.header_bytes} + header.string_offset + name);
}

// The bytes of the name of the place of error, or no value.
[[nodiscard]] ::fixy::Option<Bytes> read_place_name(elf::ElfImage const& image, ModelError error) noexcept {
    switch (error.place) {
        case ModelPlace::section: {
            CRUCIBLE_LET_ELSE(section, image.section(elf::SectionIndex{error.index}), ::fixy::none);
            return image.section_name(section);
        }
        case ModelPlace::symbol: {
            CRUCIBLE_LET_ELSE(symbols, find_symbols(image), ::fixy::none);
            CRUCIBLE_LET_ELSE(symbol, image.symbol(symbols, elf::SymbolIndex{error.index}), ::fixy::none);
            return image.symbol_name(symbols, symbol);
        }
        case ModelPlace::type_name:
            return read_type_name(image, error.index);
        case ModelPlace::whole_object:
        default:
            return ::fixy::none;
    }
}

}  // namespace

::fixy::Result<ObjectModel, ModelError> read_object_model(::foundation::effects::Alloc alloc,
                                                          ::fixy::View<std::uint8_t const> bytes) noexcept {
    CRUCIBLE_LET_ELSE(image, elf::ElfImage::read(bytes, elf::FileType::relocatable, elf::Machine::bpf),
                      ::fixy::err(refuse_object(ModelRefusal::not_an_object)));
    CRUCIBLE_LET_ELSE(symbols, find_symbols(image), ::fixy::err(refuse_object(ModelRefusal::no_symbols)));
    CRUCIBLE_LET_ELSE(type_bytes, section_bytes(image, kTypesName), ::fixy::err(refuse_object(ModelRefusal::no_types)));
    CRUCIBLE_LET_ELSE(types, btf::TypeRecords::read(alloc, type_bytes),
                      ::fixy::err(refuse_object(ModelRefusal::bad_types)));
    CRUCIBLE_LET_ELSE(record_bytes, section_bytes(image, kRecordsName),
                      ::fixy::err(refuse_object(ModelRefusal::no_records)));
    CRUCIBLE_LET_ELSE(records, btf::ExtRecords::read(record_bytes),
                      ::fixy::err(refuse_object(ModelRefusal::bad_records)));
    CRUCIBLE_LET_ELSE(license_bytes, section_bytes(image, kLicenseName),
                      ::fixy::err(refuse_object(ModelRefusal::no_license)));
    CRUCIBLE_LET_ELSE(license_name, os::name_bytes_at(license_bytes, 0),
                      ::fixy::err(refuse_object(ModelRefusal::no_license)));
    CRUCIBLE_LET_ELSE(license, name_of(license_name), ::fixy::err(refuse_object(ModelRefusal::no_license)));

    Source const source{.image = image, .symbols = symbols};
    ObjectModel model{.types = std::move(types), .records = records, .license = license};
    CRUCIBLE_TRY(_, place_data_sections(alloc, source, model.types));
    CRUCIBLE_TRY(_, read_defined_maps(alloc, source, model));
    CRUCIBLE_TRY(_, read_constants(alloc, source, model));
    for (std::uint32_t place = 0; place < image.section_count(); ++place) {
        elf::SectionIndex const index{place};
        CRUCIBLE_LET_ELSE(section, image.section(index),
                          ::fixy::err(refuse_section(ModelRefusal::record_past_the_bytes, index)));
        bool const has_instructions = elf::has_flag(section, elf::SectionFlag::instructions);
        if (!has_instructions && !is_known_data(source, section)) {
            return ::fixy::err(refuse_section(ModelRefusal::data_not_supported, index));
        }
        if (!has_instructions || section.size == 0) continue;
        CRUCIBLE_TRY(_, read_section(alloc, source, index, section, model));
    }
    return model;
}

ModelName name_model_place(::fixy::View<std::uint8_t const> bytes, ModelError error) noexcept {
    ModelName name{};
    CRUCIBLE_LET_ELSE(image, elf::ElfImage::read(bytes, elf::FileType::relocatable, elf::Machine::bpf), name);
    // A name that is too long is the reason of some refusals, and the text
    // then holds the start of the name.
    static_cast<void>(append_bytes(name, read_place_name(image, error).value_or(Bytes{})));
    return name;
}

}  // namespace crucible::perf::detail

// The model of each embedded BPF object (crucible/perf/detail/BpfModel.h) is
// what libbpf reads from the same bytes.
//
// bpf_object__open_mem reads an object and makes no call of the kernel, so the
// test needs no capability and runs on each host.  For each of the 35 objects
// the test compares:
//   - each map: its name, type, sizes, entries and flags, and the ids of the
//     types of its key and of its value
//   - each program: its name, section, type and attach, and each byte of its
//     instructions
//   - the type records with the layout of the data sections, byte for byte
// Both sides hold the same count of maps and of programs, so no part of one
// side is left out.
//
// The stated differences
//   - libbpf names the map of the constants after the object, and the model
//     names it .rodata.  libbpf also makes it mappable, so that a process can
//     map the constants.  The model does not, because no process maps them.
//   - libbpf gives an attach type to a program of the types xdp, sock_ops and
//     sk_msg, which the kernel does not need at a load.  The door has no such
//     value, so the test compares the attach only for a tracing program.
//   - libbpf 1.6 does not know the sections fentry.multi and fexit.multi, so it
//     gives their programs no type and no attach.  The test then compares the
//     rest, and test_os_bpf compares the two words with the kernel header.

#include <crucible/perf/detail/BpfModel.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>

#include "bpf_embedded_objects.h"
#include "bpf_object_model.h"
#include "libbpf_oracle.h"

#include <bpf/btf.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace perf = crucible::perf::detail;

namespace {

namespace bpf = ::fixy::bpf;
namespace btf = ::fixy::btf;

using Bytes = ::fixy::View<std::uint8_t const>;

// A map as libbpf reads it.
struct OracleMap {
    ::fixy::TextView name{};
    std::uint32_t type = 0;
    std::uint32_t entries = 0;
    std::uint32_t flags = 0;
    std::uint32_t key_bytes = 0;
    std::uint32_t value_bytes = 0;
    std::uint32_t key = 0;
    std::uint32_t value = 0;
};

// A program as libbpf reads it.
struct OracleProgram {
    ::fixy::TextView name{};
    ::fixy::TextView section{};
    std::uint32_t type = 0;
    std::uint32_t attach = 0;
    Bytes instructions{};
};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[libbpf-opened-objects]: libbpf is the oracle of the model of a BPF object, and it gives its object, its maps, its programs and its type records as raw pointers of C.  The region goes when libbpf leaves the tree")

namespace {

// An object that libbpf opened and did not load.  Its maps, its programs and
// its type records live as long as the object.
class OpenedObject {
public:
    explicit OpenedObject(Bytes bytes) noexcept : object_{::crucible::test::open_with_libbpf(bytes, nullptr)} {}
    ~OpenedObject() {
        if (is_open()) bpf_object__close(object_);
    }
    OpenedObject(OpenedObject const&) = delete("one owner closes the object of libbpf");
    OpenedObject& operator=(OpenedObject const&) = delete("one owner closes the object of libbpf");

    [[nodiscard]] bool is_open() const noexcept { return object_ != nullptr && libbpf_get_error(object_) == 0; }

    // Gives read the type records after the corrections of libbpf.  The object
    // holds the records, so they live for the length of the call.
    template <class Read>
    void read_types(Read read) const noexcept {
        __u32 size = 0;
        void const* const bytes = btf__raw_data(bpf_object__btf(object_), &size);
        read(::fixy::mint_foreign_view(static_cast<std::uint8_t const*>(bytes), ::fixy::ElementCount{size}));
    }

    // Calls visit(OracleMap) for each map, and visit(OracleProgram) for each
    // program, in the order of libbpf.
    template <class Visit>
    void for_each_map(Visit visit) const noexcept {
        bpf_map* map = nullptr;
        bpf_object__for_each_map(map, object_) {
            visit(OracleMap{.name = ::crucible::test::libbpf_name(bpf_map__name(map)),
                            .type = static_cast<std::uint32_t>(bpf_map__type(map)),
                            .entries = bpf_map__max_entries(map),
                            .flags = bpf_map__map_flags(map),
                            .key_bytes = bpf_map__key_size(map),
                            .value_bytes = bpf_map__value_size(map),
                            .key = bpf_map__btf_key_type_id(map),
                            .value = bpf_map__btf_value_type_id(map)});
        }
    }
    template <class Visit>
    void for_each_program(Visit visit) const noexcept {
        bpf_program* program = nullptr;
        bpf_object__for_each_program(program, object_) {
            std::size_t const size = bpf_program__insn_cnt(program) * sizeof(bpf_insn);
            visit(OracleProgram{
                .name = ::crucible::test::libbpf_name(bpf_program__name(program)),
                .section = ::crucible::test::libbpf_name(bpf_program__section_name(program)),
                .type = static_cast<std::uint32_t>(bpf_program__type(program)),
                .attach = static_cast<std::uint32_t>(bpf_program__expected_attach_type(program)),
                .instructions = ::fixy::mint_foreign_view(
                    static_cast<std::uint8_t const*>(static_cast<void const*>(bpf_program__insns(program))),
                    ::fixy::ElementCount{size})});
        }
    }

private:
    bpf_object* object_ = nullptr;
};

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// The counts of the parts that agree.
struct Compared {
    std::size_t objects = 0;
    std::size_t maps = 0;
    std::size_t programs = 0;
    std::size_t type_bytes = 0;
};

// The position of the first byte that differs, or the size of the shorter
// run when one run starts with the other.  Complexity: linear in the bytes.
[[nodiscard]] std::size_t first_difference(Bytes left, Bytes right) noexcept {
    std::size_t const shorter = ::fixy::min(left.size(), right.size());
    for (std::size_t position = 0; position < shorter; ++position) {
        std::uint8_t const left_byte = *left.get(position).expect("the position is below the size");
        std::uint8_t const right_byte = *right.get(position).expect("the position is below the size");
        if (left_byte != right_byte) return position;
    }
    return shorter;
}

// True when both runs hold the same bytes.
[[nodiscard]] bool is_same_run(Bytes left, Bytes right) noexcept {
    return left.size() == right.size() && first_difference(left, right) == left.size();
}

// True when bytes are the characters of text.
[[nodiscard]] bool is_text(Bytes bytes, ::fixy::TextView text) noexcept {
    if (bytes.size() != text.size()) return false;
    std::size_t position = 0;
    for (char const character : text) {
        if (*bytes.get(position++).expect("the sizes are equal") != ::fixy::bit_cast<std::uint8_t>(character)) {
            return false;
        }
    }
    return true;
}

// True when map is the map oracle, with the stated differences of the map of
// the constants.
[[nodiscard]] bool is_same_map(perf::ObjectMap const& map, OracleMap const& oracle) noexcept {
    bool const is_constants = !map.constants.is_empty();
    bool const has_same_name =
        is_constants ? ::fixy::ends_with(oracle.name, map.name.view()) : oracle.name == map.name.view();
    std::uint32_t const flags = std::to_underlying(is_constants ? map.flags | bpf::MapFlags::mappable : map.flags);
    return has_same_name && oracle.type == std::to_underlying(map.type)
        && bpf::EntryCount{oracle.entries} == map.entries && oracle.flags == flags
        && ::fixy::ByteCount{oracle.key_bytes} == map.key_bytes
        && ::fixy::ByteCount{oracle.value_bytes} == map.value_bytes && btf::TypeId{oracle.key} == map.key
        && btf::TypeId{oracle.value} == map.value;
}

// True when program is the program oracle, with the stated differences of the
// type and of the attach.
[[nodiscard]] bool is_same_program(perf::ObjectProgram const& program, OracleProgram const& oracle) noexcept {
    bool const has_attach = program.type == bpf::ProgramType::tracing || program.type == bpf::ProgramType::kprobe;
    bool const is_of_functions = program.attach == bpf::ExpectedAttach::function_entries
                              || program.attach == bpf::ExpectedAttach::function_exits;
    // libbpf gives the type 0 to a program of a section that it does not know.
    bool const is_unknown = is_of_functions && oracle.type == 0;
    return oracle.name == program.name.view() && is_text(program.section, oracle.section)
        && (is_unknown || oracle.type == std::to_underlying(program.type))
        && (is_unknown || !has_attach || oracle.attach == std::to_underlying(program.attach))
        && is_same_run(program.instructions, oracle.instructions);
}

// Compares the model of the object of name with what libbpf reads.
void compare_object(::fixy::TextView name, perf::ObjectBytes bytes, Compared& counts) noexcept {
    perf::ObjectModel const model = ::crucible::test::model_of(name, bytes);
    OpenedObject const oracle{bytes};
    CRUCIBLE_TEST_ASSERT(kTest, oracle.is_open());

    std::size_t maps = 0;
    oracle.for_each_map([&](OracleMap const& expected) noexcept {
        std::size_t found = 0;
        for (perf::ObjectMap const& map : model.maps)
            found += is_same_map(map, expected) ? 1U : 0U;
        if (found != 1) ::fixy::report(::fixy::Sink::Err, "  {}: the map {} differs\n", name, expected.name);
        CRUCIBLE_TEST_ASSERT(kTest, found == 1);
        ++maps;
    });
    CRUCIBLE_TEST_ASSERT(kTest, maps == model.maps.size());

    std::size_t programs = 0;
    oracle.for_each_program([&](OracleProgram const& expected) noexcept {
        std::size_t found = 0;
        for (perf::ObjectProgram const& program : model.programs)
            found += is_same_program(program, expected) ? 1U : 0U;
        if (found != 1) ::fixy::report(::fixy::Sink::Err, "  {}: the program {} differs\n", name, expected.name);
        CRUCIBLE_TEST_ASSERT(kTest, found == 1);
        ++programs;
    });
    CRUCIBLE_TEST_ASSERT(kTest, programs == model.programs.size());

    Bytes const types = model.types.bytes();
    oracle.read_types([name, types](Bytes const expected) noexcept {
        bool const is_same = is_same_run(types, expected);
        if (!is_same) {
            ::fixy::report(::fixy::Sink::Err, "  {}: the type records differ at the byte {} of {}\n", name,
                           first_difference(types, expected), types.size());
        }
        CRUCIBLE_TEST_ASSERT(kTest, is_same);
    });

    ++counts.objects;
    counts.maps += maps;
    counts.programs += programs;
    counts.type_bytes += types.size();
}

}  // namespace

int main() {
    // An open of libbpf writes its remarks to stderr with no callback.
    ::crucible::test::silence_libbpf();
    Compared counts{};
    auto const visit = [&counts](::fixy::TextView name, perf::ObjectBytes bytes) noexcept {
        compare_object(name, bytes, counts);
    };
    ::crucible::test::for_each_perf_object(visit);
    ::crucible::test::for_each_stub_object(visit);
    CRUCIBLE_TEST_ASSERT(kTest, counts.objects == ::crucible::test::kPerfObjects + ::crucible::test::kStubObjects);
    ::fixy::check::pass(kTest,
                        "test_bpf_model_against_libbpf: {} objects agree, with {} maps, {} programs and {} bytes of "
                        "type records\n",
                        counts.objects, counts.maps, counts.programs, counts.type_bytes);
    return 0;
}

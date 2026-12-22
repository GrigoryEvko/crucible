// The model of a BPF object (crucible/perf/detail/BpfModel.h): the uses of
// each embedded object, the known answers of two of them, and the reads of
// damaged objects.
//
// test_bpf_model_against_libbpf.cpp compares the maps, the programs and the
// type records of each object with the ones of libbpf.  libbpf does not give
// its relocations, so the test here looks at the uses.  Each use is a load of
// a 64-bit immediate inside its program, and its target lies inside the
// model.  The answers for sched_switch and sched_tp_btf come from their
// sources in include/crucible/perf/bpf/.  test_bpf_model_refusals.cpp has the
// refusal of each altered object.  The test makes no call of the kernel, so
// it needs no capability.

#include <crucible/perf/detail/BpfLoader.h>
#include <crucible/perf/detail/BpfModel.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/AbiRecords.h>

#include "bpf_embedded_objects.h"
#include "bpf_object_model.h"
#include "damaged_bytes.h"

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

using ::crucible::test::model_of;
using Bytes = ::fixy::View<std::uint8_t const>;

// The opcode of a load of a 64-bit immediate.
constexpr std::uint8_t kLoadImmediate64 = 0x18;

[[nodiscard]] auto allocation() noexcept { return ::foundation::effects::testing::test().alloc; }

// The counts of the uses, by their target.
struct UseCounts {
    std::size_t maps = 0;
    std::size_t bytes = 0;
    std::size_t variables = 0;
};

// Counts the uses of model by their target, after a check of each: its
// instruction is a load of a 64-bit immediate of its program, and its target
// lies inside the model.
[[nodiscard]] UseCounts count_uses(perf::ObjectModel const& model) noexcept {
    UseCounts counts{};
    for (perf::ObjectUse const& use : model.uses) {
        perf::ObjectProgram const& program =
            *model.programs.get(use.program.raw()).expect("the use names a program of the model");
        std::uint64_t const offset = std::uint64_t{use.instruction.raw()} * sizeof(bpf::Instruction);
        bpf::Instruction const load = ::foundation::os::read_record<bpf::Instruction>(program.instructions, offset)
                                          .expect("the use names an instruction of its program");
        CRUCIBLE_TEST_ASSERT(kTest, load.opcode == kLoadImmediate64);
        use.target.match(
            [&counts, &maps = model.maps](perf::WholeMap const& whole) noexcept {
                perf::ObjectMap const& map = *maps.get(whole.map.raw()).expect("the use names a map of the model");
                CRUCIBLE_TEST_ASSERT(kTest, map.constants.is_empty());
                ++counts.maps;
            },
            [&counts, &maps = model.maps](perf::MapByte const& byte) noexcept {
                perf::ObjectMap const& map = *maps.get(byte.map.raw()).expect("the use names a map of the model");
                CRUCIBLE_TEST_ASSERT(kTest, byte.offset < map.constants.size());
                CRUCIBLE_TEST_ASSERT(kTest, ::fixy::ByteCount{map.constants.size()} == map.value_bytes);
                ++counts.bytes;
            },
            [&counts, &types = model.types](perf::KernelVariable const& variable) noexcept {
                btf::Type const type = types.type(variable.variable).expect("the use names a type");
                CRUCIBLE_TEST_ASSERT(kTest, type.kind == btf::Kind::variable);
                CRUCIBLE_TEST_ASSERT(kTest, types.has_name(type.name, "steal_time"));
                ++counts.variables;
            });
    }
    return counts;
}

// Each embedded object has a model with a program, and only the object of
// steal_clock reads a variable of the kernel.
void test_uses_of_each_object() {
    UseCounts all{};
    auto const visit = [&all](::fixy::TextView name, perf::ForeignBytes bytes) noexcept {
        perf::ObjectModel const model = model_of(name, bytes);
        CRUCIBLE_TEST_ASSERT(kTest, model.programs.size() != 0);
        CRUCIBLE_TEST_ASSERT(kTest, model.license.view().size() != 0);
        UseCounts const counts = count_uses(model);
        CRUCIBLE_TEST_ASSERT(kTest, (counts.variables != 0) == (name == "steal_clock"));
        all.maps += counts.maps;
        all.bytes += counts.bytes;
        all.variables += counts.variables;
    };
    ::crucible::test::for_each_perf_object(visit);
    ::crucible::test::for_each_stub_object(visit);
    CRUCIBLE_TEST_ASSERT(kTest, all.maps != 0 && all.bytes != 0 && all.variables == 1);
    ::fixy::check::pass(kTest, "  test_uses_of_each_object: {} maps, {} constants, {} variables of the kernel\n",
                        all.maps, all.bytes, all.variables);
}

// The map of name in model.  A model with no such map ends the test.
[[nodiscard]] perf::ObjectMap map_named(perf::ObjectModel const& model, ::fixy::TextView name) noexcept {
    for (perf::ObjectMap const& map : model.maps) {
        if (map.name.view() == name) return map;
    }
    ::fixy::fatal("the model holds the map");
}

// The one program of model.  A model with another count of programs ends the
// test.
[[nodiscard]] perf::ObjectProgram single_program(perf::ObjectModel const& model) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, model.programs.size() == 1);
    return *model.programs.get(0).expect("the model holds its program");
}

// The objects of sched_switch and of sched_tp_btf each hold one program of the
// same event, through its tracepoint and through its raw tracepoint.
void test_known_answers() {
    perf::ObjectModel const model = model_of("sched_switch", perf::sched_switch_bpf_object());
    CRUCIBLE_TEST_ASSERT(kTest, model.license.view() == "Dual BSD/GPL");
    perf::ObjectMap const constants = map_named(model, ".rodata");
    CRUCIBLE_TEST_ASSERT(kTest,
                         constants.type == bpf::UntypedMapType::array && constants.entries == bpf::EntryCount{1});
    CRUCIBLE_TEST_ASSERT(kTest, constants.flags == bpf::MapFlags::read_only_program);
    CRUCIBLE_TEST_ASSERT(kTest, constants.key_bytes == ::fixy::ByteCount{4});
    btf::Type const section = model.types.type(constants.value).expect("the constants have their data section");
    CRUCIBLE_TEST_ASSERT(kTest, section.kind == btf::Kind::data_section);
    CRUCIBLE_TEST_ASSERT(kTest, section.size_or_type == constants.constants.size());

    perf::ObjectProgram const program = single_program(model);
    CRUCIBLE_TEST_ASSERT(kTest, program.type == bpf::ProgramType::tracepoint);
    CRUCIBLE_TEST_ASSERT(kTest, program.attach == bpf::ExpectedAttach::none);
    CRUCIBLE_TEST_ASSERT(kTest, program.event.view() == "sched/sched_switch");

    perf::ObjectProgram const raw = single_program(model_of("sched_tp_btf", perf::sched_tp_btf_bpf_object()));
    CRUCIBLE_TEST_ASSERT(kTest, raw.type == bpf::ProgramType::tracing);
    CRUCIBLE_TEST_ASSERT(kTest, raw.attach == bpf::ExpectedAttach::raw_tracepoint);
    CRUCIBLE_TEST_ASSERT(kTest, raw.event.view() == "sched_switch");
    ::fixy::check::pass(kTest, "  test_known_answers: PASSED\n");
}

// Each cut and each damaged word of the smallest object gives a model or a
// refusal with its place, and no read past the bytes.
void test_reads_damaged_objects() {
    std::size_t models = 0;
    std::size_t refused = 0;
    auto const read = [&models, &refused](Bytes bytes) noexcept {
        ::fixy::Result<perf::ObjectModel, perf::ModelError> result = perf::read_object_model(allocation(), bytes);
        if (result.is_ok()) {
            models += count_uses(std::move(result).expect("the model was read")).variables == 0 ? 1U : 0U;
            return;
        }
        perf::ModelName const place =
            perf::name_model_place(bytes, result.err().expect("a refused read holds its refusal"));
        refused += place.view().size() <= 64 ? 1U : 0U;
    };
    Bytes const whole = perf::view_bytes(perf::cog_nic_cog_probe_bpf_object());
    ::crucible::test::for_each_cut(allocation(), whole, read);
    ::crucible::test::for_each_damaged_word(allocation(), whole, read);
    CRUCIBLE_TEST_ASSERT(kTest, models != 0 && refused != 0);
    ::fixy::check::pass(kTest, "  test_reads_damaged_objects: {} models, {} refused\n", models, refused);
}

}  // namespace

int main() {
    test_uses_of_each_object();
    test_known_answers();
    test_reads_damaged_objects();
    ::fixy::check::pass(kTest, "test_bpf_model: all PASSED\n");
    return 0;
}

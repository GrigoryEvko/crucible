// The typed borrow of a map of bytes (fixy/os/BpfTypedMap.h): the borrow of a
// map whose type records describe the two C++ types, and the refusal of each
// part that differs.
//
// A closed map holds its type, its sizes and the ids of its types, so it shows
// each refusal with no capability.  The reads through a typed borrow make a
// map in the kernel with the type records of the test.  A process with no
// CAP_BPF in its effective set makes none, and the test then prints one skip
// line for that part.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/BpfTypedMap.h>
#include <fixy/os/Btf.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

#include "../perf_capabilities.h"
#include "btf_records_builder.h"

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;
namespace btf = fixy::btf;
using bpf::MapTypeRefusal;

using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;

// The value of the maps, and two values that differ from it: a member of
// another name, and a last member of another size.
struct Sample {
    std::uint64_t count = 0;
    std::uint32_t last = 0;
    std::uint32_t pad = 0;
};
struct Renamed {
    std::uint64_t total = 0;
    std::uint32_t last = 0;
    std::uint32_t pad = 0;
};
struct Longer {
    std::uint64_t count = 0;
    std::uint64_t last = 0;
    std::uint64_t pad = 0;
};

// The type records of the maps, and the ids of the key and of the value.
struct MapTypes {
    btf::TypeRecords records;
    btf::TypeId key{0};
    btf::TypeId value{0};
};

// The records of struct sample { u64 count; u32 last; u32 _pad; } and of u32
// as an alias of an unsigned integer.
[[nodiscard]] MapTypes map_types() noexcept {
    crucible::test::RecordsBuilder builder{};
    std::uint32_t const word = builder.type(builder.name("unsigned int"), btf::Kind::integer, 0, 4);
    builder.word(32);
    std::uint32_t const long_word = builder.type(builder.name("unsigned long"), btf::Kind::integer, 0, 8);
    builder.word(64);
    std::uint32_t const alias = builder.type(builder.name("u32"), btf::Kind::type_alias, 0, word);
    std::uint32_t const sample = builder.type(builder.name("sample"), btf::Kind::structure, 3, 16);
    builder.member(builder.name("count"), long_word, 0);
    builder.member(builder.name("last"), alias, 64);
    builder.member(builder.name("_pad"), alias, 96);
    crucible::test::BtfBlob const bytes = builder.bytes();
    return MapTypes{.records = btf::TypeRecords::read(eff::testing::test().alloc, bytes.view())
                                   .expect("the built records follow the format"),
                    .key = btf::TypeId{alias},
                    .value = btf::TypeId{sample}};
}

// The shape of a map of type with a key of 4 bytes and a value of value_bytes
// bytes, whose types are the ones of types, read through records.
[[nodiscard]] bpf::UntypedMapShape shape_of(bpf::UntypedMapType type, std::size_t value_bytes, bpf::TypeInfoRef records,
                                            MapTypes const& types) noexcept {
    return bpf::UntypedMapShape{
        .type = type,
        .entries = bpf::EntryCount{2},
        .name = "door_typed",
        .types = ::fixy::some(bpf::MapTypeIds{.records = records, .key = types.key, .value = types.value}),
        .key_bytes = ::fixy::ByteCount{4},
        .value_bytes = ::fixy::ByteCount{value_bytes}};
}

// True when the borrow of map as a map of Key and Value gives refusal.
template <class Key, class Value>
[[nodiscard]] bool is_refused_with(bpf::UntypedMap const& map, btf::TypeRecords const& records,
                                   MapTypeRefusal refusal) noexcept {
    return bpf::mint_typed_bpf_map_ref<Key, Value>(map, records)
        .match([](auto) noexcept { return false; },
               [refusal](MapTypeRefusal found) noexcept { return found == refusal; });
}

// Each part of a map that differs gives its refusal, and a map whose parts all
// agree gives closed_map last.
void test_refuses_each_difference() {
    MapTypes const types = map_types();
    bpf::TypeInfoHandle const no_records{};
    auto const closed = [&](bpf::UntypedMapType type, std::size_t value_bytes) noexcept {
        return bpf::UntypedMap{shape_of(type, value_bytes, no_records.ref(), types)};
    };
    bpf::UntypedMap const array = closed(bpf::UntypedMapType::array, sizeof(Sample));
    CRUCIBLE_TEST_ASSERT(kTest,
                         (is_refused_with<std::uint32_t, Sample>(array, types.records, MapTypeRefusal::closed_map)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         (is_refused_with<std::int32_t, Sample>(array, types.records, MapTypeRefusal::key_differs)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         (is_refused_with<std::uint64_t, Sample>(array, types.records, MapTypeRefusal::key_differs)));
    CRUCIBLE_TEST_ASSERT(
        kTest, (is_refused_with<std::uint32_t, Renamed>(array, types.records, MapTypeRefusal::value_differs)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         (is_refused_with<std::uint32_t, Longer>(array, types.records, MapTypeRefusal::value_differs)));
    // The types agree, and the make stated another size.
    bpf::UntypedMap const wide = closed(bpf::UntypedMapType::array, 2 * sizeof(Sample));
    CRUCIBLE_TEST_ASSERT(kTest,
                         (is_refused_with<std::uint32_t, Sample>(wide, types.records, MapTypeRefusal::value_differs)));
    constexpr ::fixy::FixedArray<bpf::UntypedMapType, 2> kPerCpuTypes{bpf::UntypedMapType::percpu_array,
                                                                      bpf::UntypedMapType::percpu_hash};
    for (bpf::UntypedMapType const type : kPerCpuTypes) {
        bpf::UntypedMap const counters = closed(type, sizeof(Sample));
        CRUCIBLE_TEST_ASSERT(
            kTest, (is_refused_with<std::uint32_t, Sample>(counters, types.records, MapTypeRefusal::per_cpu_map)));
    }
    bpf::UntypedMap const untyped{bpf::UntypedMapShape{.type = bpf::UntypedMapType::stack_trace,
                                                       .entries = bpf::EntryCount{2},
                                                       .key_bytes = ::fixy::ByteCount{4},
                                                       .value_bytes = ::fixy::ByteCount{sizeof(Sample)}}};
    CRUCIBLE_TEST_ASSERT(kTest,
                         (is_refused_with<std::uint32_t, Sample>(untyped, types.records, MapTypeRefusal::no_types)));
    ::fixy::check::pass(kTest, "  test_refuses_each_difference: PASSED\n");
}

// A map of the kernel gives its typed borrow, and an update and a lookup move
// the whole value through it.
void test_reads_through_a_typed_borrow() {
    IoBlockCtx const ctx{eff::testing::test()};
    MapTypes const types = map_types();
    ::fixy::FixedText<4096> log{};
    bpf::TypeInfoHandle const records =
        bpf::mint_bpf_type_info(ctx, types.records.bytes(), log).expect("the load of the type records").consume();
    bpf::UntypedMap const map =
        bpf::mint_untyped_bpf_map(ctx, shape_of(bpf::UntypedMapType::array, sizeof(Sample), records.ref(), types))
            .expect("the make of the map")
            .consume();
    auto const typed = bpf::mint_typed_bpf_map_ref<std::uint32_t, Sample>(map, types.records).expect("the types agree");
    Sample const written{.count = 0x0123456789ABCDEFULL, .last = 7, .pad = 0};
    CRUCIBLE_TEST_ASSERT(kTest, bpf::update_bpf_map(ctx, typed, std::uint32_t{1}, written).is_ok());
    Sample const found = bpf::lookup_bpf_map(ctx, typed, std::uint32_t{1})
                             .expect("the lookup of the map")
                             .expect("the map holds the key");
    CRUCIBLE_TEST_ASSERT(kTest, found.count == written.count && found.last == written.last);
    ::fixy::check::pass(kTest, "  test_reads_through_a_typed_borrow: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_os_bpf_typed_map:\n");
    test_refuses_each_difference();
    if ((crucible::test::effective_capabilities() & crucible::test::perf_capabilities_detail::kBpf) == 0) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the maps of the kernel: the process lacks CAP_BPF\n");
        return crucible::test::kSkippedExit;
    }
    test_reads_through_a_typed_borrow();
    ::fixy::check::pass(kTest, "test_os_bpf_typed_map: all PASSED\n");
    return 0;
}

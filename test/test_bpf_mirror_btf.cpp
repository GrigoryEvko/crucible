// The BTF of each embedded stub object agrees with the userspace mirror of
// each record that the object shares with userspace.
//
// A program of the dataplane writes a record of bpf/net_common.h or of its own
// source into a map, and userspace reads the same bytes through a mirror of
// cntp/dataplane/NetTimeline.h or cntp/dataplane/TcEbpf.h.  The BPF compiler
// writes the layout of each record that a map or a program names into the
// section .BTF of the object (cmake/CrucibleBpf.cmake compiles with -g).  The
// test reads that section of each of the 27 stub objects with the BTF reader
// of fixy/os/Btf.h, finds each struct that has a mirror, and compares it with
// the mirror through find_layout_difference of fixy/os/BtfLayout.h: the size
// of the struct, the count of its members, and the name, the byte offset and
// the byte size of each member.  Each mirror must be in at least one object,
// so a rename of a C struct fails the test and does not skip it.
//
// The 7 perf programs of include/crucible/perf/bpf/ share their records with
// the facades of crucible/perf.  Each object of a ring must hold the header,
// the event and the ring of its facade: the event and the header compare
// member by member, and the ring compares with the RingLayout that the facade
// maps.  The object of sense_hub must hold the map counters with the count of
// the counters of crucible/perf/SenseHub.h and words of 8 bytes, and its enum
// must give each counter the name and the number that the facade gives it.
//
// The C structs name their padding _pad, and the mirrors name it pad or _pad,
// so the compare of a member name drops one leading underscore on each side.
// The test loads no program, so it needs no capability.

#include <crucible/cntp/dataplane/NetTimeline.h>
#include <crucible/cntp/dataplane/TcEbpf.h>
#include <crucible/perf/LockContention.h>
#include <crucible/perf/PmuSample.h>
#include <crucible/perf/SchedSwitch.h>
#include <crucible/perf/SenseHub.h>
#include <crucible/perf/StealClock.h>
#include <crucible/perf/SyscallLatency.h>
#include <crucible/perf/detail/BpfHub.h>
#include <crucible/perf/detail/BpfObjects.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfLayout.h>
#include <foundation/core/EnumFacts.h>
#include <foundation/effects/Effect.h>

#include "bpf_embedded_objects.h"
#include "bpf_object_reader.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace dataplane = crucible::cntp::dataplane;
namespace facade = crucible::perf;
namespace perf = crucible::perf::detail;

namespace {

namespace btf = ::fixy::btf;

// The allocation capability of the reads of the type records.
[[nodiscard]] auto allocation() noexcept { return ::foundation::effects::testing::test().alloc; }

// The type records of the section .BTF of an embedded object.  Each embedded
// object holds such records, so an object without them ends the test.
[[nodiscard]] btf::TypeRecords btf_types_of(perf::ObjectBytes bytes) noexcept {
    ::crucible::test::ObjectBytes const section =
        ::crucible::test::section_named(::crucible::test::object_image(bytes), ".BTF")
            .expect("each embedded object holds a section .BTF");
    return btf::TypeRecords::read(allocation(), section).expect("the section .BTF of each object follows the format");
}

// The type of id.  Each id that the records name names a type of the
// records, so an id with no type ends the test.
[[nodiscard]] btf::Type type_of(btf::TypeRecords const& types, std::uint32_t id) noexcept {
    return types.type(btf::TypeId{id}).expect("each id of the records names a type");
}

// The size of the type of id, or zero for a type of no size.
[[nodiscard]] std::uint64_t size_of_type(btf::TypeRecords const& types, std::uint32_t id) noexcept {
    return types.size_of(btf::TypeId{id}).value_or(0);
}

// True when the struct has the layout of Mirror (find_layout_difference).
// Reports the first difference.
template <class Mirror>
[[nodiscard]] bool has_layout_of(btf::TypeRecords const& types, btf::Type found, ::fixy::TextView name) noexcept {
    return btf::find_layout_difference<Mirror>(types, found.id)
        .match(
            [name](btf::LayoutDifference difference) noexcept {
                ::fixy::report(::fixy::Sink::Err, "  {}: the layout differs at the part {} of the member {}\n", name,
                               std::to_underlying(difference.part), difference.member);
                return false;
            },
            [] noexcept { return true; });
}

// The count of the objects that hold the struct of each mirror.
struct MirrorCounts {
    std::size_t flow_key = 0;
    std::size_t flow_class = 0;
    std::size_t event = 0;
    std::size_t timeline_header = 0;
    std::size_t timeline = 0;
};

// The first struct of name in the object, or no value.  Complexity: linear in
// the types of the object.
[[nodiscard]] ::fixy::Option<btf::Type> find_struct(btf::TypeRecords const& types, ::fixy::TextView name) noexcept {
    CRUCIBLE_LET_ELSE(id, types.find(btf::Kind::structure, name), ::fixy::none);
    return types.type(id);
}

// The count of the objects that hold the struct of Mirror, after a compare of
// the struct of one object when the object holds it.  Complexity: linear in
// the types of the object.
template <class Mirror>
[[nodiscard]] std::size_t count_after_compare(btf::TypeRecords const& types, ::fixy::TextView struct_name,
                                              std::size_t objects) noexcept {
    return find_struct(types, struct_name)
        .match(
            [&types, struct_name, objects](btf::Type found) noexcept {
                CRUCIBLE_TEST_ASSERT(kTest, has_layout_of<Mirror>(types, found, struct_name));
                return objects + 1;
            },
            [objects] noexcept { return objects; });
}

// Compares each mirror in the BTF of the object of name.
void compare_object(::fixy::TextView name, perf::ObjectBytes bytes, MirrorCounts& counts) noexcept {
    btf::TypeRecords const types = btf_types_of(bytes);
    counts.flow_key = count_after_compare<dataplane::NetFlowKey>(types, "crucible_net_flow_key", counts.flow_key);
    counts.flow_class =
        count_after_compare<dataplane::TcFlowClassRecord>(types, "crucible_tc_flow_class", counts.flow_class);
    counts.event = count_after_compare<dataplane::NetEvent>(types, "crucible_net_event", counts.event);
    counts.timeline_header =
        count_after_compare<dataplane::NetTimelineHeader>(types, "timeline_header", counts.timeline_header);
    counts.timeline = count_after_compare<dataplane::NetTimeline>(types, "crucible_net_timeline", counts.timeline);
    ::fixy::check::pass(kTest, "  {}: {} types\n", name, types.count());
}

void test_each_stub_object_agrees_with_its_mirrors() {
    MirrorCounts counts{};
    ::crucible::test::for_each_stub_object(
        [&counts](::fixy::TextView name, perf::ObjectBytes bytes) noexcept { compare_object(name, bytes, counts); });
    CRUCIBLE_TEST_ASSERT(kTest, counts.flow_key >= 1);
    CRUCIBLE_TEST_ASSERT(kTest, counts.flow_class >= 1);
    CRUCIBLE_TEST_ASSERT(kTest, counts.event >= 1);
    CRUCIBLE_TEST_ASSERT(kTest, counts.timeline_header >= 1);
    CRUCIBLE_TEST_ASSERT(kTest, counts.timeline >= 1);
    ::fixy::check::pass(kTest, "  test_each_stub_object_agrees_with_its_mirrors: {} {} {} {} {} objects\n",
                        counts.flow_key, counts.flow_class, counts.event, counts.timeline_header, counts.timeline);
}

// The name of the C struct of each mirror of a perf facade, in
// include/crucible/perf/bpf/common.h.
template <class Mirror>
inline constexpr ::fixy::TextView kStructName{};
template <>
inline constexpr ::fixy::TextView kStructName<facade::TimelineHeader>{"timeline_header"};
template <>
inline constexpr ::fixy::TextView kStructName<facade::PmuSampleHeader>{"timeline_header"};
template <>
inline constexpr ::fixy::TextView kStructName<facade::TimelineSchedEvent>{"timeline_sched_event"};
template <>
inline constexpr ::fixy::TextView kStructName<facade::TimelineSyscallEvent>{"timeline_syscall_event"};
template <>
inline constexpr ::fixy::TextView kStructName<facade::TimelineLockEvent>{"timeline_lock_event"};
template <>
inline constexpr ::fixy::TextView kStructName<facade::PmuSampleEvent>{"pmu_sample_event"};
// The context of the program of the steal clock, in steal_clock.bpf.c.
template <>
inline constexpr ::fixy::TextView kStructName<facade::StealClockArgs>{"steal_clock_args"};
// The context of the program of the global ids, in caller_ids.bpf.c.
template <>
inline constexpr ::fixy::TextView kStructName<perf::CallerIdsArgs>{"caller_ids_args"};

// The name of the C struct of the ring of each event.
template <class Event>
inline constexpr ::fixy::TextView kRingName{};
template <>
inline constexpr ::fixy::TextView kRingName<facade::TimelineSchedEvent>{"sched_timeline"};
template <>
inline constexpr ::fixy::TextView kRingName<facade::TimelineSyscallEvent>{"syscall_timeline"};
template <>
inline constexpr ::fixy::TextView kRingName<facade::TimelineLockEvent>{"lock_timeline"};
template <>
inline constexpr ::fixy::TextView kRingName<facade::PmuSampleEvent>{"pmu_sample_timeline"};

// True when the object holds the struct of Mirror with the layout of Mirror.
// Reports a missing struct.
template <class Mirror>
[[nodiscard]] bool holds_struct_of(btf::TypeRecords const& types) noexcept {
    return find_struct(types, kStructName<Mirror>)
        .match([&types](btf::Type found) noexcept { return has_layout_of<Mirror>(types, found, kStructName<Mirror>); },
               [] noexcept {
                   ::fixy::report(::fixy::Sink::Err, "  the object holds no struct {}\n", kStructName<Mirror>);
                   return false;
               });
}

// True when the struct of a ring has the layout of detail::RingLayout of
// crucible/perf/detail/BpfHub.h, which the facade maps: the header hdr at
// byte 0, then the array events of Capacity events, and no other member.
// Reports the first difference.
template <class Header, class Event, std::uint32_t Capacity>
[[nodiscard]] bool has_ring_layout(btf::TypeRecords const& types, btf::Type found) noexcept {
    using Ring = perf::RingLayout<Header, Event, Capacity>;
    if (found.record_count != 2 || found.size_or_type != Ring::bytes.raw()) {
        ::fixy::report(::fixy::Sink::Err, "  {}: the struct has {} members of {} bytes, and the ring 2 of {} bytes\n",
                       kRingName<Event>, found.record_count, found.size_or_type, Ring::bytes.raw());
        return false;
    }
    btf::Member const header = types.member(found, 0).expect("the ring holds two members");
    btf::Member const events = types.member(found, 1).expect("the ring holds two members");
    btf::Type const array = type_of(types, events.type);
    btf::ArrayRecord const shape = types.array(array).value_or(btf::ArrayRecord{});
    bool const is_header_same = types.has_name(header.name, "hdr") && btf::bit_offset_of(found, header) == 0
                             && size_of_type(types, header.type) == sizeof(Header);
    bool const is_events_same = types.has_name(events.name, "events")
                             && btf::bit_offset_of(found, events) == sizeof(Header) * 8
                             && array.kind == btf::Kind::array && shape.count == Capacity
                             && size_of_type(types, shape.element) == sizeof(Event);
    if (!is_header_same || !is_events_same) {
        ::fixy::report(::fixy::Sink::Err, "  {}: the struct is not a header of {} bytes and {} events of {} bytes\n",
                       kRingName<Event>, sizeof(Header), Capacity, sizeof(Event));
        return false;
    }
    return true;
}

// Compares the header, the event and the ring of the facade of one perf
// program with the BTF of its object.  Complexity: linear in the types of the
// object.
template <class Header, class Event, std::uint32_t Capacity>
void compare_ring_object(::fixy::TextView name, perf::ObjectBytes bytes) noexcept {
    btf::TypeRecords const types = btf_types_of(bytes);
    CRUCIBLE_TEST_ASSERT(kTest, holds_struct_of<Header>(types));
    CRUCIBLE_TEST_ASSERT(kTest, holds_struct_of<Event>(types));
    bool const is_ring_same =
        find_struct(types, kRingName<Event>)
            .match(
                [&types](btf::Type found) noexcept { return has_ring_layout<Header, Event, Capacity>(types, found); },
                [] noexcept {
                    ::fixy::report(::fixy::Sink::Err, "  the object holds no struct {}\n", kRingName<Event>);
                    return false;
                });
    CRUCIBLE_TEST_ASSERT(kTest, is_ring_same);
    ::fixy::check::pass(kTest, "  {}: {} types\n", name, types.count());
}

// The id of the type that the member of name of the definition of the map
// counters points to, or no value.  The macros __uint and __type of
// bpf_helpers.h write each member of the definition of a map as a pointer:
// __uint(max_entries, N) as a pointer to an array of N, and __type(value, T)
// as a pointer to T.  Complexity: linear in the types of the object.
[[nodiscard]] ::fixy::Option<std::uint32_t> counters_member_target(btf::TypeRecords const& types,
                                                                   ::fixy::TextView member_name) noexcept {
    for (std::uint32_t id = 1; id <= types.count(); ++id) {
        btf::Type const variable = type_of(types, id);
        if (variable.kind != btf::Kind::variable || !types.has_name(variable.name, "counters")) {
            continue;
        }
        btf::Type const definition = type_of(types, variable.size_or_type);
        for (std::uint32_t index = 0; definition.kind == btf::Kind::structure && index < definition.record_count;
             ++index) {
            btf::Member const member = types.member(definition, index).expect("a struct holds its members");
            btf::Type const pointer = type_of(types, member.type);
            if (types.has_name(member.name, member_name) && pointer.kind == btf::Kind::pointer) {
                return ::fixy::some(pointer.size_or_type);
            }
        }
    }
    return ::fixy::none;
}

// The names of the facade for the slots and for their count, which is the last entry.  A
// reserved slot has an empty name.
using CounterNames = ::fixy::FixedArray<::fixy::TextView, std::size_t{facade::NUM_COUNTERS} + 1>;
[[nodiscard]] consteval CounterNames read_counter_names() {
    CounterNames names{};
    for (auto const slot : names.indices())
        names.set(slot, ::foundation::core::enumerator_text_of<facade::Idx>(slot.raw()).value_or(::fixy::TextView{}));
    return names;
}
constexpr CounterNames kCounterNames = read_counter_names();

// The enum sense_idx of the programs and the enum Idx of the facade give each counter the
// same number.  Only the programs name their reserved slots.  Returns the count of the
// names.  Complexity: linear in the counters.
[[nodiscard]] std::size_t compare_counter_names(btf::TypeRecords const& types) noexcept {
    btf::Type const counters = types.find(btf::Kind::enumeration, "sense_idx")
                                   .and_then([&types](btf::TypeId id) noexcept { return types.type(id); })
                                   .expect("the object of sense_hub holds the enum of its counters");
    std::size_t of_the_programs = 0;
    for (std::uint32_t index = 0; index < counters.record_count; ++index) {
        btf::EnumValue const value = types.enum_value(counters, index).expect("an enum holds its values");
        if (types.has_name_prefix(value.name, "_RESERVED_")) continue;
        std::size_t const slot = ::fixy::narrow<std::uint32_t>(value.value).expect("a slot is not negative");
        ::fixy::TextView const name = *kCounterNames.get(slot).expect("the facade has the slot");
        bool const is_same = types.has_name(value.name, name);
        if (!is_same) ::fixy::report(::fixy::Sink::Err, "  counters: slot {} is \"{}\" in the facade\n", slot, name);
        CRUCIBLE_TEST_ASSERT(kTest, is_same);
        ++of_the_programs;
    }
    std::size_t of_the_facade = 0;
    for (::fixy::TextView const name : kCounterNames)
        of_the_facade += name.size() != 0 ? 1U : 0U;
    CRUCIBLE_TEST_ASSERT(kTest, of_the_programs == of_the_facade);
    return of_the_programs;
}

// The map counters of the object of sense_hub holds NUM_COUNTERS words of 8
// bytes, as the Snapshot of crucible/perf/SenseHub.h reads them.
void compare_sense_hub_object() noexcept {
    btf::TypeRecords const types = btf_types_of(perf::sense_hub_bpf_object());
    std::uint64_t const entries =
        counters_member_target(types, "max_entries")
            .map([&types](std::uint32_t target) noexcept {
                btf::Type const array = type_of(types, target);
                return types.array(array)
                    .map([](btf::ArrayRecord shape) noexcept { return std::uint64_t{shape.count}; })
                    .value_or(0);
            })
            .expect("the map counters of sense_hub states its max_entries");
    std::uint64_t const word_bytes =
        counters_member_target(types, "value")
            .map([&types](std::uint32_t target) noexcept { return size_of_type(types, target); })
            .expect("the map counters of sense_hub states its value");
    if (entries != std::uint64_t{facade::NUM_COUNTERS} || word_bytes != sizeof(std::uint64_t)) {
        ::fixy::report(::fixy::Sink::Err, "  counters: the map has {} entries of {} bytes, and the facade {} of {}\n",
                       entries, word_bytes, std::uint64_t{facade::NUM_COUNTERS}, sizeof(std::uint64_t));
    }
    CRUCIBLE_TEST_ASSERT(kTest, entries == std::uint64_t{facade::NUM_COUNTERS} && word_bytes == sizeof(std::uint64_t));
    std::size_t const names = compare_counter_names(types);
    ::fixy::check::pass(kTest, "  sense_hub: {} types, {} counters with {} names\n", types.count(), entries, names);
}

void test_each_perf_object_agrees_with_its_facade() {
    compare_sense_hub_object();
    compare_ring_object<facade::TimelineHeader, facade::TimelineSchedEvent, facade::TIMELINE_CAPACITY>(
        "sched_switch", perf::sched_switch_bpf_object());
    compare_ring_object<facade::TimelineHeader, facade::TimelineSchedEvent, facade::TIMELINE_CAPACITY>(
        "sched_tp_btf", perf::sched_tp_btf_bpf_object());
    compare_ring_object<facade::TimelineHeader, facade::TimelineSyscallEvent, facade::TIMELINE_CAPACITY>(
        "syscall_latency", perf::syscall_latency_bpf_object());
    compare_ring_object<facade::TimelineHeader, facade::TimelineSyscallEvent, facade::TIMELINE_CAPACITY>(
        "syscall_tp_btf", perf::syscall_tp_btf_bpf_object());
    compare_ring_object<facade::TimelineHeader, facade::TimelineLockEvent, facade::TIMELINE_CAPACITY>(
        "lock_contention", perf::lock_contention_bpf_object());
    compare_ring_object<facade::PmuSampleHeader, facade::PmuSampleEvent, facade::PMU_SAMPLE_CAPACITY>(
        "pmu_sample", perf::pmu_sample_bpf_object());
    // The steal clock has no ring.  Its program takes its context, whose
    // layout the facade fills and reads.
    CRUCIBLE_TEST_ASSERT(kTest, holds_struct_of<facade::StealClockArgs>(btf_types_of(perf::steal_clock_bpf_object())));
    // The program of the global ids gives its word through its context too.
    CRUCIBLE_TEST_ASSERT(kTest, holds_struct_of<perf::CallerIdsArgs>(btf_types_of(perf::caller_ids_bpf_object())));
    ::fixy::check::pass(kTest, "  test_each_perf_object_agrees_with_its_facade: 9 objects\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_bpf_mirror_btf:\n");
    test_each_stub_object_agrees_with_its_mirrors();
    test_each_perf_object_agrees_with_its_facade();
    ::fixy::check::pass(kTest, "test_bpf_mirror_btf: all PASSED\n");
    return 0;
}

#pragma once

// A fixed set of type records for the CO-RE relocations of the perf objects,
// and the known answer for each field that the objects read.
//
// The records stand in place of the records of a kernel.  They hold each
// struct that the objects read, with only the fields that they read.  Each
// field has another offset than in Linux 7.2, two structs hold their fields in
// an embedded struct, an array is longer, and three unsigned fields have
// another size.
//
// libbpf 1.6.3 and the resolver of fixy/os/BtfCore.h both gave these answers:
//   test_bpf_core_against_libbpf.cpp   compares the two on these records
//   test_bpf_core_known_answers.cpp    compares the resolver with the answers

#include <fixy/Core.h>
#include <fixy/os/Btf.h>

#include "fixy/btf_records_builder.h"

#include <cstdint>

namespace crucible::test {

// The bytes of the fixed type records.
[[nodiscard]] inline BtfBlob known_record_bytes() noexcept {
    using Kind = ::fixy::btf::Kind;
    RecordsBuilder records{};
    auto const integer = [&records](::fixy::TextView name, std::uint32_t size, bool is_signed) noexcept {
        std::uint32_t const type = records.type(records.name(name), Kind::integer, 0, size);
        records.word((is_signed ? 1U << 24U : 0U) | (size * 8));
        return type;
    };
    auto const structure = [&records](::fixy::TextView name, std::uint16_t members) noexcept {
        return records.type(records.name(name), Kind::structure, members, 256);
    };
    auto const embedded = [&records](std::uint16_t members) noexcept {
        return records.type(0, Kind::structure, members, 64);
    };
    auto const field = [&records](::fixy::TextView name, std::uint32_t type, std::uint32_t offset) noexcept {
        records.member(records.name(name), type, offset * 8);
    };
    std::uint32_t const signed32 = integer("int", 4, true);
    std::uint32_t const signed64 = integer("long int", 8, true);
    std::uint32_t const unsigned32 = integer("unsigned int", 4, false);
    std::uint32_t const unsigned64 = integer("long unsigned int", 8, false);
    std::uint32_t const arguments = records.type(0, Kind::array, 0, 0);
    records.word(unsigned64);
    records.word(unsigned32);
    records.word(8);

    structure("trace_event_raw_sys_enter", 2);
    field("id", signed64, 24);
    field("args", arguments, 40);
    structure("trace_event_raw_sys_exit", 1);
    field("ret", signed64, 32);
    std::uint32_t const registers = structure("pt_regs", 4);
    field("di", unsigned64, 40);
    field("si", unsigned64, 56);
    field("ip", unsigned64, 72);
    field("ax", unsigned64, 88);
    structure("bpf_perf_event_data", 1);
    field("regs", registers, 16);
    std::uint32_t const switched = embedded(2);
    field("next_pid", signed32, 0);
    field("prev_pid", signed32, 8);
    structure("trace_event_raw_sched_switch", 2);
    records.member(0, switched, 20 * 8);
    field("prev_state", signed64, 64);
    std::uint32_t const identity = embedded(2);
    field("tgid", signed32, 4);
    field("pid", signed32, 12);
    structure("task_struct", 1);
    records.member(0, identity, 100 * 8);
    structure("trace_event_raw_rss_stat", 2);
    field("member", signed32, 20);
    field("size", signed64, 32);
    std::uint32_t const address = records.type(0, Kind::pointer, 0, 0);
    std::uint32_t const network = embedded(1);
    field("net", address, 16);
    std::uint32_t const network_name = records.type(records.name("possible_net_t"), Kind::type_alias, 0, network);
    std::uint32_t const common = structure("sock_common", 1);
    field("skc_net", network_name, 80);
    structure("sock", 1);
    field("__sk_common", common, 24);
    structure("trace_event_raw_inet_sock_set_state", 5);
    field("skaddr", address, 16);
    field("sport", unsigned32, 28);
    field("protocol", unsigned32, 36);
    field("newstate", signed32, 40);
    field("oldstate", signed32, 44);
    structure("request", 2);
    field("cmd_flags", unsigned32, 28);
    field("__data_len", unsigned64, 48);
    structure("trace_event_raw_tcp_probe", 2);
    field("srtt", unsigned32, 60);
    field("snd_cwnd", unsigned32, 76);
    structure("kvm_steal_time", 2);
    field("steal", unsigned64, 8);
    field("version", unsigned32, 20);
    return records.bytes();
}

// The answer for one field and one instruction of an object: the opcode of
// the relocated instruction, and its offset or its immediate.
struct KnownAnswer {
    ::fixy::TextView field{};
    std::uint8_t opcode = 0;
    std::uint8_t relocated_opcode = 0;
    std::uint16_t relocated_offset = 0;
};

// The opcodes of the loads through memory by their size, and of a load of a
// 64-bit immediate.
inline constexpr std::uint8_t kLoad16 = 0x69;
inline constexpr std::uint8_t kLoad32 = 0x61;
inline constexpr std::uint8_t kLoad64 = 0x79;
inline constexpr std::uint8_t kImmediate64 = 0x18;

// One row for each field and each opcode that the objects hold.  The three rows
// with two opcodes are the unsigned fields of another size.
inline constexpr ::fixy::FixedArray<KnownAnswer, 32> kKnownAnswers{
    KnownAnswer{"trace_event_raw_sys_enter.id", kLoad32, kLoad32, 24},
    KnownAnswer{"trace_event_raw_sys_enter.args[0]", kLoad32, kLoad32, 40},
    KnownAnswer{"trace_event_raw_sys_enter.args[0]", kLoad64, kLoad64, 40},
    KnownAnswer{"trace_event_raw_sys_enter.args[1]", kLoad64, kLoad64, 48},
    KnownAnswer{"trace_event_raw_sys_exit.ret", kLoad64, kLoad64, 32},
    KnownAnswer{"pt_regs.di", kLoad64, kLoad64, 40},
    KnownAnswer{"pt_regs.di", kImmediate64, kImmediate64, 40},
    KnownAnswer{"pt_regs.si", kLoad64, kLoad64, 56},
    KnownAnswer{"pt_regs.si", kImmediate64, kImmediate64, 56},
    KnownAnswer{"pt_regs.ax", kLoad64, kLoad64, 88},
    KnownAnswer{"bpf_perf_event_data.regs.ip", kLoad64, kLoad64, 88},
    KnownAnswer{"trace_event_raw_sched_switch.prev_pid", kLoad32, kLoad32, 28},
    KnownAnswer{"trace_event_raw_sched_switch.next_pid", kLoad32, kLoad32, 20},
    KnownAnswer{"trace_event_raw_sched_switch.prev_state", kLoad64, kLoad64, 64},
    KnownAnswer{"task_struct.pid", kImmediate64, kImmediate64, 112},
    KnownAnswer{"task_struct.tgid", kImmediate64, kImmediate64, 104},
    KnownAnswer{"task_struct.pid", kLoad32, kLoad32, 112},
    KnownAnswer{"task_struct.tgid", kLoad32, kLoad32, 104},
    KnownAnswer{"trace_event_raw_rss_stat.member", kImmediate64, kImmediate64, 20},
    KnownAnswer{"trace_event_raw_rss_stat.size", kImmediate64, kImmediate64, 32},
    KnownAnswer{"sock.__sk_common.skc_net.net", kImmediate64, kImmediate64, 120},
    KnownAnswer{"trace_event_raw_inet_sock_set_state.skaddr", kLoad64, kLoad64, 16},
    KnownAnswer{"trace_event_raw_inet_sock_set_state.sport", kLoad16, kLoad32, 28},
    KnownAnswer{"trace_event_raw_inet_sock_set_state.protocol", kLoad16, kLoad32, 36},
    KnownAnswer{"trace_event_raw_inet_sock_set_state.oldstate", kLoad32, kLoad32, 44},
    KnownAnswer{"trace_event_raw_inet_sock_set_state.newstate", kLoad32, kLoad32, 40},
    KnownAnswer{"request.cmd_flags", kLoad32, kLoad32, 28},
    KnownAnswer{"request.__data_len", kLoad32, kLoad64, 48},
    KnownAnswer{"trace_event_raw_tcp_probe.srtt", kLoad32, kLoad32, 60},
    KnownAnswer{"trace_event_raw_tcp_probe.snd_cwnd", kLoad32, kLoad32, 76},
    KnownAnswer{"kvm_steal_time.version", kImmediate64, kImmediate64, 20},
    KnownAnswer{"kvm_steal_time.steal", kImmediate64, kImmediate64, 8}};

}  // namespace crucible::test

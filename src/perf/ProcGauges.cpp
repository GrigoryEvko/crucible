#include <crucible/perf/ProcGauges.h>
#include <crucible/perf/ProcText.h>
#include <crucible/perf/SenseHubV2.h>

#include <foundation/os/Directory.h>
#include <foundation/os/File.h>

#include <utility>

namespace crucible::perf {

namespace {

using ::foundation::os::AbsoluteCText;

constexpr AbsoluteCText kSlabinfoPath{"/proc/slabinfo"};
constexpr AbsoluteCText kInterruptsPath{"/proc/interrupts"};
constexpr AbsoluteCText kSoftnetStatPath{"/proc/net/softnet_stat"};
constexpr AbsoluteCText kSnmpPath{"/proc/net/snmp"};
constexpr AbsoluteCText kProcNetTcpPath{"/proc/net/tcp"};
constexpr AbsoluteCText kSysBlockPath{"/sys/block"};

// The most entries of /sys/block that the init lists: an entry for each block
// device of the host.
constexpr ::foundation::os::EntryBound kBlockDeviceBound = ::foundation::os::EntryBound::constant<4096>();

#ifdef CRUCIBLE_SENSE_HUB_EXTENDED
constexpr AbsoluteCText kVmstatPath{"/proc/vmstat"};
constexpr AbsoluteCText kLoadavgPath{"/proc/loadavg"};
constexpr AbsoluteCText kPressureCpuPath{"/proc/pressure/cpu"};
constexpr AbsoluteCText kPressureMemoryPath{"/proc/pressure/memory"};
constexpr AbsoluteCText kPressureIoPath{"/proc/pressure/io"};
#endif

// A block statistics file and a pressure file hold one or two short lines.
using SmallText = ::fixy::FixedText<512>;

// The number reads, which check each value against 64 bits.
using proc_text::add_read;
using proc_text::count_of_line;
using proc_text::is_blank;
using proc_text::is_decimal_digit;
using proc_text::leading_count;
using proc_text::prefix;
using proc_text::skip_blanks;
using proc_text::snmp_count;
using proc_text::suffix;
using proc_text::take_decimal;
using proc_text::take_hex;
using proc_text::take_line_of;

// A read has no value when the text holds no count at its place, or when the
// count does not fit 64 bits.
using Read = ::fixy::Option<uint64_t>;

[[nodiscard]] constexpr bool is_not_blank(char character) noexcept { return !is_blank(character); }

// The position of the first character in text, or the size of the text when
// it holds none.
[[nodiscard]] std::size_t position_of(::fixy::TextView text, char character) noexcept {
    return ::fixy::find(text, character).value_or(text.size());
}

// Drops the first count lines of text, with their newlines.  A text with
// fewer lines becomes empty.
[[nodiscard]] ::fixy::TextView after_lines(::fixy::TextView text, std::size_t count) noexcept {
    for (std::size_t line = 0; line < count; ++line) {
        text = suffix(text, position_of(text, '\n') + 1);
    }
    return text;
}

// Calls visit with each line of text that a newline ends, in order, without
// its newline.  A last line with no newline is not visited.
template <class Visit>
void for_each_line(::fixy::TextView text, Visit visit) noexcept {
    for (std::size_t newline = position_of(text, '\n'); newline < text.size(); newline = position_of(text, '\n')) {
        visit(prefix(text, newline));
        text = suffix(text, newline + 1);
    }
}

// Moves past the run of characters before the next blank.
void skip_word(::fixy::TextView& text) noexcept { text = suffix(text, leading_count(text, is_not_blank)); }

// Moves past the first stop, or to the end when the text holds none.
void skip_past(::fixy::TextView& text, char stop) noexcept { text = suffix(text, position_of(text, stop) + 1); }

#ifdef CRUCIBLE_SENSE_HUB_EXTENDED
// The position of the first needle in text, or the size of the text when it
// holds none.  The needle is not empty.
[[nodiscard]] std::size_t position_of(::fixy::TextView text, ::fixy::TextView needle) noexcept {
    return ::fixy::find(text, needle).value_or(text.size());
}

// Reads a decimal with up to two fractional digits, such as a load average
// or a pressure figure, as hundredths.  A whole part whose hundredths do not
// fit 64 bits gives no value.
[[nodiscard]] Read take_fixed_x100(::fixy::TextView& text) noexcept {
    Read whole = take_decimal(text);
    uint64_t fraction = 0;
    if (::fixy::starts_with(text, ".")) {
        text = suffix(text, 1);
        std::size_t const digits = ::fixy::min(leading_count(text, is_decimal_digit), std::size_t{2});
        for (char const character : prefix(text, digits)) {
            fraction = fraction * 10 + static_cast<uint64_t>(character - '0');
        }
        // A single fractional digit counts tenths, so scale it to hundredths.
        if (digits == 1) fraction *= 10;
        text = suffix(text, leading_count(text, is_decimal_digit));
    }
    return std::move(whole).and_then([fraction](uint64_t value) noexcept {
        return ::fixy::checked_mul(value, uint64_t{100}).and_then([fraction](uint64_t hundredths) noexcept {
            return ::fixy::checked_add(hundredths, fraction);
        });
    });
}
#endif

// True when the file at path can be read now.
[[nodiscard]] bool is_readable(ProcGauges::IO io, ProcGauges::Block block, AbsoluteCText path) noexcept {
    SmallText probe{};
    return ::foundation::os::read_file(io, block, path, probe).is_ok();
}

}  // anonymous namespace

ProcGauges::ProcGauges(::fixy::Box<ScratchText> scratch) noexcept : scratch_{std::move(scratch)} {}

ProcGauges ProcGauges::init(::fixy::InitLoadCtx const& init) noexcept {
    ProcGauges gauges{::fixy::mint_box<ScratchText>(init.cap().alloc)};
    IO const io = init.cap().io;
    Block const block = init.cap().block;

    gauges.is_slabinfo_readable_ = is_readable(io, block, kSlabinfoPath);
    gauges.is_interrupts_readable_ = is_readable(io, block, kInterruptsPath);
    gauges.is_softnet_stat_readable_ = is_readable(io, block, kSoftnetStatPath);
    gauges.is_snmp_readable_ = is_readable(io, block, kSnmpPath);
    gauges.is_proc_net_tcp_readable_ = is_readable(io, block, kProcNetTcpPath);

    // Every block device present now gets one path, in the byte order of the
    // names of the devices.  A device hot-plugged afterwards is picked up only
    // by a fresh init.  A host with no /sys/block, with more devices than the
    // bound of the listing, or with no memory for the listing has no block device
    // gauge for the whole session.
    auto keep_device = [&gauges, io, block](::foundation::os::DirectoryEntry const& entry) noexcept {
        BlockStatPath const path = ::foundation::os::join_absolute_path<BlockStatPath::capacity>(
            ::fixy::TextLiteral{"sys/block/"}, entry.name(), ::fixy::TextLiteral{"/stat"});
        if (!is_readable(io, block, path.c_text())) return ::foundation::os::Visit::proceed;
        // A full list keeps the paths of the first devices in that order, and
        // the walk stops.
        return gauges.block_stat_paths_.append(path).is_ok() ? ::foundation::os::Visit::proceed
                                                             : ::foundation::os::Visit::stop;
    };
    ::fixy::Result<::foundation::os::EntryList, ::foundation::os::ListingError> const devices =
        ::foundation::os::list_entries(init.cap().alloc, io, block, kSysBlockPath, kBlockDeviceBound);
    devices.match([&keep_device](::foundation::os::EntryList const& list) noexcept { list.for_each(keep_device); },
                  [](::foundation::os::ListingError) noexcept {});

#ifdef CRUCIBLE_SENSE_HUB_EXTENDED
    gauges.is_vmstat_readable_ = is_readable(io, block, kVmstatPath);
    gauges.is_loadavg_readable_ = is_readable(io, block, kLoadavgPath);
    gauges.is_pressure_cpu_readable_ = is_readable(io, block, kPressureCpuPath);
    gauges.is_pressure_memory_readable_ = is_readable(io, block, kPressureMemoryPath);
    gauges.is_pressure_io_readable_ = is_readable(io, block, kPressureIoPath);
#endif

    return gauges;
}

std::size_t ProcGauges::readable_count() const noexcept {
    std::size_t count = 0;
    if (is_slabinfo_readable_) ++count;
    if (is_interrupts_readable_) ++count;
    if (is_softnet_stat_readable_) ++count;
    if (is_snmp_readable_) ++count;
    if (is_proc_net_tcp_readable_) ++count;
    count += block_stat_paths_.size();
#ifdef CRUCIBLE_SENSE_HUB_EXTENDED
    if (is_vmstat_readable_) ++count;
    if (is_loadavg_readable_) ++count;
    if (is_pressure_cpu_readable_) ++count;
    if (is_pressure_memory_readable_) ++count;
    if (is_pressure_io_readable_) ++count;
#endif
    return count;
}

template <class Parse>
uint64_t ProcGauges::parse_scratch_(IO io, Block block, ::foundation::os::AbsoluteCText path, Parse parse) noexcept {
    auto [reading, scratch] =
        ::fixy::with_mut(std::move(scratch_), [io, block, path, &parse](ScratchText& text) noexcept -> uint64_t {
            if (::foundation::os::read_file(io, block, path, text).is_err() || text.size() == 0
                || text.size() == SCRATCH_BYTES) {
                return UNAVAILABLE;
            }
            return parse(::fixy::TextView{text.view()});
        });
    scratch_ = std::move(scratch);
    return reading;
}

uint64_t ProcGauges::read_slab_total_bytes_(IO io, Block block) noexcept {
    if (!is_slabinfo_readable_) return UNAVAILABLE;
    return parse_scratch_(io, block, kSlabinfoPath, [](::fixy::TextView text) noexcept {
        // The file opens with a version line and a column-name comment line,
        // then carries one line per cache:
        //   "<name> <active_objs> <num_objs> <objsize> ..."
        // A product or a sum past 64 bits gives no reading.
        Read total = ::fixy::some(uint64_t{0});
        for_each_line(after_lines(text, 2), [&total](::fixy::TextView line) noexcept {
            skip_blanks(line);
            skip_word(line);
            static_cast<void>(take_decimal(line));
            Read num_objs = take_decimal(line);
            Read objsize = take_decimal(line);
            total = add_read(total, std::move(num_objs).and_then([&objsize](uint64_t count) noexcept {
                return std::move(objsize).and_then(
                    [count](uint64_t size) noexcept { return ::fixy::checked_mul(count, size); });
            }));
        });
        return std::move(total).value_or(UNAVAILABLE);
    });
}

uint64_t ProcGauges::read_hardirq_total_count_(IO io, Block block) noexcept {
    if (!is_interrupts_readable_) return UNAVAILABLE;
    return parse_scratch_(io, block, kInterruptsPath, [&hardirqs = hardirqs_](::fixy::TextView text) noexcept {
        // A header line of CPU names comes first, then one line per
        // interrupt:
        //   "  <N>:  <count_cpu0>  <count_cpu1>  ...  <handler_name>"
        Read total = ::fixy::some(uint64_t{0});
        uint64_t counts = 0;
        for_each_line(after_lines(text, 1), [&total, &counts](::fixy::TextView line) noexcept {
            skip_blanks(line);
            skip_past(line, ':');
            // The handler name follows the last count, so the first non-digit
            // ends the per-CPU columns.
            for (;;) {
                skip_blanks(line);
                if (leading_count(line, is_decimal_digit) == 0) break;
                total = add_read(total, take_decimal(line));
                ++counts;
            }
        });
        return std::move(total)
            .map([&hardirqs, counts](uint64_t sum) noexcept {
                return hardirqs.advance(proc_text::CountPoll{.sum = sum, .counts = counts});
            })
            .value_or(UNAVAILABLE);
    });
}

uint64_t ProcGauges::read_napi_poll_total_(IO io, Block block) noexcept {
    if (!is_softnet_stat_readable_) return UNAVAILABLE;
    return parse_scratch_(io, block, kSoftnetStatPath, [&packets = napi_packets_](::fixy::TextView rest) noexcept {
        // One hex-formatted line per CPU.  Column 0 is packets_processed.
        // The last line counts also when no newline ends it.
        Read total = ::fixy::some(uint64_t{0});
        uint64_t counts = 0;
        while (rest.size() > 0) {
            std::size_t const newline = position_of(rest, '\n');
            ::fixy::TextView line = prefix(rest, newline);
            skip_blanks(line);
            total = add_read(total, take_hex(line));
            ++counts;
            rest = suffix(rest, newline + 1);
        }
        return std::move(total)
            .map([&packets, counts](uint64_t sum) noexcept {
                return packets.advance(proc_text::CountPoll{.sum = sum, .counts = counts});
            })
            .value_or(UNAVAILABLE);
    });
}

uint64_t ProcGauges::read_skb_drop_reason_total_(IO io, Block block) noexcept {
    if (!is_snmp_readable_) return UNAVAILABLE;
    return parse_scratch_(io, block, kSnmpPath, [](::fixy::TextView text) noexcept {
        ::fixy::TextView const protocol{"Ip:"};
        return add_read(snmp_count(text, {.protocol = protocol, .name = ::fixy::TextView{"InDiscards"}}),
                        snmp_count(text, {.protocol = protocol, .name = ::fixy::TextView{"OutDiscards"}}))
            .value_or(UNAVAILABLE);
    });
}

uint64_t ProcGauges::read_tcp_recv_buffer_max_(IO io, Block block) noexcept {
    if (!is_proc_net_tcp_readable_) return UNAVAILABLE;
    return parse_scratch_(io, block, kProcNetTcpPath, [](::fixy::TextView text) noexcept {
        // A header line comes first, then one line per socket:
        //   "  sl  local_address rem_address st tx_queue rx_queue tr ..."
        // The queue pair is one hex field of the form "XXXXXXXX:XXXXXXXX".
        Read max_rx = ::fixy::some(uint64_t{0});
        for_each_line(after_lines(text, 1), [&max_rx](::fixy::TextView line) noexcept {
            // sl, local_address, rem_address and st
            for (int field = 0; field < 4; ++field) {
                skip_blanks(line);
                skip_word(line);
            }
            // tx_queue, up to the colon
            skip_blanks(line);
            skip_past(line, ':');
            // rx_queue
            Read rx = take_hex(line);
            max_rx = std::move(max_rx).and_then([&rx](uint64_t largest) noexcept {
                return std::move(rx).map([largest](uint64_t queue) noexcept { return ::fixy::max(largest, queue); });
            });
        });
        return std::move(max_rx).value_or(UNAVAILABLE);
    });
}

uint64_t ProcGauges::read_block_queue_depth_max_(IO io, Block block) const noexcept {
    if (block_stat_paths_.size() == 0) return UNAVAILABLE;
    uint64_t max_depth = 0;
    bool is_any_read = false;
    for (BlockStatPath const& path : block_stat_paths_) {
        SmallText stat{};
        if (::foundation::os::read_file(io, block, path.c_text(), stat).is_err() || stat.size() == 0) continue;
        // The columns run: <read_ios> <read_merges> <read_sectors>
        // <read_ticks> <write_ios> <write_merges> <write_sectors>
        // <write_ticks> <in_flight> <io_ticks> <time_in_queue> ...
        // in_flight is column 8, counting from zero.
        ::fixy::TextView columns = stat.view();
        for (int column = 0; column < 8; ++column) {
            static_cast<void>(take_decimal(columns));
        }
        // A depth past 64 bits is no reading of its device.
        for (uint64_t const depth : take_decimal(columns)) {
            max_depth = ::fixy::max(max_depth, depth);
            is_any_read = true;
        }
    }
    return is_any_read ? max_depth : UNAVAILABLE;
}

uint64_t ProcGauges::read_printk_ring_bytes_free_() const noexcept {
    // Reading the debugfs printk file demands CAP_SYS_ADMIN and is restricted
    // on a normal system, so there is no reading to report.
    return UNAVAILABLE;
}

uint64_t ProcGauges::read_thp_split_total_([[maybe_unused]] IO io, [[maybe_unused]] Block block) noexcept {
#ifdef CRUCIBLE_SENSE_HUB_EXTENDED
    if (!is_vmstat_readable_) return UNAVAILABLE;
    return parse_scratch_(io, block, kVmstatPath, [](::fixy::TextView text) noexcept {
        // A kernel for an architecture with no huge page of the PUD level has
        // no line thp_split_pud, and it splits no such page.
        ::fixy::TextView const pud_name{"thp_split_pud"};
        ::fixy::TextView rest = text;
        Read const pud =
            take_line_of(rest, pud_name).is_some() ? count_of_line(text, pud_name) : ::fixy::some(uint64_t{0});
        return add_read(add_read(count_of_line(text, ::fixy::TextView{"thp_split_page"}),
                                 count_of_line(text, ::fixy::TextView{"thp_split_pmd"})),
                        pud)
            .value_or(UNAVAILABLE);
    });
#else
    // The vmstat file is read only in the extended build.
    return UNAVAILABLE;
#endif
}

#ifdef CRUCIBLE_SENSE_HUB_EXTENDED

uint64_t ProcGauges::read_numa_hit_ratio_x100_(IO io, Block block) noexcept {
    if (!is_vmstat_readable_) return UNAVAILABLE;
    return parse_scratch_(io, block, kVmstatPath, [](::fixy::TextView text) noexcept {
        Read hit = count_of_line(text, ::fixy::TextView{"numa_hit"});
        Read miss = count_of_line(text, ::fixy::TextView{"numa_miss"});
        return std::move(hit)
            .and_then([&miss](uint64_t hits) noexcept {
                return std::move(miss).map([hits](uint64_t misses) noexcept {
                    return proc_text::numa_hit_ratio_x100(proc_text::NumaCounts{.hit = hits, .miss = misses});
                });
            })
            .value_or(UNAVAILABLE);
    });
}

uint64_t ProcGauges::read_tcp_established_current_(IO io, Block block) noexcept {
    if (!is_snmp_readable_) return UNAVAILABLE;
    return parse_scratch_(io, block, kSnmpPath, [](::fixy::TextView text) noexcept {
        return snmp_count(text, {.protocol = ::fixy::TextView{"Tcp:"}, .name = ::fixy::TextView{"CurrEstab"}})
            .value_or(UNAVAILABLE);
    });
}

ProcGauges::LoadAverages ProcGauges::read_loadavg_x100_(IO io, Block block) const noexcept {
    if (!is_loadavg_readable_) return LoadAverages{};
    ::fixy::FixedText<256> text{};
    if (::foundation::os::read_file(io, block, kLoadavgPath, text).is_err() || text.size() == 0) return LoadAverages{};
    ::fixy::TextView rest = text.view();
    LoadAverages averages{};
    averages.one_minute_x100 = take_fixed_x100(rest).value_or(UNAVAILABLE);
    averages.five_minutes_x100 = take_fixed_x100(rest).value_or(UNAVAILABLE);
    averages.fifteen_minutes_x100 = take_fixed_x100(rest).value_or(UNAVAILABLE);
    return averages;
}

uint64_t ProcGauges::read_pressure_avg10_x100_(IO io, Block block, bool is_source_readable,
                                               ::foundation::os::AbsoluteCText path,
                                               ::fixy::TextView kind) const noexcept {
    if (!is_source_readable) return UNAVAILABLE;
    SmallText text{};
    if (::foundation::os::read_file(io, block, path, text).is_err() || text.size() == 0) return UNAVAILABLE;
    // A pressure file carries two lines:
    //   "some avg10=<f> avg60=<f> avg300=<f> total=<u64>"
    //   "full avg10=<f> avg60=<f> avg300=<f> total=<u64>"
    // The "some" line covers any task blocked, where "full" covers only the
    // case of every task blocked.
    ::fixy::TextView const view = text.view();
    std::size_t const hit = position_of(view, kind);
    if (hit == view.size()) return UNAVAILABLE;
    ::fixy::TextView const from_kind = suffix(view, hit);
    std::size_t const tag = position_of(from_kind, ::fixy::TextView{"avg10="});
    if (tag == from_kind.size()) return UNAVAILABLE;
    ::fixy::TextView value = suffix(from_kind, tag + 6);
    return take_fixed_x100(value).value_or(UNAVAILABLE);
}

#endif  // CRUCIBLE_SENSE_HUB_EXTENDED

void ProcGauges::populate(IO io, Block block, ::fixy::View<uint64_t> gauges) noexcept {
    using v2::Gauge;
    auto const write = [&gauges](Gauge gauge, uint64_t value) noexcept {
        for (auto const& slot : gauges.get(static_cast<std::size_t>(gauge))) {
            *slot = value;
        }
    };

    write(Gauge::SLAB_TOTAL_BYTES, read_slab_total_bytes_(io, block));
    write(Gauge::HARDIRQ_TOTAL_COUNT, read_hardirq_total_count_(io, block));
    write(Gauge::NAPI_POLL_TOTAL, read_napi_poll_total_(io, block));
    write(Gauge::SKB_DROP_REASON_TOTAL, read_skb_drop_reason_total_(io, block));
    write(Gauge::TCP_RECV_BUFFER_MAX, read_tcp_recv_buffer_max_(io, block));
    write(Gauge::BLOCK_QUEUE_DEPTH_MAX, read_block_queue_depth_max_(io, block));
    write(Gauge::PRINTK_RING_BYTES_FREE, read_printk_ring_bytes_free_());
    write(Gauge::THP_SPLIT, read_thp_split_total_(io, block));

#ifdef CRUCIBLE_SENSE_HUB_EXTENDED
    write(Gauge::NUMA_HIT_RATIO_X100, read_numa_hit_ratio_x100_(io, block));
    write(Gauge::TCP_ESTABLISHED_CURRENT, read_tcp_established_current_(io, block));

    LoadAverages const averages = read_loadavg_x100_(io, block);
    write(Gauge::LOAD_AVG_1M_X100, averages.one_minute_x100);
    write(Gauge::LOAD_AVG_5M_X100, averages.five_minutes_x100);
    write(Gauge::LOAD_AVG_15M_X100, averages.fifteen_minutes_x100);

    write(Gauge::PSI_CPU_SOME_AVG10_X100,
          read_pressure_avg10_x100_(io, block, is_pressure_cpu_readable_, kPressureCpuPath, ::fixy::TextView{"some"}));
    write(Gauge::PSI_MEM_SOME_AVG10_X100, read_pressure_avg10_x100_(io, block, is_pressure_memory_readable_,
                                                                    kPressureMemoryPath, ::fixy::TextView{"some"}));
    write(Gauge::PSI_IO_SOME_AVG10_X100,
          read_pressure_avg10_x100_(io, block, is_pressure_io_readable_, kPressureIoPath, ::fixy::TextView{"some"}));
#endif
}

}  // namespace crucible::perf

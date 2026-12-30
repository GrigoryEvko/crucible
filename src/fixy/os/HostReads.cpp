// The readers of the facts of a host (fixy/os/HostReads.h).  Each read goes
// through a door of the base, and each parse is a pure function of a text.

#include <fixy/os/HostReads.h>

#include <fixy/os/CpuList.h>
#include <fixy/os/FileLines.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>
#include <foundation/core/Parse.h>
#include <foundation/core/TextJoin.h>
#include <foundation/core/WordCursor.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/Directory.h>
#include <foundation/os/EntryName.h>
#include <foundation/os/File.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>

namespace fixy::os {

namespace {

namespace core = ::foundation::core;
namespace os_door = ::foundation::os;
using ::foundation::algebra::lattices::AffinityMask;
using core::TextView;

// The error of a file that does not hold the grammar of its kind.
constexpr HostReadError kParseBreak{.step = HostReadStep::parse, .error = os_door::Errno::eio};

// The error of a file or a list that passes the buffer of its reader.
constexpr HostReadError kCapacityBreak{.step = HostReadStep::capacity, .error = os_door::Errno::eoverflow};

// The capacity of a line of /proc/stat that the reader parses.  The line
// intr passes it on most hosts, and the door counts it as a long line.
constexpr std::size_t kStatLineBytes = 4096;

// The capacity of a line of /proc/interrupts.  The kernel prints each count
// of 32 bits in 11 characters, so a line of cpu_capacity CPUs fits.
constexpr std::size_t kInterruptLineBytes = 32768;

// Whether a file of the kernel gave its text.  The base type has the size of
// a HostReadError, so each alternative of a Result of the two writes each
// byte of its storage, and a copy of the Result reads no byte that no store
// wrote.
enum class FileFound : std::uint32_t {
    present,
    absent,
};

// The text with no newline at its end.
[[nodiscard]] TextView line_of(TextView text) noexcept {
    return core::ends_with(text, TextView{"\n"}) ? text.prefix_up_to(text.size() - 1) : text;
}

// The number of text, or none for a text that is no number of T.
template <class T>
[[nodiscard]] core::Option<T> number_of(TextView text) noexcept {
    return core::parse<T>(text).match([](T value) noexcept { return core::Option<T>::some(value); },
                                      [](core::ParseError) noexcept { return core::Option<T>{}; });
}

// The next word of words as a number of T, or none.
template <class T>
[[nodiscard]] core::Option<T> next_number(core::WordCursor& words) noexcept {
    core::Option<T> number{};
    for (TextView const word : words.next())
        number = number_of<T>(word);
    return number;
}

// Reads the small file at path into text.  absent for a file that the kernel
// does not give.  A text that fills the buffer gives the capacity step,
// because the file can hold more.
template <std::size_t Capacity>
[[nodiscard]] core::Result<FileFound, HostReadError>
read_host_text(core::IO io, core::Block block, os_door::AbsoluteCText path, core::FixedText<Capacity>& text) noexcept {
    using Read = core::Result<FileFound, HostReadError>;
    return os_door::read_file(io, block, path, text)
        .match(
            [&text](core::Unit) noexcept -> Read {
                if (text.size() == Capacity) return Read{core::err(kCapacityBreak)};
                return Read{FileFound::present};
            },
            [](os_door::Errno error) noexcept -> Read {
                if (error == os_door::Errno::enoent) return Read{FileFound::absent};
                return Read{core::err(HostReadError{.step = HostReadStep::read, .error = error})};
            });
}

// The error of a read of lines as the error of a host read.
constexpr auto host_error_of = [](FileLinesError error) noexcept {
    return HostReadError{.step = error.step == FileLinesStep::open ? HostReadStep::open : HostReadStep::read,
                         .error = error.error};
};

// A name of sysfs and the enumerator that it names.
template <class E>
struct NameRow {
    TextView name{};
    E value{};
};

// The enumerator of rows that name names, or none.  Complexity: one compare
// of text for each row.
template <class E, std::size_t Count>
[[nodiscard]] core::Option<E> value_of_name(NameRow<E> const (&rows)[Count], TextView name) noexcept {
    for (NameRow<E> const& row : rows) {
        if (row.name == name) return core::Option<E>::some(row.value);
    }
    return core::Option<E>{};
}

constexpr NameRow<KernelClock> kClockNames[] = {
    {TextView{"tsc"}, KernelClock::tsc},
    {TextView{"tsc-early"}, KernelClock::tsc_early},
    {TextView{"kvm-clock"}, KernelClock::kvm_clock},
    {TextView{"hpet"}, KernelClock::hpet},
    {TextView{"acpi_pm"}, KernelClock::acpi_pm},
    {TextView{"arch_sys_counter"}, KernelClock::arch_sys_counter},
    {TextView{"hyperv_clocksource_tsc_page"}, KernelClock::hyperv_clocksource_tsc_page},
    {TextView{"hyperv_clocksource_msr"}, KernelClock::hyperv_clocksource_msr},
    {TextView{"xen"}, KernelClock::xen},
    {TextView{"jiffies"}, KernelClock::jiffies},
    {TextView{"refined-jiffies"}, KernelClock::refined_jiffies},
};

constexpr NameRow<IdleDriver> kDriverNames[] = {
    {TextView{"none"}, IdleDriver::absent},         {TextView{"intel_idle"}, IdleDriver::intel_idle},
    {TextView{"acpi_idle"}, IdleDriver::acpi_idle}, {TextView{"haltpoll"}, IdleDriver::haltpoll},
    {TextView{"psci_idle"}, IdleDriver::psci_idle},
};

constexpr NameRow<IdleGovernor> kGovernorNames[] = {
    {TextView{"menu"}, IdleGovernor::menu},
    {TextView{"teo"}, IdleGovernor::teo},
    {TextView{"ladder"}, IdleGovernor::ladder},
    {TextView{"haltpoll"}, IdleGovernor::haltpoll},
};

constexpr os_door::AbsoluteCText kCurrentClockPath{"/sys/devices/system/clocksource/clocksource0/current_clocksource"};
constexpr os_door::AbsoluteCText kAvailableClockPath{
    "/sys/devices/system/clocksource/clocksource0/available_clocksource"};
constexpr os_door::AbsoluteCText kIdleDriverPath{"/sys/devices/system/cpu/cpuidle/current_driver"};
constexpr os_door::AbsoluteCText kIdleGovernorPath{"/sys/devices/system/cpu/cpuidle/current_governor"};
constexpr os_door::AbsoluteCText kIdleGovernorReadOnlyPath{"/sys/devices/system/cpu/cpuidle/current_governor_ro"};
constexpr os_door::AbsoluteCText kStatPath{"/proc/stat"};
constexpr os_door::AbsoluteCText kInterruptsPath{"/proc/interrupts"};
constexpr os_door::AbsoluteCText kThreadSchedStatPath{"/proc/thread-self/schedstat"};

// The text of a file of one name, with its newline.
using NameText = core::FixedText<64>;

// The first word of a file of one name that the kernel gave, or none.
[[nodiscard]] core::Option<TextView> first_word_of(FileFound found,
                                                   NameText const& text CRUCIBLE_LIFETIMEBOUND) noexcept {
    if (found == FileFound::absent) return core::Option<TextView>{};
    core::WordCursor words{line_of(text.view())};
    return words.next();
}
void first_word_of(FileFound found, NameText const&& text) = delete("the word borrows the text, and a temporary "
                                                                    "ends with the full expression");

// The paths of the idle states of a CPU: the cpuidle directory, and a file of
// a state below it.
using IdleDirectoryPath = os_door::AbsolutePathText<64>;
using IdleFilePath = os_door::AbsolutePathText<320>;

// The text of a file of a number of an idle state.
using NumberText = core::FixedText<32>;

// The number K of an entry stateK of a cpuidle directory, or none for each
// other entry, such as driver.
[[nodiscard]] core::Option<std::uint32_t> state_number_of(TextView name) noexcept {
    TextView const prefix{"state"};
    if (!core::starts_with(name, prefix)) return core::Option<std::uint32_t>{};
    return number_of<std::uint32_t>(name.suffix_after(prefix.size()));
}

// Reads the file leaf of the idle state entry of cpu into text, which must
// exist.
template <std::size_t Capacity, std::size_t LeafBytes>
[[nodiscard]] core::Result<core::Unit, HostReadError>
read_state_file(core::IO io, core::Block block, CpuIndex cpu, os_door::EntryName const& entry,
                core::TextLiteral<LeafBytes> leaf, core::FixedText<Capacity>& text) noexcept {
    IdleFilePath const path = os_door::join_absolute_path<IdleFilePath::capacity>(
        core::TextLiteral{"sys/devices/system/cpu/cpu"}, core::DecimalText{cpu.raw()}, core::TextLiteral{"/cpuidle/"},
        entry, leaf);
    CRUCIBLE_TRY(found, read_host_text(io, block, path.c_text(), text));
    if (found == FileFound::absent) return core::err(kParseBreak);
    return core::Unit{};
}

// The idle state of the entry stateK of cpu.
[[nodiscard]] core::Result<IdleState, HostReadError> read_idle_state(core::IO io, core::Block block, CpuIndex cpu,
                                                                     os_door::EntryName const& entry) noexcept {
    NameText name{};
    NumberText latency{};
    NumberText residency{};
    NumberText disable{};
    CRUCIBLE_TRY(name_read, read_state_file(io, block, cpu, entry, core::TextLiteral{"/name"}, name));
    CRUCIBLE_TRY(latency_read, read_state_file(io, block, cpu, entry, core::TextLiteral{"/latency"}, latency));
    CRUCIBLE_TRY(residency_read, read_state_file(io, block, cpu, entry, core::TextLiteral{"/residency"}, residency));
    CRUCIBLE_TRY(disable_read, read_state_file(io, block, cpu, entry, core::TextLiteral{"/disable"}, disable));
    static_cast<void>(name_read);
    static_cast<void>(latency_read);
    static_cast<void>(residency_read);
    static_cast<void>(disable_read);
    IdleState state{};
    if (state.name.append(line_of(name.view())).is_err()) return core::err(kParseBreak);
    CRUCIBLE_LET_ELSE(exit_latency, number_of<std::uint32_t>(line_of(latency.view())), core::err(kParseBreak));
    CRUCIBLE_LET_ELSE(target, number_of<std::uint32_t>(line_of(residency.view())), core::err(kParseBreak));
    CRUCIBLE_LET_ELSE(switch_word, number_of<std::uint32_t>(line_of(disable.view())), core::err(kParseBreak));
    state.exit_latency = IdleMicros{exit_latency};
    state.target_residency = IdleMicros{target};
    state.is_disabled = switch_word != 0;
    return state;
}

// The kind of a word of the header of /proc/interrupts: the CPU of a word
// "CPUn", or none.
[[nodiscard]] core::Option<CpuIndex> column_of_word(TextView word) noexcept {
    TextView const prefix{"CPU"};
    if (!core::starts_with(word, prefix)) return core::Option<CpuIndex>{};
    CRUCIBLE_LET_ELSE(number, number_of<std::uint32_t>(word.suffix_after(prefix.size())), core::Option<CpuIndex>{});
    if (number >= ::foundation::algebra::lattices::cpu_capacity) return core::Option<CpuIndex>{};
    return core::Option<CpuIndex>::some(CpuIndex{number});
}

// True when line is the timer line wanted, by its label and its last word.
[[nodiscard]] bool is_timer_line(TextView line, TimerLine wanted) noexcept {
    core::WordCursor words{line};
    core::Option<TextView> const label = words.next();
    if (wanted == TimerLine::local_timer) {
        return label.is_some_and([](TextView word) { return word == TextView{"LOC:"}; });
    }
    if (!label.is_some_and([](TextView word) { return core::ends_with(word, TextView{":"}); })) return false;
    TextView last{};
    bool has_word = true;
    while (has_word) {
        has_word = false;
        for (TextView const word : words.next()) {
            last = word;
            has_word = true;
        }
    }
    return last == TextView{"arch_timer"};
}

// The timer line of this architecture.
[[nodiscard]] constexpr TimerLine timer_line_of_this_core() noexcept {
#if defined(__aarch64__)
    return TimerLine::arch_timer;
#else
    return TimerLine::local_timer;
#endif
}

}  // namespace

core::Option<KernelClock> kernel_clock_of_name(TextView name) noexcept { return value_of_name(kClockNames, name); }

TimekeepingFacts timekeeping_of_texts(TextView current, TextView available) noexcept {
    TimekeepingFacts facts{};
    core::WordCursor current_words{line_of(current)};
    for (TextView const word : current_words.next())
        facts.current = kernel_clock_of_name(word);
    core::WordCursor words{line_of(available)};
    bool has_word = true;
    while (has_word) {
        has_word = false;
        for (TextView const word : words.next()) {
            has_word = true;
            kernel_clock_of_name(word).match(
                [&facts](KernelClock clock) noexcept { facts.available.set(clock); },
                [&facts]() noexcept {
                    facts.unknown_available =
                        core::saturating_add(facts.unknown_available, core::CountOf<UnknownClock, std::uint32_t>{1U});
                });
        }
    }
    return facts;
}

core::Result<TimekeepingFacts, HostReadError> read_timekeeping_facts(core::IO io, core::Block block) noexcept {
    NameText current{};
    core::FixedText<512> available{};
    CRUCIBLE_TRY(current_found, read_host_text(io, block, kCurrentClockPath, current));
    CRUCIBLE_TRY(available_found, read_host_text(io, block, kAvailableClockPath, available));
    TextView const current_text = current_found == FileFound::present ? current.view() : TextView{};
    TextView const available_text = available_found == FileFound::present ? available.view() : TextView{};
    return timekeeping_of_texts(current_text, available_text);
}

core::Option<IdleDriver> idle_driver_of_name(TextView name) noexcept { return value_of_name(kDriverNames, name); }

core::Option<IdleGovernor> idle_governor_of_name(TextView name) noexcept { return value_of_name(kGovernorNames, name); }

core::Result<IdleFacts, HostReadError> read_idle_facts(core::IO io, core::Block block) noexcept {
    IdleFacts facts{};
    NameText driver{};
    CRUCIBLE_TRY(driver_found, read_host_text(io, block, kIdleDriverPath, driver));
    for (TextView const word : first_word_of(driver_found, driver))
        facts.driver = idle_driver_of_name(word);
    NameText governor{};
    CRUCIBLE_TRY(governor_found, read_host_text(io, block, kIdleGovernorPath, governor));
    if (governor_found == FileFound::absent) {
        CRUCIBLE_TRY(read_only_found, read_host_text(io, block, kIdleGovernorReadOnlyPath, governor));
        governor_found = read_only_found;
    }
    for (TextView const word : first_word_of(governor_found, governor))
        facts.governor = idle_governor_of_name(word);
    return facts;
}

core::Result<IdleStates, HostReadError> read_idle_states(core::Alloc alloc, core::IO io, core::Block block,
                                                         CpuIndex cpu) noexcept {
    using States = core::Result<IdleStates, HostReadError>;
    IdleDirectoryPath const directory = os_door::join_absolute_path<IdleDirectoryPath::capacity>(
        core::TextLiteral{"sys/devices/system/cpu/cpu"}, core::DecimalText{cpu.raw()}, core::TextLiteral{"/cpuidle"});
    core::Result<os_door::EntryList, os_door::ListingError> listed =
        os_door::list_entries(alloc, io, block, directory.c_text(), os_door::EntryBound::constant<64>());
    return static_cast<core::Result<os_door::EntryList, os_door::ListingError>&&>(listed).match(
        [io, block, cpu](os_door::EntryList list) noexcept -> States {
            IdleStates states{};
            core::Option<HostReadError> failure{};
            // The list sorts the names by their bytes, and the numbers of the
            // states are 0 to kMaxIdleStates - 1, one digit each, so the
            // states come in the order of their numbers.
            list.for_each([io, block, cpu, &states, &failure](os_door::DirectoryEntry const& entry) noexcept {
                CRUCIBLE_LET_ELSE(number, state_number_of(entry.name().view()), os_door::Visit::proceed);
                if (number != states.size()) {
                    failure = core::Option<HostReadError>::some(number < kMaxIdleStates ? kParseBreak : kCapacityBreak);
                    return os_door::Visit::stop;
                }
                return read_idle_state(io, block, cpu, entry.name())
                    .match(
                        [&states, &failure](IdleState state) noexcept {
                            if (states.append(state).is_err()) {
                                failure = core::Option<HostReadError>::some(kCapacityBreak);
                                return os_door::Visit::stop;
                            }
                            return os_door::Visit::proceed;
                        },
                        [&failure](HostReadError error) noexcept {
                            failure = core::Option<HostReadError>::some(error);
                            return os_door::Visit::stop;
                        });
            });
            return static_cast<core::Option<HostReadError>&&>(failure).match(
                [](HostReadError error) noexcept -> States { return States{core::err(error)}; },
                [&states]() noexcept -> States { return States{states}; });
        },
        [](os_door::ListingError error) noexcept -> States {
            if (error == os_door::ListingError{.step = os_door::ListingStep::open, .error = os_door::Errno::enoent}) {
                return States{IdleStates{}};
            }
            switch (error.step) {
                case os_door::ListingStep::open:
                    return States{core::err(HostReadError{.step = HostReadStep::open, .error = error.error})};
                // The host refused a read, or the memory of the list, with enomem.
                case os_door::ListingStep::read:
                case os_door::ListingStep::memory:
                    return States{core::err(HostReadError{.step = HostReadStep::read, .error = error.error})};
                case os_door::ListingStep::record:
                    return States{core::err(kParseBreak)};
                case os_door::ListingStep::capacity:
                default:
                    return States{core::err(kCapacityBreak)};
            }
        });
}

core::Option<ProcfsTickRate> read_procfs_tick_rate() noexcept {
    return os_door::read_auxiliary(os_door::AuxiliaryEntry::clock_ticks_per_second)
        .match(
            [](std::uint64_t per_second) noexcept {
                return core::Option<ProcfsTickRate>::some(ProcfsTickRate{.per_second = ProcfsTicks{per_second}});
            },
            []() noexcept { return core::Option<ProcfsTickRate>{}; });
}

core::Option<SpanNanoseconds> nanoseconds_of(ProcfsTicks ticks, ProcfsTickRate rate) noexcept {
    constexpr std::uint64_t kNanosecondsPerSecond = 1000000000U;
    return core::checked_mul_div(ticks.raw(), kNanosecondsPerSecond, rate.per_second.raw())
        .match(
            [](std::uint64_t nanoseconds) noexcept {
                return core::Option<SpanNanoseconds>::some(SpanNanoseconds{nanoseconds});
            },
            []() noexcept { return core::Option<SpanNanoseconds>{}; });
}

core::Option<CpuTimes> cpu_times_of_line(TextView line) noexcept {
    TextView const prefix{"cpu"};
    core::WordCursor words{line};
    CRUCIBLE_LET_ELSE(label, words.next(), core::Option<CpuTimes>{});
    if (!core::starts_with(label, prefix)) return core::Option<CpuTimes>{};
    CpuTimes times{};
    if (label.size() != prefix.size()) {
        CRUCIBLE_LET_ELSE(number, number_of<std::uint32_t>(label.suffix_after(prefix.size())),
                          core::Option<CpuTimes>{});
        if (number >= ::foundation::algebra::lattices::cpu_capacity) return core::Option<CpuTimes>{};
        times.owner = CpuTimesOwner::one_cpu;
        times.cpu = CpuIndex{number};
    }
    for (core::Index<kCpuTimeCounts> const column : core::IndexRange<kCpuTimeCounts>{}) {
        CRUCIBLE_LET_ELSE(count, next_number<std::uint64_t>(words), core::Option<CpuTimes>{});
        times.ticks.set(column, count);
    }
    return core::Option<CpuTimes>::some(times);
}

core::Option<os_door::StealShare> steal_share_of(CpuTimes const& times) noexcept {
    using Share = core::Option<os_door::StealShare>;
    std::uint64_t sum = 0;
    for (std::uint64_t const count : times.ticks) {
        CRUCIBLE_LET_ELSE(next, core::checked_add(sum, count), Share{});
        sum = next;
    }
    if (sum == 0) return Share{};
    // The steal is at most the sum, so the share is at most kWholeShare.
    std::uint64_t const steal = times.count_at(cpu_time_column::steal).raw();
    CRUCIBLE_LET_ELSE(share, core::checked_mul_div(steal, std::uint64_t{os_door::kWholeShare.raw()}, sum), Share{});
    return Share::some(os_door::StealShare{core::saturating_narrow<std::uint32_t>(share)});
}

core::Option<CpuSteal> cpu_steal_of_line(TextView line) noexcept {
    CRUCIBLE_LET_ELSE(times, cpu_times_of_line(line), core::Option<CpuSteal>{});
    if (times.owner != CpuTimesOwner::one_cpu) return core::Option<CpuSteal>{};
    return core::Option<CpuSteal>::some(CpuSteal{.cpu = times.cpu, .steal = times.count_at(cpu_time_column::steal)});
}

core::Result<core::HeapArray<CpuSteal>, HostReadError> read_cpu_steal(core::Alloc alloc, core::IO io, core::Block block,
                                                                      core::Nondet) noexcept {
    using Steals = core::Result<core::HeapArray<CpuSteal>, HostReadError>;
    core::FixedList<CpuSteal, ::foundation::algebra::lattices::cpu_capacity> steals{};
    bool is_full = false;
    auto keep = [&steals, &is_full](TextView line) noexcept {
        for (CpuSteal const steal : cpu_steal_of_line(line)) {
            if (steals.append(steal).is_err()) {
                is_full = true;
                return os_door::Visit::stop;
            }
        }
        return os_door::Visit::proceed;
    };
    CRUCIBLE_TRY(read, for_each_file_line<kStatLineBytes>(io, block, kStatPath, keep).map_err(host_error_of));
    static_cast<void>(read);
    if (is_full) return Steals{core::err(kCapacityBreak)};
    core::HeapArray<CpuSteal> each = core::mint_heap_array(
        alloc, core::HeapCount<CpuSteal>::expect_fits(steals.size(), "the steals of the CPUs of a host fit a layout"),
        CpuSteal{});
    std::size_t position = 0;
    for (CpuSteal const steal : steals.view()) {
        each.set(position, steal);
        ++position;
    }
    return Steals{static_cast<core::HeapArray<CpuSteal>&&>(each)};
}

core::Option<core::HeapArray<CpuIndex>> interrupt_columns_of_line(core::Alloc alloc, TextView line) noexcept {
    using Columns = core::Option<core::HeapArray<CpuIndex>>;
    std::size_t count = 0;
    core::WordCursor counting{line};
    bool has_word = true;
    while (has_word) {
        has_word = false;
        for (TextView const word : counting.next()) {
            if (column_of_word(word).is_none()) return Columns{};
            has_word = true;
            ++count;
        }
    }
    if (count == 0 || count > ::foundation::algebra::lattices::cpu_capacity) return Columns{};
    core::HeapArray<CpuIndex> columns = core::mint_heap_array(
        alloc, core::HeapCount<CpuIndex>::expect_fits(count, "at most cpu_capacity columns fit a layout"),
        CpuIndex{std::uint32_t{0}});
    core::WordCursor words{line};
    for (std::size_t position = 0; position < count; ++position) {
        for (TextView const word : words.next()) {
            for (CpuIndex const cpu : column_of_word(word))
                columns.set(position, cpu);
        }
    }
    return Columns::some(static_cast<core::HeapArray<CpuIndex>&&>(columns));
}

core::Result<core::Option<core::HeapArray<CpuTimerCount>>, TimerLineBreak>
timer_counts_of_line(core::Alloc alloc, TextView line, core::View<CpuIndex const> columns, TimerLine wanted) noexcept {
    using Counts = core::Result<core::Option<core::HeapArray<CpuTimerCount>>, TimerLineBreak>;
    if (!is_timer_line(line, wanted)) return Counts{core::Option<core::HeapArray<CpuTimerCount>>{}};
    core::WordCursor words{line};
    static_cast<void>(words.next());
    core::HeapArray<CpuTimerCount> counts = core::mint_heap_array(
        alloc, core::HeapCount<CpuTimerCount>::expect_fits(columns.size(), "at most cpu_capacity columns fit a layout"),
        CpuTimerCount{});
    std::size_t position = 0;
    for (CpuIndex const cpu : columns) {
        CRUCIBLE_LET_ELSE(word, words.next(), Counts{core::err(TimerLineBreak::short_row)});
        CRUCIBLE_LET_ELSE(count, number_of<std::uint64_t>(word), Counts{core::err(TimerLineBreak::bad_count)});
        counts.set(position, CpuTimerCount{.cpu = cpu, .count = TimerCount{count}});
        ++position;
    }
    return Counts{
        core::Option<core::HeapArray<CpuTimerCount>>::some(static_cast<core::HeapArray<CpuTimerCount>&&>(counts))};
}

core::Result<core::Option<LocalTimerCounts>, HostReadError>
read_local_timer_counts(core::Alloc alloc, core::IO io, core::Block block, core::Nondet) noexcept {
    using Timers = core::Result<core::Option<LocalTimerCounts>, HostReadError>;
    TimerLine const wanted = timer_line_of_this_core();
    core::HeapArray<CpuIndex> columns{};
    bool has_columns = false;
    core::HeapArray<CpuTimerCount> counts{};
    bool has_counts = false;
    bool has_failed = false;
    auto find = [alloc, wanted, &columns, &has_columns, &counts, &has_counts, &has_failed](TextView line) noexcept {
        if (!has_columns) {
            interrupt_columns_of_line(alloc, line)
                .match(
                    [&columns, &has_columns](core::HeapArray<CpuIndex> found) noexcept {
                        columns = static_cast<core::HeapArray<CpuIndex>&&>(found);
                        has_columns = true;
                    },
                    []() noexcept {});
            has_failed = !has_columns;
            return has_failed ? os_door::Visit::stop : os_door::Visit::proceed;
        }
        return timer_counts_of_line(alloc, line, columns.view(), wanted)
            .match(
                [&counts, &has_counts](core::Option<core::HeapArray<CpuTimerCount>> found) noexcept {
                    static_cast<core::Option<core::HeapArray<CpuTimerCount>>&&>(found).match(
                        [&counts, &has_counts](core::HeapArray<CpuTimerCount> held) noexcept {
                            counts = static_cast<core::HeapArray<CpuTimerCount>&&>(held);
                            has_counts = true;
                        },
                        []() noexcept {});
                    return has_counts ? os_door::Visit::stop : os_door::Visit::proceed;
                },
                [&has_failed](TimerLineBreak) noexcept {
                    has_failed = true;
                    return os_door::Visit::stop;
                });
    };
    CRUCIBLE_TRY(read,
                 for_each_file_line<kInterruptLineBytes>(io, block, kInterruptsPath, find).map_err(host_error_of));
    static_cast<void>(read);
    if (has_failed) return Timers{core::err(kParseBreak)};
    if (!has_counts) return Timers{core::Option<LocalTimerCounts>{}};
    return Timers{core::Option<LocalTimerCounts>::some(
        LocalTimerCounts{.line = wanted, .counts = static_cast<core::HeapArray<CpuTimerCount>&&>(counts)})};
}

core::Option<ThreadSchedStat> schedstat_of_text(TextView text) noexcept {
    core::WordCursor words{line_of(text)};
    CRUCIBLE_LET_ELSE(run_time, next_number<std::uint64_t>(words), core::Option<ThreadSchedStat>{});
    CRUCIBLE_LET_ELSE(run_delay, next_number<std::uint64_t>(words), core::Option<ThreadSchedStat>{});
    CRUCIBLE_LET_ELSE(timeslices, next_number<std::uint64_t>(words), core::Option<ThreadSchedStat>{});
    return core::Option<ThreadSchedStat>::some(ThreadSchedStat{
        .run_time = SpanNanoseconds{run_time},
        .run_delay = SpanNanoseconds{run_delay},
        .timeslices = core::CountOf<Timeslice, std::uint64_t>{timeslices},
    });
}

namespace {

// The schedstat of the file at path, or none when the kernel gives no file.
[[nodiscard]] core::Result<core::Option<ThreadSchedStat>, HostReadError>
read_schedstat_at(core::IO io, core::Block block, os_door::AbsoluteCText path) noexcept {
    using Stat = core::Result<core::Option<ThreadSchedStat>, HostReadError>;
    core::FixedText<128> text{};
    CRUCIBLE_TRY(found, read_host_text(io, block, path, text));
    if (found == FileFound::absent) return Stat{core::Option<ThreadSchedStat>{}};
    CRUCIBLE_LET_ELSE(stat, schedstat_of_text(text.view()), Stat{core::err(kParseBreak)});
    return Stat{core::Option<ThreadSchedStat>::some(stat)};
}

}  // namespace

core::Option<ProcessThreads> threads_of_stat(TextView text) noexcept {
    // The fields after the name, from the state on, and the count of the threads as the 18th of them
    // (proc_pid_stat(5)).
    constexpr std::size_t kThreadsAfterState = 17;
    std::size_t position = 0;
    std::size_t after_name = 0;
    for (char const character : text) {
        ++position;
        if (character == ')') after_name = position;
    }
    if (after_name == 0) return core::Option<ProcessThreads>{};
    core::WordCursor words{line_of(text).suffix_after(after_name)};
    CRUCIBLE_LET_ELSE(state, words.next(), core::Option<ProcessThreads>{});
    for (std::size_t field = 1; field < kThreadsAfterState; ++field)
        if (words.next().is_none()) return core::Option<ProcessThreads>{};
    CRUCIBLE_LET_ELSE(count, next_number<std::uint64_t>(words), core::Option<ProcessThreads>{});
    return core::Option<ProcessThreads>::some(
        ProcessThreads{.count = count, .has_first_ended = state == TextView{"Z"}});
}

core::Result<ProcessThreads, HostReadError> read_process_threads(core::IO io, core::Block block,
                                                                 core::Nondet) noexcept {
    core::FixedText<1024> text{};
    CRUCIBLE_TRY(found, read_host_text(io, block, os_door::AbsoluteCText{"/proc/self/stat"}, text));
    if (found == FileFound::absent) return core::err(kParseBreak);
    CRUCIBLE_LET_ELSE(threads, threads_of_stat(text.view()), core::err(kParseBreak));
    return threads;
}

core::Result<core::Option<AffinityMask>, HostReadError> read_l3_group(core::IO io, core::Block block,
                                                                      CpuIndex cpu) noexcept {
    using Group = core::Result<core::Option<AffinityMask>, HostReadError>;
    auto const path =
        os_door::join_absolute_path<128>(core::TextLiteral{"sys/devices/system/cpu/cpu"}, core::DecimalText{cpu.raw()},
                                         core::TextLiteral{"/cache/index3/shared_cpu_list"});
    core::FixedText<4096> text{};
    CRUCIBLE_TRY(found, read_host_text(io, block, path.c_text(), text));
    if (found == FileFound::absent) return Group{core::Option<AffinityMask>{}};
    return ::fixy::topology::parse_cpu_list(line_of(text.view()))
        .match([](AffinityMask group) noexcept { return Group{core::Option<AffinityMask>::some(group)}; },
               [](::fixy::topology::CpuPastCapacity) noexcept { return Group{core::err(kCapacityBreak)}; });
}

core::Result<core::Option<ThreadSchedStat>, HostReadError> read_thread_schedstat(core::IO io, core::Block block,
                                                                                 core::Nondet) noexcept {
    return read_schedstat_at(io, block, kThreadSchedStatPath);
}

core::Result<core::Option<ThreadSchedStat>, HostReadError>
read_task_schedstat(core::IO io, core::Block block, core::Nondet, ::fixy::process::ThreadId thread) noexcept {
    using TaskPath = os_door::AbsolutePathText<48>;
    TaskPath const path = os_door::join_absolute_path<TaskPath::capacity>(
        core::TextLiteral{"proc/self/task/"}, core::DecimalText{static_cast<std::uint32_t>(thread)},
        core::TextLiteral{"/schedstat"});
    return read_schedstat_at(io, block, path.c_text());
}

}  // namespace fixy::os

// The compile-time checks of fixy/atoms/Syscall.h.

#include <fixy/atoms/Syscall.h>

#include <foundation/reflect/EnumName.h>
#include <foundation/reflect/ReflectionList.h>

#include <meta>
#include <type_traits>
#include <utility>

namespace fixy::atom::detail::syscall_atom_self_test {

namespace fe = ::foundation::effects;
using SF = syscall::SyscallFamily;
using SI = syscall::SyscallId;

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"

// Every call holds exactly one row: a call with none would fall to the
// value after the loop in syscall_family_of_, and a call with two would
// make the family depend on the order of the table.
[[nodiscard]] consteval bool every_call_has_exactly_one_row_() noexcept {
    bool exact = true;
    static constexpr ::foundation::reflect::ReflectionList calls =
        ::foundation::reflect::reflection_list(std::meta::enumerators_of(^^SI));
    template for (constexpr auto call_member : calls) {
        constexpr SI call = [:call_member:];
        exact = exact && (syscall_rows_naming_(call) == 1);
    }
    return exact;
}

// Every row of the table names a call that exists.  A row for a value
// outside the enumerators would pass the check above and name nothing.
[[nodiscard]] consteval bool every_row_names_a_call_() noexcept {
    static constexpr ::foundation::reflect::ReflectionList calls =
        ::foundation::reflect::reflection_list(std::meta::enumerators_of(^^SI));
    for (const SyscallFamilyRow& row : syscall_family_table) {
        bool known = false;
        template for (constexpr auto call_member : calls) { known = known || ([:call_member:] == row.call); }
        if (!known) return false;
    }
    return true;
}

// Every family holds exactly one row of the family table.  A family with
// none would take the fallback of syscall_family_effects_of_, and a
// family with two would make its row depend on the order of the table.
[[nodiscard]] consteval bool every_family_has_exactly_one_row_() noexcept {
    bool exact = true;
    static constexpr ::foundation::reflect::ReflectionList families =
        ::foundation::reflect::reflection_list(std::meta::enumerators_of(^^SF));
    template for (constexpr auto family_member : families) {
        constexpr SF family = [:family_member:];
        exact = exact && (syscall_family_rows_naming_(family) == 1);
    }
    return exact;
}

#pragma GCC diagnostic pop

static_assert(every_call_has_exactly_one_row_(),
              "fixy/atoms/Syscall.h: an enumerator of SyscallId holds no row, or two rows, in "
              "syscall_family_table.  Add exactly one row that names its family.");
static_assert(every_row_names_a_call_(),
              "fixy/atoms/Syscall.h: a row of syscall_family_table names a value that is not an enumerator "
              "of SyscallId.");
// A row of the family table is the call, the family and the named reserved
// byte, with no padding.
static_assert(sizeof(SyscallFamilyRow) == 4);
static_assert(std::extent_v<decltype(syscall_family_table)> == ::foundation::reflect::enum_count<SI>,
              "fixy/atoms/Syscall.h: the table and the catalog must have the same size.");

// The catalog is append-only.  A new call raises this count.
static_assert(::foundation::reflect::enum_count<SI> == 94,
              "fixy/atoms/Syscall.h: SyscallId has a different number of calls than this pin records.  A new "
              "call appends at the next free ordinal and raises the count.  A call that disappeared moves "
              "stored federation keys, and somebody has to justify it.");
static_assert(::foundation::reflect::enum_count<SF> == 10,
              "fixy/atoms/Syscall.h: the family chain has ten families.  A new family needs a row in "
              "syscall_family_effects_table and a place in the chain.");

// Every family has exactly one row, and the table holds no other row.
static_assert(every_family_has_exactly_one_row_(),
              "fixy/atoms/Syscall.h: an enumerator of SyscallFamily holds no row, or two rows, in "
              "syscall_family_effects_table.  Add exactly one row that states its effects.");
static_assert(std::extent_v<decltype(syscall_family_effects_table)> == ::foundation::reflect::enum_count<SF>,
              "fixy/atoms/Syscall.h: the family table and the family chain must have the same size.");

// The header names the atoms of the roster by hand.  These two lists
// derive them from the enums: one per atom for each enumerator of
// SyscallId and one family atom for each enumerator of SyscallFamily, in
// the order of the enumerators.  The hand lists must be these lists, so a
// new call with no atom fails here.
inline constexpr ::foundation::reflect::ReflectionList enumerated_calls =
    ::foundation::reflect::reflection_list(std::meta::enumerators_of(^^SI));
inline constexpr ::foundation::reflect::ReflectionList enumerated_families =
    ::foundation::reflect::reflection_list(std::meta::enumerators_of(^^SF));

// Declared and never defined: only the return types are read.
template <std::size_t... Call>
auto enumerated_call_atoms_(std::index_sequence<Call...>)
    -> Pack<syscall::per<std::meta::extract<SI>(enumerated_calls[Call])>...>;
template <std::size_t... Family>
auto enumerated_family_atoms_(std::index_sequence<Family...>)
    -> Pack<syscall::family<std::meta::extract<SF>(enumerated_families[Family])>...>;

static_assert(std::is_same_v<syscall_call_atom_roster,
                             decltype(enumerated_call_atoms_(std::make_index_sequence<enumerated_calls.size()>{}))>,
              "fixy/atoms/Syscall.h: syscall_call_atom_roster must hold one per<SyscallId::name> for each "
              "enumerator of SyscallId, in the order of the enumerators.  Add the atom of each new call.");
static_assert(std::is_same_v<syscall_family_atom_roster, decltype(enumerated_family_atoms_(
                                                             std::make_index_sequence<enumerated_families.size()>{}))>,
              "fixy/atoms/Syscall.h: syscall_family_atom_roster must hold one family<SyscallFamily::name> for "
              "each enumerator of SyscallFamily, in the order of the chain.  Add the atom of each new family.");

static_assert(every_atom_in_is_rostered_<^^::fixy::atom::syscall, syscall_atom_roster>(),
              "fixy/atoms/Syscall.h: an atom declared in fixy::atom::syscall is missing from syscall_atom_roster.");
static_assert(every_roster_member_is_atom_<syscall_atom_roster>(),
              "fixy/atoms/Syscall.h: a member of syscall_atom_roster is not an atom.");
static_assert(every_roster_member_on_axis_<syscall_atom_roster, Axis::SyscallSurface>(),
              "fixy/atoms/Syscall.h: every system-call atom engages Axis::SyscallSurface.");
static_assert(every_roster_member_lifts_<syscall_atom_roster>(),
              "fixy/atoms/Syscall.h: every system-call atom lifts to an effect row.");
static_assert(::foundation::reflect::pack_size_v<syscall_atom_roster> == 94 + 10,
              "fixy/atoms/Syscall.h: the roster holds one atom per call and one per family.");
static_assert(std::is_same_v<::foundation::reflect::pack_at_t<41, syscall_atom_roster>, syscall::per<SI::bpf>>);
static_assert(
    std::is_same_v<::foundation::reflect::pack_at_t<49, syscall_atom_roster>, syscall::per<SI::clock_nanosleep>>);
static_assert(
    std::is_same_v<::foundation::reflect::pack_at_t<94 + 9, syscall_atom_roster>, syscall::family<SF::Privilege>>);

// The family of a call, read off the atom, at one call per family.
static_assert(syscall::per<SI::clock_gettime>::family == SF::VdsoOnly);
static_assert(syscall::per<SI::getpid>::family == SF::ReadOnlyState);
static_assert(syscall::per<SI::write>::family == SF::FileMutation);
static_assert(syscall::per<SI::fstat>::family == SF::FileMetadataRead);
static_assert(syscall::per<SI::newfstatat>::family == SF::FileMetadataRead);
static_assert(syscall::per<SI::statx>::family == SF::FileMetadataRead);
static_assert(syscall::per<SI::fstatfs>::family == SF::FileMetadataRead);
static_assert(syscall::per<SI::membarrier>::family == SF::ThreadSync);
static_assert(syscall::per<SI::process_madvise>::family == SF::MemoryMapping);
static_assert(syscall::per<SI::openat2>::family == SF::FileMutation);
static_assert(syscall::per<SI::mmap>::family == SF::MemoryMapping);
static_assert(syscall::per<SI::mlock2>::family == SF::MemoryMapping);
static_assert(syscall::per<SI::futex>::family == SF::ThreadSync);
static_assert(syscall::per<SI::sched_getattr>::family == SF::ThreadSync);
static_assert(syscall::per<SI::poll>::family == SF::ThreadSync);
static_assert(syscall::per<SI::epoll_wait>::family == SF::ThreadSync);
static_assert(syscall::per<SI::eventfd>::family == SF::ThreadSync);
static_assert(syscall::per<SI::nanosleep>::family == SF::ThreadSync);
static_assert(syscall::per<SI::clock_nanosleep>::family == SF::ThreadSync);
static_assert(syscall::per<SI::socket>::family == SF::NetworkIo);
static_assert(syscall::per<SI::socketpair>::family == SF::NetworkIo);
static_assert(syscall::per<SI::execve>::family == SF::ProcessControl);
static_assert(syscall::per<SI::bpf>::family == SF::Privilege);
static_assert(syscall::per<SI::perf_event_open>::family == SF::Privilege);

// The row, read off the atom.  A call that reads a clock, the core, the
// schedule, a peer, the id of the process or of the thread, or the state of
// the host lifts Nondet, and the other calls of its family do not.
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::clock_gettime>>, fe::Row<fe::Effect::Nondet>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::clock_getres>>, fe::Row<>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::getpid>>, fe::Row<fe::Effect::IO, fe::Effect::Nondet>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::gettid>>, fe::Row<fe::Effect::IO, fe::Effect::Nondet>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::sysinfo>>, fe::Row<fe::Effect::IO, fe::Effect::Nondet>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::getrusage>>, fe::Row<fe::Effect::IO, fe::Effect::Nondet>>);
// The setup of a ring gives the same answer each time, and the end of its wait depends on the time.
static_assert(
    std::is_same_v<fe::lift_row_t<syscall::per<SI::io_uring_setup>>, fe::Row<fe::Effect::IO, fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::io_uring_enter>>,
                             fe::Row<fe::Effect::IO, fe::Effect::Block, fe::Effect::Nondet>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::uname>>, fe::Row<fe::Effect::IO>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::mmap>>, fe::Row<fe::Effect::IO, fe::Effect::Block>>);
// A status read of a file lifts no Nondet: the door that returns such a value
// states the Nondet of its use.
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::fstat>>, fe::Row<fe::Effect::IO, fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::newfstatat>>, fe::Row<fe::Effect::IO, fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::futex>>, fe::Row<fe::Effect::Block, fe::Effect::Nondet>>);
static_assert(
    std::is_same_v<fe::lift_row_t<syscall::per<SI::epoll_wait>>, fe::Row<fe::Effect::Block, fe::Effect::Nondet>>);
static_assert(
    std::is_same_v<fe::lift_row_t<syscall::per<SI::clock_nanosleep>>, fe::Row<fe::Effect::Block, fe::Effect::Nondet>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::sched_yield>>, fe::Row<fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::eventfd>>, fe::Row<fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::recvmsg>>,
                             fe::Row<fe::Effect::IO, fe::Effect::Block, fe::Effect::Nondet>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::sendmsg>>, fe::Row<fe::Effect::IO, fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::socketpair>>, fe::Row<fe::Effect::IO, fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::per<SI::bpf>>, fe::Row<fe::Effect::IO, fe::Effect::Block>>);
static_assert(std::is_same_v<fe::lift_row_t<syscall::family<SF::NoSyscall>>, fe::Row<>>);

// The row of each family, in the canonical form that a hand-written row
// has, so that a lifted row and a stated row are one type.  A family atom
// names each call of its family and of each family below it, so it lifts
// each effect of those calls.  The reads of the clock lift Nondet at the
// bottom of the chain, and the file calls lift IO and Block.
using IoBlockNondet = fe::Row<fe::Effect::IO, fe::Effect::Block, fe::Effect::Nondet>;
static_assert(std::is_same_v<syscall_family_row_t<SF::VdsoOnly>, fe::Row<fe::Effect::Nondet>>);
static_assert(std::is_same_v<syscall_family_row_t<SF::ReadOnlyState>, fe::Row<fe::Effect::IO, fe::Effect::Nondet>>);
static_assert(std::is_same_v<syscall_family_row_t<SF::FileMetadataRead>, IoBlockNondet>);
static_assert(std::is_same_v<syscall_family_row_t<SF::FileMutation>, IoBlockNondet>);
static_assert(std::is_same_v<syscall_family_row_t<SF::MemoryMapping>, IoBlockNondet>);
static_assert(std::is_same_v<syscall_family_row_t<SF::ThreadSync>, IoBlockNondet>,
              "the family of the waits names the calls below it, and the file calls lift IO");
static_assert(std::is_same_v<syscall_family_row_t<SF::NetworkIo>, IoBlockNondet>);

// True when the family narrow is wide itself or stands below wide on the
// chain.  The order of the ordinals is not the order of the chain, so the
// walk follows family_below_.  Complexity: the depth of the chain.
[[nodiscard]] consteval bool is_at_or_below_on_chain_(SF narrow, SF wide) noexcept {
    SF step = wide;
    while (step != SF::NoSyscall) {
        if (step == narrow) return true;
        step = family_below_(step);
    }
    return narrow == SF::NoSyscall;
}
static_assert(is_at_or_below_on_chain_(SF::ReadOnlyState, SF::FileMetadataRead));
static_assert(is_at_or_below_on_chain_(SF::FileMetadataRead, SF::FileMutation));
static_assert(!is_at_or_below_on_chain_(SF::FileMutation, SF::FileMetadataRead));
static_assert(!is_at_or_below_on_chain_(SF::Privilege, SF::FileMetadataRead));

// A wider family lifts each effect of each family below it.  The walk takes
// each pair of enumerators, so a new family cannot lift less unseen.
// Complexity: quadratic in the enumerators, times the depth of the chain.
[[nodiscard]] consteval bool each_family_row_holds_the_rows_below_() noexcept {
    bool is_superset = true;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto higher : std::define_static_array(std::meta::enumerators_of(^^SF))) {
        template for (constexpr auto lower : std::define_static_array(std::meta::enumerators_of(^^SF))) {
            constexpr SF wide = [:higher:];
            constexpr SF narrow = [:lower:];
            if constexpr (is_at_or_below_on_chain_(narrow, wide)) {
                is_superset =
                    is_superset && fe::is_subrow(^^syscall_family_row_t<narrow>, ^^syscall_family_row_t<wide>);
            }
        }
    }
#pragma GCC diagnostic pop
    return is_superset;
}
static_assert(each_family_row_holds_the_rows_below_());

// A family covers each of its calls.
[[nodiscard]] consteval bool every_call_row_in_its_family_row_() noexcept {
    bool is_covered = true;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto en : std::define_static_array(std::meta::enumerators_of(^^SI))) {
        constexpr SI id = [:en:];
        is_covered =
            is_covered && fe::is_subrow(^^syscall_call_row_t<id>, ^^syscall_family_row_t<syscall_family_of_(id)>);
    }
#pragma GCC diagnostic pop
    return is_covered;
}
static_assert(every_call_row_in_its_family_row_());
static_assert(std::is_same_v<syscall_family_row_t<SF::ProcessControl>, IoBlockNondet>);
static_assert(std::is_same_v<syscall_family_row_t<SF::Privilege>, IoBlockNondet>);

// A call and a family are distinct atoms, and two calls are distinct.
static_assert(!std::is_same_v<syscall::per<SI::write>, syscall::per<SI::pwrite>>);
static_assert(!std::is_same_v<syscall::per<SI::mmap>, syscall::family<SF::MemoryMapping>>);
static_assert(syscall::family<SF::ThreadSync>::tier == SF::ThreadSync);

// A value outside the catalog is refused by both atoms.
template <SI Id>
concept per_is_admitted_ = requires { typename syscall::per<Id>; };
template <SF F>
concept family_is_admitted_ = requires { typename syscall::family<F>; };
static_assert(per_is_admitted_<SI::bpf>);
static_assert(!per_is_admitted_<static_cast<SI>(94)>);
static_assert(family_is_admitted_<SF::Privilege>);
static_assert(family_is_admitted_<SF::FileMetadataRead>);
static_assert(!family_is_admitted_<static_cast<SF>(10)>);

// The ordinals that stored keys depend on.
static_assert(std::to_underlying(SI::clock_gettime) == 0);
static_assert(std::to_underlying(SI::bpf) == 41);
static_assert(std::to_underlying(SI::sched_getattr) == 44);
static_assert(std::to_underlying(SI::poll) == 45);
static_assert(std::to_underlying(SI::clock_nanosleep) == 49);
static_assert(std::to_underlying(SI::socketpair) == 50);
static_assert(std::to_underlying(SI::pidfd_open) == 54);
static_assert(std::to_underlying(SI::io_uring_setup) == 55);
static_assert(std::to_underlying(SI::sendfile) == 56);
static_assert(std::to_underlying(SI::copy_file_range) == 57);
static_assert(std::to_underlying(SI::mbind) == 58);
static_assert(std::to_underlying(SI::move_pages) == 59);
static_assert(std::to_underlying(SI::get_mempolicy) == 60);
static_assert(std::to_underlying(SI::set_mempolicy) == 61);
static_assert(std::to_underlying(SI::setsockopt) == 62);
static_assert(std::to_underlying(SI::getsockopt) == 63);
static_assert(std::to_underlying(SI::shutdown) == 64);
static_assert(std::to_underlying(SI::bind) == 65);
static_assert(std::to_underlying(SI::sendto) == 66);
static_assert(std::to_underlying(SI::recvfrom) == 67);
static_assert(std::to_underlying(SI::ioctl) == 68);
static_assert(std::to_underlying(SI::fallocate) == 69);
static_assert(std::to_underlying(SI::fcntl) == 70);
static_assert(std::to_underlying(SI::fstat) == 71);
static_assert(std::to_underlying(SI::ftruncate) == 72);
static_assert(std::to_underlying(SI::linkat) == 73);
static_assert(std::to_underlying(SI::memfd_create) == 74);
static_assert(std::to_underlying(SI::mkdirat) == 75);
static_assert(std::to_underlying(SI::newfstatat) == 76);
static_assert(std::to_underlying(SI::openat2) == 77);
static_assert(std::to_underlying(SI::renameat) == 78);
static_assert(std::to_underlying(SI::renameat2) == 79);
static_assert(std::to_underlying(SI::unlinkat) == 80);
static_assert(std::to_underlying(SI::statx) == 81);
static_assert(std::to_underlying(SI::pipe2) == 82);
static_assert(std::to_underlying(SI::dup3) == 83);
static_assert(std::to_underlying(SI::close_range) == 84);
static_assert(std::to_underlying(SI::getrlimit) == 85);
static_assert(std::to_underlying(SI::fstatfs) == 86);
static_assert(std::to_underlying(SI::membarrier) == 87);
static_assert(std::to_underlying(SI::process_madvise) == 88);
static_assert(std::to_underlying(SI::fchown) == 89);
static_assert(std::to_underlying(SI::fchmod) == 90);
static_assert(std::to_underlying(SI::flock) == 91);
static_assert(std::to_underlying(SI::getrusage) == 92);
static_assert(std::to_underlying(SI::io_uring_enter) == 93);
// The ordinal of a family is frozen too: a new family appends at the next
// free ordinal, and the chain gives its place.
static_assert(std::to_underlying(SF::FileMutation) == 3);
static_assert(std::to_underlying(SF::Privilege) == 8);
static_assert(std::to_underlying(SF::FileMetadataRead) == 9);

}  // namespace fixy::atom::detail::syscall_atom_self_test

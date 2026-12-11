#pragma once

// The words of the file calls: the offset in a file, the permission bits of
// a file, the doors of the open, the close and the query of a descriptor,
// and the context gate CtxAdmitsFs of the file calls.
//
// fixy/os/Fs.h holds the file calls.  A header that only needs these words,
// or only asks for the gate, includes this header and does not pay for the
// parse of Fs.h.  The owner of a descriptor is the Handle of
// fixy/os/Handle.h.
//
// The door file src/fixy/os/Fd.cpp holds the open, the close and the query
// of a descriptor, the read of the type of an opened file, and the generation
// of each number of a descriptor.  It issues the calls with the raw primitive
// of foundation/os/Syscall.h, so this header includes no system header.

#include <fixy/os/GrantKey.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/os/OpenFlags.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::fs {

namespace eff = ::foundation::effects;

// A position in a file: the count of bytes from the start of the file.  The
// representation is the signed 64-bit loff_t of the kernel, so a door gives
// the value to the kernel with no conversion.  The kernel refuses a negative
// offset with einval.
using FileOffset = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::int64_t>;

// The permission bits of a file or a directory that an open or a make
// creates, with the octal values of chmod(2).  The kernel removes the bits of
// the umask of the process from the value.  A named value states the set of
// bits, so no call gives a number that a reader takes for octal and the
// compiler takes for decimal.
enum class FileMode : std::uint32_t {
    owner_read = 0400,
    owner_read_write = 0600,
    owner_all = 0700,
    owner_read_write_others_read = 0644,
    owner_all_others_read_execute = 0755,
};

// The keys of the file calls
//   Each door of a file call takes the key of each system call that it
//   issues (fixy/os/GrantKey.h).  A public door makes the keys from its
//   context, and its gate CtxFitsFileCall names the calls.  The names below
//   are the keys of the doors of this header and of fixy/os/Fs.h.

// The key of the open of a path relative to the current directory (openat).
using PathOpenKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::openat>;

// The key of the read of the type of an opened file (statx).
using TypeReadKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::statx>;

// The key of an open beneath a directory (openat2).
using BeneathOpenKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::openat2>;

// The key of the duplicate of a descriptor (fcntl with F_DUPFD_CLOEXEC).
using DuplicateKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::fcntl>;

// The key of a query of a device through its descriptor (ioctl).
using DeviceQueryKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::ioctl>;

// The keys of an open beneath a directory and of the read of the type of the
// opened file.
using RegularOpenKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::statx>;

// The gate of a file call: the context admits the row of each system call of
// Calls (ContextAdmitsCallSet of fixy/os/GrantKey.h), so a door makes the key
// of each of them from the context.
template <typename Ctx, ::fixy::atom::syscall::SyscallId... Calls>
concept CtxFitsFileCall = eff::IsCtx<Ctx> && ::fixy::ContextAdmitsCallSet<Ctx, Calls...>;

namespace detail {

// Opens path, which a zero ends, relative to the current directory with the
// open flags of foundation/os/OpenFlags.h.  The kernel reads mode, the
// permission bits of a file that the open makes, only when flags holds
// kOpenCreate.  The result is the descriptor, or the error of the kernel.  A
// door class of a Handle is the one caller that keeps the descriptor.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
open_descriptor_(PathOpenKey key, char const* path, int flags, std::uint32_t mode) noexcept;

// Closes descriptor.  The kernel releases the descriptor also when the close
// reports an error, so the caller has no error that it can act on, and the
// door does not report one.
void close_descriptor_(int descriptor) noexcept;

// Gives a second number to the open file of descriptor, which closes when a
// thread of the process starts a program (F_DUPFD_CLOEXEC).  The result is the
// number, or the error of the kernel.  The call can wait, because the growth of
// the table of the numbers of a process with threads waits for each reader of
// the old table.  The duplicate of fixy/os/Handle.h and the split of a stream
// socket into its halves (fixy/os/Socket.h) are the callers.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno> duplicate_descriptor_(DuplicateKey key,
                                                                                             int descriptor) noexcept;

// Sends the ioctl request to descriptor, with the address argument
// of the memory that the request reads or writes.  The door is only for a
// request that the kernel answers at once, such as a query of the
// capabilities of a device, because the primitive tells ThreadSanitizer of
// no wait for an ioctl (the sanitizers of foundation/os/Syscall.h).
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
query_descriptor_(DeviceQueryKey key, int descriptor, std::uint64_t request, void* argument) noexcept;

// Generation of a descriptor
//   Each number of a descriptor below descriptor_generation_slots has a
//   generation: a count that a Handle of fixy/os/Handle.h advances after the
//   open that gives it the number, and before the close or the release that
//   ends its ownership.  A move of a Handle keeps the generation.  The borrow
//   of a Handle and a ForeignSocketRef of fixy/os/Socket.h keep the
//   generation of their number in a DescriptorStamp (the stamp of a
//   descriptor below), and each door compares it with the generation now, so
//   a borrow that outlives its Handle fails closed.  The table is in the door file
//   src/fixy/os/Fd.cpp, and one table serves the process
//   (CRUCIBLE_PROCESS_WIDE of foundation/Platform.h), as one table of
//   descriptors does in the kernel.
//
// The count of the numbers that have a generation: 2^20, the default of
// fs.nr_open, past which the kernel gives no number.  A number at or past it
// has no generation, so a ref of it is never current.
inline constexpr std::size_t descriptor_generation_slots = std::size_t{1} << 20;

// True when the number of descriptor has a generation and it is generation.
[[nodiscard]] bool is_descriptor_generation_(int descriptor, std::uint32_t generation) noexcept;

// The number of descriptor when is_descriptor_generation_ is true, or -1.
// The check and the choice are in the door file, so a door that takes a borrow
// holds one call in place of them.
[[nodiscard]] int current_descriptor_(int descriptor, std::uint32_t generation) noexcept;

// Advances the generation of the number of descriptor.  A negative number and
// a number with no generation change nothing.
void advance_descriptor_generation_(int descriptor) noexcept;

// Ends the ownership of descriptor: the generation of its number advances
// first, while the owner still holds the number, and then the descriptor
// closes.  The order keeps an open of another thread, which can take the
// number after the close, from a generation of the old one.
void close_owned_descriptor_(int descriptor) noexcept;

// The door that makes an opened descriptor (below).
struct OpenedDescriptorDoor;

}  // namespace detail

// Stamp of a descriptor
//   A DescriptorStamp is the number of a descriptor and the generation of the
//   number when a door read it.  The borrow of a Handle (fixy/os/Handle.h)
//   and a ForeignSocketRef (fixy/os/Socket.h) each hold one by value, and no
//   address of a Handle.  A Handle advances the generation at its close and
//   at its release to an ABI, so a stamp of a closed Handle is not current
//   (is_current), and a door gives ebadf for it and makes no call on the
//   number.  So a borrow that outlives its Handle, a borrow of a Handle that
//   a move assignment closed, and a number that the kernel gave to a later
//   open all fail closed.  A move of a Handle keeps the generation, so a
//   stamp of a Handle that moved stays current while the descriptor is open.
//
//   Both borrows stay on one thread (HandleRef and ForeignSocketRef), and so
//   does the Handle, so a door that checks a stamp and then makes its call has
//   no close of the Handle between the two.  A Handle goes to another thread
//   only through the transit of fixy/os/Handle.h, which advances the generation
//   on the first thread before the move.  A table of another thread holds a
//   Handle of its own from mint_duplicate of fixy/os/Handle.h, and no borrow.
//
//   One route stays open.  A C library that closes a number that a Handle owns
//   changes no generation, so a later open of the number by the C library keeps
//   each stamp current.
class DescriptorStamp final {
    // The number of the descriptor, or -1 for the empty stamp.
    int number_ = -1;
    // The generation of the number when a door read it.
    std::uint32_t generation_ = 0;
    // No copy of bytes builds a stamp, so none builds a borrow that holds one
    // (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr DescriptorStamp(int number, std::uint32_t generation) noexcept
        : number_{number}, generation_{generation} {}

public:
    // The empty stamp, which names no descriptor.
    constexpr DescriptorStamp() noexcept = default;

    // The stamp of descriptor with the generation of its number now.  A
    // negative number gives the empty stamp and reads no generation.  The body
    // is in the door file, so a borrow of a Handle is one call.
    // Complexity: one acquire load.
    [[nodiscard]] static DescriptorStamp read_now(int descriptor) noexcept;

    // False for the empty stamp.  A stamp that is open can still be stale.
    [[nodiscard]] constexpr bool is_open() const noexcept { return number_ >= 0; }

    // True when the number has a generation and it is the generation of the
    // stamp: no Handle opened, closed or released the number since the read.
    // False for the empty stamp.  Complexity: one acquire load.
    [[nodiscard]] bool is_current() const noexcept { return detail::is_descriptor_generation_(number_, generation_); }

    // The number of a current stamp, or -1, so a door that gets it gives
    // ebadf and makes no system call.  Complexity: one acquire load.
    [[nodiscard]] int current_number() const noexcept { return detail::current_descriptor_(number_, generation_); }

    // The number with no check of the generation, for a constant evaluation
    // and for an identity that names a socket only while it is open.
    [[nodiscard]] constexpr int number() const noexcept { return number_; }

    // Two stamps are equal when they hold one number of one generation.
    [[nodiscard]] friend constexpr bool operator==(DescriptorStamp left, DescriptorStamp right) noexcept {
        return left.number_ == right.number_ && left.generation_ == right.generation_;
    }
};

// The type of the file of an opened number, and how the base knows it (the
// opened descriptor below).
enum class OpenedType : std::uint8_t {
    // The call that gave the number gives no file of another kind: a socket, an
    // event of perf_event_open, a memory file, or an open with O_DIRECTORY.
    of_call,
    // A regular file.  The door of the open reads the type, unless the flags
    // of the open make the file.
    regular_file,
    // A character device.  The door of the open reads the type.
    character_device,
    // A regular file with fs-verity.  The door of the open reads the type and
    // the attribute of verity in one status read (the file with fs-verity of
    // fixy/os/Fs.h).
    verity_file,
};

// An open with Flags makes its file, so the file is a regular file that no
// other open made: O_CREAT with O_EXCL, or O_TMPFILE.
template <int Flags>
concept MakesItsFile = (Flags & (::foundation::os::kOpenCreate | ::foundation::os::kOpenExclusive))
                        == (::foundation::os::kOpenCreate | ::foundation::os::kOpenExclusive)
                    || (Flags & ::foundation::os::kOpenTemporary) == ::foundation::os::kOpenTemporary;

// Opened descriptor
//   An OpenedDescriptor is the number that an open gave to the base, with the
//   type of its file, Type.  The private constructor of a Handle takes one
//   with the type of its kind (opened_type_of of fixy/os/Handle.h), so the
//   kind of a Handle states the type of its file.  The value moves and does
//   not copy, so no two Handles take one number.
//   detail::OpenedDescriptorDoor is the one friend that makes one.
//
//   The number is below the slots of the generations, so each number that a
//   Handle owns has a generation.  A number at or past them, which a host with
//   a raised fs.nr_open and a raised limit of open files can give, has no
//   generation: the door of an open closes it and gives emfile
//   (admit_opened_number_).
//
//   A path can name each type of file: a regular file, a directory, a device,
//   a FIFO or a socket.  On a kernel with OPENAT2_REGULAR (7.2), the open of a
//   regular file asks the kernel for a regular file, and the kernel refuses
//   each other type with eftype in the open (admit_regular_by_open_).  So the
//   open of a FIFO with no peer does not wait, and the open of a device runs
//   no driver.  On an older kernel, the door reads the type of the opened file
//   after the open (admit_regular_file_), and it closes a file of another
//   type and gives eftype.  The open itself comes before that read, so the
//   open of a FIFO with no peer waits for its peer, and the open of a device
//   runs its driver.  The read asks for the type alone, and it asks no server
//   of a network file system.  The type of a file never changes, so the
//   answer stays true for the life of the Handle.
template <OpenedType Type>
class OpenedDescriptor final {
    int number_ = -1;

    explicit constexpr OpenedDescriptor(int number) noexcept : number_{number} {}

    friend struct detail::OpenedDescriptorDoor;

public:
    OpenedDescriptor(OpenedDescriptor const&) =
        delete("an opened number has one owner: a copy gives it to two Handles");
    OpenedDescriptor&
    operator=(OpenedDescriptor const&) = delete("an opened number has one owner: a copy gives it to two Handles");

    // A move takes the number, and the source holds -1.
    constexpr OpenedDescriptor(OpenedDescriptor&& other) noexcept : number_{other.number_} { other.number_ = -1; }
    OpenedDescriptor& operator=(OpenedDescriptor&&) = delete("a Handle takes an opened number one time");
    ~OpenedDescriptor() = default;

    // The number, for the constructor of a Handle.
    [[nodiscard]] constexpr int number() const noexcept { return number_; }
};

namespace detail {

// The number of the result of an open when it has a generation.  A number
// with no generation is closed, and the result is emfile (the opened
// descriptor).  The error of the open stays.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
admit_opened_number_(::foundation::core::Result<int, ::foundation::os::Errno> opened) noexcept;

// The number of admit_opened_number_ when its file is a regular file.  A file
// of another type is closed, and the result is eftype (the opened
// descriptor).  An error of the type read closes the file and is the result.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
admit_regular_file_(TypeReadKey key, ::foundation::core::Result<int, ::foundation::os::Errno> opened) noexcept;

// The number of admit_opened_number_ of an open whose call held
// OPENAT2_REGULAR.  The kernel opened a regular file or refused, so the door
// reads no type (the opened descriptor).
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
admit_regular_by_open_(::foundation::core::Result<int, ::foundation::os::Errno> opened) noexcept;

// The number of admit_opened_number_ when its file is a character device, with
// the refusals of admit_regular_file_.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
admit_character_device_(TypeReadKey key, ::foundation::core::Result<int, ::foundation::os::Errno> opened) noexcept;

// The number of admit_opened_number_ when its file is a regular file with
// fs-verity, from one status read of the type and of the attributes.  A file
// of another type gives eftype, a file system that has no fs-verity gives
// eopnotsupp, and a file with no fs-verity on a file system that has it gives
// enodata.  Each refusal and each error of the read closes the number.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
admit_verity_file_(TypeReadKey key, ::foundation::core::Result<int, ::foundation::os::Errno> opened) noexcept;

}  // namespace detail

class CheckedRegularOpen;

namespace detail {

struct OpenedDescriptorDoor;

// Opens path beneath the directory of the descriptor directory with the open
// flags flags, which make no file, and checks that the file is a regular
// file (the opened descriptor).  A kernel with OPENAT2_REGULAR checks in the
// open, and an older kernel gets the read of the type after the open.  The
// release comes from the start-up check of foundation/os/KernelFloor.h.  The
// door is in fixy/os/Fs.cpp, beside the other opens beneath a directory.
[[nodiscard]] CheckedRegularOpen open_regular_beneath_(RegularOpenKeys keys, int directory, char const* path, int flags,
                                                       std::uint32_t mode) noexcept;

}  // namespace detail

// The result of open_regular_beneath_: the number of a regular file, or the
// error of the open or of the check.  Only open_regular_beneath_ makes one, so
// a number in it is a regular file, and the door admits it with no read.
class CheckedRegularOpen final {
public:
    CheckedRegularOpen(CheckedRegularOpen const&) = delete("a checked open holds one number: a copy gives it to two "
                                                           "Handles");
    CheckedRegularOpen& operator=(CheckedRegularOpen const&) = delete("a checked open holds one number");
    // The move and the end are user-provided, so no copy of bytes builds a
    // checked open with no call of open_regular_beneath_.
    CheckedRegularOpen(CheckedRegularOpen&& other) noexcept : opened_{other.opened_} {}
    CheckedRegularOpen& operator=(CheckedRegularOpen&&) = delete("a door takes a checked open one time");
    ~CheckedRegularOpen() {}

private:
    friend CheckedRegularOpen detail::open_regular_beneath_(RegularOpenKeys, int, char const*, int,
                                                            std::uint32_t) noexcept;
    friend struct detail::OpenedDescriptorDoor;

    explicit CheckedRegularOpen(::foundation::core::Result<int, ::foundation::os::Errno> opened) noexcept
        : opened_{opened} {}

    ::foundation::core::Result<int, ::foundation::os::Errno> opened_{
        ::foundation::core::err(::foundation::os::Errno::ebadf)};
};

namespace detail {

// The door that makes an opened descriptor.  No object of it exists.
struct OpenedDescriptorDoor final : ::foundation::NoObject<OpenedDescriptorDoor> {
    // The number descriptor that an open gave, when it is below Slots.  A
    // number at or past Slots is closed, and the result is emfile (the opened
    // descriptor).  The limit is a parameter, so a test can give a low limit to
    // a real open.
    template <std::size_t Slots>
    [[nodiscard]] static ::foundation::core::Result<int, ::foundation::os::Errno> admit_below(int descriptor) noexcept {
        if (static_cast<std::size_t>(descriptor) >= Slots) {
            close_descriptor_(descriptor);
            return ::foundation::core::err(::foundation::os::Errno::emfile);
        }
        return descriptor;
    }

    // Gives make(opened descriptor) for the result of an open, or the error of
    // the open, or the refusal of the number or of its file (the opened
    // descriptor).  A door of an open gives the opened descriptor to the
    // constructor of a Handle in make.  The checks and the close of a refused
    // number are one call in the door file, whose result is in registers, so
    // each open holds that call and the body of make.  This form is for a
    // number whose call gives no file of another kind, so it reads no type.
    template <OpenedType Type, class Make>
        requires(Type == OpenedType::of_call)
    [[nodiscard]] static auto admit(::foundation::core::Result<int, ::foundation::os::Errno> opened,
                                    Make make) noexcept {
        return admit_opened_number_(opened).map([&make](int descriptor) noexcept {
            return ::foundation::linear::call_lent(make, OpenedDescriptor<Type>{descriptor});
        });
    }

    // The admit above for a regular file or a character device: the door reads
    // the type of the opened file with the key of the type read.
    template <OpenedType Type, class Make>
        requires(Type != OpenedType::of_call)
    [[nodiscard]] static auto admit(TypeReadKey key, ::foundation::core::Result<int, ::foundation::os::Errno> opened,
                                    Make make) noexcept {
        return checked_<Type>(key, opened).map([&make](int descriptor) noexcept {
            return ::foundation::linear::call_lent(make, OpenedDescriptor<Type>{descriptor});
        });
    }

    // Gives make(opened descriptor) for the result of an open with Flags,
    // which makes its regular file, so the door reads no type.
    template <int Flags, class Make>
        requires MakesItsFile<Flags>
    [[nodiscard]] static auto admit_new_file(::foundation::core::Result<int, ::foundation::os::Errno> opened,
                                             Make make) noexcept {
        return admit_opened_number_(opened).map([&make](int descriptor) noexcept {
            return ::foundation::linear::call_lent(make, OpenedDescriptor<OpenedType::regular_file>{descriptor});
        });
    }

    // Gives make(opened descriptor) for an open whose type the open checked
    // (CheckedRegularOpen), so the door reads no type again.
    template <class Make>
    [[nodiscard]] static auto admit_checked_regular(CheckedRegularOpen&& opened, Make make) noexcept {
        CheckedRegularOpen held{std::move(opened)};
        return std::move(held.opened_).map([&make](int descriptor) noexcept {
            return ::foundation::linear::call_lent(make, OpenedDescriptor<OpenedType::regular_file>{descriptor});
        });
    }

    // Gives make(opened descriptor) for the second number of an open file whose
    // type Type a Handle states, so the door reads no type.
    template <OpenedType Type, class Make>
    [[nodiscard]] static auto admit_duplicate(::foundation::core::Result<int, ::foundation::os::Errno> duplicated,
                                              Make make) noexcept {
        return admit_opened_number_(duplicated).map([&make](int descriptor) noexcept {
            return ::foundation::linear::call_lent(make, OpenedDescriptor<Type>{descriptor});
        });
    }

private:
    // The number of an open whose file has the type Type, or the refusal.  A
    // type with no arm does not compile.
    template <OpenedType Type>
    [[nodiscard]] static ::foundation::core::Result<int, ::foundation::os::Errno>
    checked_(TypeReadKey key, ::foundation::core::Result<int, ::foundation::os::Errno> opened) noexcept {
        if constexpr (Type == OpenedType::regular_file) {
            return admit_regular_file_(key, opened);
        } else if constexpr (Type == OpenedType::verity_file) {
            return admit_verity_file_(key, opened);
        } else {
            static_assert(Type == OpenedType::character_device,
                          "OpenedDescriptorDoor::admit: the type has no check.  Give it an arm that reads it.");
            return admit_character_device_(key, opened);
        }
    }
};

}  // namespace detail

}  // namespace fixy::fs

namespace fixy::fs {

// Each file call of fixy/os/Fs.h can park the caller until the disk
// answers, so the context must admit IO and Block.  This is the gate of
// the calls there that take no atom pack.
template <typename Ctx>
concept CtxAdmitsFs = eff::CtxOwnsAllOf<Ctx, eff::Effect::IO, eff::Effect::Block>;

}  // namespace fixy::fs

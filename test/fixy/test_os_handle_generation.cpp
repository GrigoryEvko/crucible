// A borrow of a descriptor fails closed after its Handle closes the descriptor.
//
// A borrow holds the number of its descriptor and the generation of the
// number (the stamp of a descriptor of fixy/os/Fd.h), and no address of its
// Handle.  Each case keeps a borrow past the close of its descriptor, and each
// door through the borrow gives ebadf.
//
// The rule view-escape refuses a borrow of a frame that outlives its Handle at
// compile time.  The fixture neg_os_handle_ref_kept_by_a_helper_past_its_end
// holds a table that keeps such a borrow.  So the first case keeps a ref by
// value of a socket (share_socket of fixy/os/Socket.h), which holds the stamp
// and is no borrow of a frame.  The rule does not follow such a ref, as it does
// not follow a number that crosses a C ABI or a channel.  A later open of a file
// takes the number again.  The rule also refuses a read of a borrow after an
// assignment of its Handle, so these cases read it in an opt-out region of the
// class PROBE:
//   - a move assignment over the Handle of the borrow
//   - the end of a Box that holds the Handle
//   - a close of the Handle and a new open into the same Handle, which takes
//     the number again
// A borrow taken before a move of its Handle stays open, because the move
// keeps the generation.  The last case gives a low limit of the slots of the
// generations to a real open: the door closes the number and gives emfile.
//
// The files are files with no name under /tmp, so the test leaves no file.

#include "../scratch_dir.h"
#include <fixy/Core.h>
#include <fixy/os/Fd.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Socket.h>
#include <foundation/Quarantine.h>
#include <foundation/os/ProcessPath.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {

using foundation::os::Errno;

using IoBlockCtx =
    eff::Ctx<eff::Test,
             eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

using FileRef = fs::FileRef<fs::temporary_file_rights>;
using TcpSocket = fixy::net::SocketHandle<fixy::net::socket_kind::TcpStream>;
using SharedTcp = fixy::net::ForeignSocketRef<fixy::net::socket_kind::TcpStream, fixy::net::socket_rights>;

// A file with no name under the directory, or an empty handle when the open
// failed.
[[nodiscard]] fs::TemporaryFile temporary_file(IoBlockCtx const& ctx, fs::DirectoryHandle const& directory) {
    return fs::mint_temporary_file_at(ctx, directory.ref())
        .match([](fixy::Linear<fs::TemporaryFile> opened) -> fs::TemporaryFile { return std::move(opened).consume(); },
               [](Errno) -> fs::TemporaryFile { return fs::TemporaryFile{}; });
}

// A TCP socket, or an empty handle when the open failed.
[[nodiscard]] TcpSocket tcp_socket(IoBlockCtx const& ctx) {
    return fixy::net::mint_socket<fixy::net::socket_kind::TcpStream>(ctx).match(
        [](fixy::Linear<TcpSocket> opened) -> TcpSocket { return std::move(opened).consume(); },
        [](Errno) -> TcpSocket { return TcpSocket{}; });
}

// True when result holds the error expected.
template <typename T>
[[nodiscard]] bool refuses_with(fixy::Result<T, Errno> const& result, Errno expected) {
    return result.err().value_or(Errno{}) == expected;
}

// The size of the file of a Handle, or -1 when the read of the size failed.
[[nodiscard]] std::int64_t size_of(IoBlockCtx const& ctx, fs::TemporaryFile const& file) {
    return fs::file_size(ctx, file.ref()).value_or(fs::FileOffset{-1}).raw();
}

// Reports the case and the door that answered through a borrow of a closed
// descriptor.
[[nodiscard]] int answered(fixy::TextView route, fixy::TextView door) {
    fixy::report(fixy::Sink::Err, "a borrow after {} answered {}\n", route, door);
    return 1;
}

// Each door of a file refuses the borrow: is_open, read_full, write_full and
// file_size.
[[nodiscard]] int refuses_each_door(IoBlockCtx const& ctx, FileRef const& borrow, fixy::TextView route) {
    if (borrow.is_open()) return answered(route, "is_open");
    fixy::HeapArray<std::byte> buffer = fixy::mint_heap_array(
        eff::testing::test().alloc, fixy::HeapCount<std::byte>::constant<std::size_t{4}>(), std::byte{0});
    [[maybe_unused]] auto [is_refused, returned] =
        fixy::with_mut(std::move(buffer), [&ctx, &borrow](auto run) noexcept {
            return refuses_with(fs::read_full(ctx, borrow, std::move(run)), Errno::ebadf);
        });
    if (!is_refused) return answered(route, "read_full");
    if (!refuses_with(fs::write_full(ctx, borrow, fixy::TextView{"text"}), Errno::ebadf)) {
        return answered(route, "write_full");
    }
    if (!refuses_with(fs::file_size(ctx, borrow), Errno::ebadf)) return answered(route, "file_size");
    return 0;
}

// A ref by value of a socket that a table keeps outlives the Handle of the
// socket.  The close of the Handle advances the generation of the number, so
// the ref is not current after it.  The kernel gives the lowest free number to
// the next open, so a later file takes the number of the socket.  Each door of
// the ref gives ebadf and makes no call on the file, where a call gives enotsock.
[[nodiscard]] int kept_ref_refuses(IoBlockCtx const& ctx, fs::DirectoryHandle const& directory) {
    fixy::TextView const route{"the end of its Handle"};
    SharedTcp kept{};
    {
        TcpSocket const socket = tcp_socket(ctx);
        if (!socket.is_open()) return answered(route, "nothing: the open of a socket failed");
        kept = fixy::net::share_socket(socket.ref());
        if (!kept.is_current()) return answered(route, "nothing: the ref of an open socket is not current");
    }
    if (kept.is_current()) return answered(route, "is_current");
    fs::TemporaryFile const later = temporary_file(ctx, directory);
    if (!later.is_open()) return answered(route, "nothing: the open of a file under /tmp failed");
    if (!refuses_with(fixy::net::set_tcp_congestion(ctx, kept, "reno"), Errno::ebadf)) {
        return answered(route, "set_tcp_congestion on the file that took the number");
    }
    if (!refuses_with(fixy::net::read_tcp_congestion(ctx, kept), Errno::ebadf)) {
        return answered(route, "read_tcp_congestion on the file that took the number");
    }
    return 0;
}

// A move assignment closes the descriptor of the borrow and gives the Handle
// another descriptor.  The borrow writes no byte into the file of the new
// descriptor.
[[nodiscard]] int move_assignment_refuses(IoBlockCtx const& ctx, fs::DirectoryHandle const& directory) {
    fixy::TextView const route{"a move assignment over its Handle"};
    fs::TemporaryFile target = temporary_file(ctx, directory);
    fs::TemporaryFile other = temporary_file(ctx, directory);
    if (!target.is_open() || !other.is_open()) return answered(route, "nothing: an open under /tmp failed");
    FileRef const borrow = target.ref();
    target = std::move(other);
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[move-assignment-refuses](stale-borrow): a borrow from before the end of the descriptor reads its stale generation")
    if (!refuses_with(fs::write_full(ctx, borrow, fixy::TextView{"x"}), Errno::ebadf)) {
        return answered(route, "write_full");
    }
    if (size_of(ctx, target) != 0) return answered(route, "write_full into the file of the new descriptor");
    return refuses_each_door(ctx, borrow, route);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// The end of a Box ends the Handle that it holds.  The borrow reads no byte of
// the freed Handle.
[[nodiscard]] int box_end_refuses(IoBlockCtx const& ctx, fs::DirectoryHandle const& directory) {
    fixy::TextView const route{"the end of the Box of its Handle"};
    eff::Alloc const alloc = eff::testing::test().alloc;
    fixy::Box<fs::TemporaryFile> owner = fixy::mint_box<fs::TemporaryFile>(alloc, temporary_file(ctx, directory));
    bool const is_open =
        ::foundation::core::with_view(owner, [](fs::TemporaryFile const& file) noexcept { return file.is_open(); });
    if (!is_open) return answered(route, "nothing: the open of a file under /tmp failed");
    FileRef const borrow = owner->ref();
    owner = fixy::mint_box<fs::TemporaryFile>(alloc, temporary_file(ctx, directory));
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[box-end-refuses](stale-borrow): a borrow from before the end of the descriptor reads its stale generation")
    return refuses_each_door(ctx, borrow, route);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// A close of the Handle and a new open into the same Handle: the kernel gives
// the lowest free number, so the new open takes the number of the borrow
// again.  The borrow writes no byte into the new file.
[[nodiscard]] int reused_number_refuses(IoBlockCtx const& ctx, fs::DirectoryHandle const& directory) {
    fixy::TextView const route{"a close and an open that takes the number again"};
    fs::TemporaryFile slot = temporary_file(ctx, directory);
    if (!slot.is_open()) return answered(route, "nothing: the open of a file under /tmp failed");
    FileRef const borrow = slot.ref();
    slot = fs::TemporaryFile{};
    slot = temporary_file(ctx, directory);
    if (!slot.is_open()) return answered(route, "nothing: the second open of a file under /tmp failed");
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[reused-number-refuses](stale-borrow): a borrow from before the end of the descriptor reads its stale generation")
    if (!refuses_with(fs::write_full(ctx, borrow, fixy::TextView{"x"}), Errno::ebadf)) {
        return answered(route, "write_full");
    }
    if (size_of(ctx, slot) != 0) return answered(route, "write_full into the file that took the number");
    return refuses_each_door(ctx, borrow, route);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// A move of the Handle keeps the generation, so a borrow taken before the move
// stays open and writes into the file of the moved Handle.
[[nodiscard]] int borrow_before_move_stays_open(IoBlockCtx const& ctx, fs::DirectoryHandle const& directory) {
    fs::TemporaryFile first = temporary_file(ctx, directory);
    if (!first.is_open()) return answered("a move of its Handle", "nothing: the open of a file under /tmp failed");
    FileRef const borrow = first.ref();
    fs::TemporaryFile const moved = std::move(first);
    bool const is_written = borrow.is_open() && fs::write_full(ctx, borrow, fixy::TextView{"x"}).is_ok();
    if (!is_written || size_of(ctx, moved) != 1) {
        fixy::report(fixy::Sink::Err, "a borrow taken before a move of its Handle did not write its file\n");
        return 1;
    }
    return 0;
}

// The door of an open refuses a number at or past the slots of the
// generations: it closes the number and gives emfile.  A real number of the
// test is at or past 3, the number after the three standard streams, so a
// limit of 3 refuses it.  The next open takes the number again, which shows
// the close.  An error of the open passes through the door.
[[nodiscard]] int number_past_the_slots_refuses(IoBlockCtx const& ctx) {
    namespace detail = fixy::fs::detail;
    namespace os = foundation::os;
    namespace sc = fixy::atom::syscall;
    auto const keys = fixy::mint_grant_keys<sc::SyscallId::statx>(ctx);
    eff::IO const io = eff::extract_bare_from_ctx<eff::Effect::IO>(ctx);
    eff::Block const block = eff::extract_bare_from_ctx<eff::Effect::Block>(ctx);
    os::RootSet const set = fs::mint_test_root_set(ctx, fs::RootPlan{});
    os::RootSetRef const roots = set.ref();
    auto const open_null = [io, block, &roots] {
        return os::open_named(io, block, roots, os::NamedFile::null_device)
            .map([](os::OpenNumber opened) noexcept { return opened.raw(); })
            .value_or(-1);
    };
    int const number = open_null();
    if (number < 3) {
        fixy::report(fixy::Sink::Err, "the open of /dev/null gave no number at or past 3\n");
        return 1;
    }
    if (!refuses_with(detail::OpenedDescriptorDoor::admit_below<3>(number), Errno::emfile)) {
        fixy::report(fixy::Sink::Err, "the door of an open admitted a number past its limit\n");
        return 1;
    }
    int const again = open_null();
    if (again >= 0) detail::close_descriptor_(again);
    if (again != number) {
        fixy::report(fixy::Sink::Err, "the door of an open kept a number past its limit open\n");
        return 1;
    }
    fixy::Result<int, Errno> const refused{fixy::err(Errno::eacces)};
    auto const passed = detail::OpenedDescriptorDoor::admit<fs::OpenedType::regular_file>(
        keys.key<sc::SyscallId::statx>(), refused,
        [](fs::OpenedDescriptor<fs::OpenedType::regular_file> opened) noexcept { return std::move(opened).take(); });
    if (!refuses_with(passed, Errno::eacces)) {
        fixy::report(fixy::Sink::Err, "the door of an open changed the error of the open\n");
        return 1;
    }
    return 0;
}

}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    auto opened = ::crucible::test::open_planned_root<fs::directory_rights>(ctx, fixy::absolute_path("/tmp"));
    if (opened.is_err()) {
        fixy::report(fixy::Sink::Err, "the open of /tmp failed\n");
        return 1;
    }
    fs::DirectoryHandle const directory = std::move(opened).expect("/tmp opened");
    if (int const rc = kept_ref_refuses(ctx, directory); rc != 0) return rc;
    if (int const rc = move_assignment_refuses(ctx, directory); rc != 0) return rc;
    if (int const rc = box_end_refuses(ctx, directory); rc != 0) return rc;
    if (int const rc = reused_number_refuses(ctx, directory); rc != 0) return rc;
    if (int const rc = borrow_before_move_stays_open(ctx, directory); rc != 0) return rc;
    if (int const rc = number_past_the_slots_refuses(ctx); rc != 0) return rc;
    return 0;
}

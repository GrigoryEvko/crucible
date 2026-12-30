// A handle that no child of a fork keeps (fixy/os/UnsharedHandle.h), on the ends of a socket pair of the local domain.
//
// A peer finds the end of a stream when the last number of the other end closes.  So the peer shows whether a living
// child keeps a number.  Each case with a living child waits until the child tells that it runs, and the child stays
// until the test tells it to end.

#include <fixy/os/UnsharedHandle.h>

#include "copy_fork.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Handle.h>
#include <fixy/os/Process.h>
#include <fixy/os/Socket.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
namespace net = ::fixy::net;
using ::crucible::test::CopyFork;
using ::foundation::os::Errno;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

using UnixSocket = net::SocketHandle<net::socket_kind::UnixStream>;
using Ends = ::fixy::Record<UnixSocket, UnixSocket>;
using UnsharedSocket = ::fixy::os::UnsharedHandle<UnixSocket>;

[[nodiscard]] Ends open_pair() {
    auto [first, second] =
        net::mint_socket_pair<net::socket_kind::UnixStream>(kTest).expect("the kernel gives a socket pair");
    return Ends{std::move(first).consume(), std::move(second).consume()};
}

[[nodiscard]] UnsharedSocket hold(UnixSocket socket) {
    return ::fixy::os::mint_unshared_handle(kTest, std::move(socket)).expect("the table has a free cell");
}

template <::fixy::os::RightSet Rights>
[[nodiscard]] bool writes_one(net::SocketRef<net::socket_kind::UnixStream, Rights> borrow) noexcept {
    return ::fixy::fs::write_full(kTest, borrow, ::fixy::TextView{"1"}).is_ok();
}

// True when the borrow gives one byte, and false at the end of the stream.  The call waits for one of the two.
template <::fixy::os::RightSet Rights>
[[nodiscard]] bool reads_one(net::SocketRef<net::socket_kind::UnixStream, Rights> borrow) noexcept {
    auto const [count, unused] = ::fixy::build_fixed_array<std::byte, 1>(
        [borrow](auto run) noexcept { return ::fixy::fs::read_full(kTest, borrow, std::move(run)).value_or(0); });
    static_cast<void>(unused);
    return count == 1;
}

// True when a receive that does not wait finds the end of the stream.  A stream with a living end gives eagain.
template <::fixy::os::RightSet Rights>
[[nodiscard]] bool finds_the_end_now(net::SocketRef<net::socket_kind::UnixStream, Rights> borrow) noexcept {
    auto const [is_end, unused] = ::fixy::build_fixed_array<std::byte, 1>([borrow](auto run) noexcept {
        auto const received = net::receive_bytes(kTest, borrow, std::move(run));
        return received.match([](auto const& part) noexcept { return part.size() == 0; },
                              [](Errno) noexcept { return false; });
    });
    static_cast<void>(unused);
    return is_end;
}

template <class Value>
[[nodiscard]] bool gives_ebadf(::fixy::Result<Value, Errno> const& given) noexcept {
    return given.is_err_and([](Errno error) noexcept { return error == Errno::ebadf; });
}

void require_clean_end(fp::Child child) {
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (!report.is_exit_with(0)) {
        ::fixy::report(::fixy::Sink::Err, "the child wrote: {}\n", report.output());
        ::fixy::fatal("a child of the test found a failure");
    }
}

// Starts a child that writes one byte into its end of a pair, and lives until the test writes one byte or ends.  The end
// of the test is an unshared handle, so the child keeps no number of it, and the child ends when the test does.
[[nodiscard]] fp::Child start_waiting_child(UnixSocket const& child_end) {
    auto live_until_the_word = [&child_end]() noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, writes_one(child_end.ref()));
        static_cast<void>(reads_one(child_end.ref()));
    };
    return fp::spawn_child(kTest, live_until_the_word).expect("the test starts a child");
}

// Ends owner, whose number holds the other end of peer, while a child of the process lives.  Gives true when the peer
// finds the end of the stream at once.
template <class Owner>
[[nodiscard]] bool ends_beside_a_child(Owner owner, UnixSocket const& peer) {
    auto [test_end, child_end] = open_pair();
    UnsharedSocket const parent_end = hold(std::move(test_end));
    fp::Child child = start_waiting_child(child_end);
    CRUCIBLE_TEST_ASSERT(kTest, reads_one(parent_end.ref()) && "the child runs");
    CRUCIBLE_TEST_ASSERT(kTest, !finds_the_end_now(peer.ref()));
    { Owner const ended = std::move(owner); }
    bool const is_ended = finds_the_end_now(peer.ref());
    CRUCIBLE_TEST_ASSERT(kTest, writes_one(parent_end.ref()));
    require_clean_end(std::move(child));
    CRUCIBLE_TEST_ASSERT(kTest, finds_the_end_now(peer.ref()));
    return is_ended;
}

// The end of an unshared handle ends the open file while a child lives.  The end of a handle does not, which is the
// control.
void test_a_living_child_keeps_no_number() {
    {
        auto [mine, peer] = open_pair();
        CRUCIBLE_TEST_ASSERT(kTest, ends_beside_a_child(hold(std::move(mine)), peer));
    }
    {
        auto [mine, peer] = open_pair();
        CRUCIBLE_TEST_ASSERT(kTest, !ends_beside_a_child(std::move(mine), peer));
    }
    ::fixy::check::pass(kTest, "  test_a_living_child_keeps_no_number: PASSED\n");
}

// The copy of a child gives the borrow of an empty handle.  Its end closes no number that the child opened later, and
// the owner of the parent still works.
void test_the_copy_of_a_child_acts_on_nothing() {
    auto [mine, peer] = open_pair();
    UnsharedSocket owner = hold(std::move(mine));
    CRUCIBLE_TEST_ASSERT(kTest, owner.is_of_this_process());
    CopyFork const forked = CopyFork::here();
    if (forked.is_child()) {
        CRUCIBLE_TEST_ASSERT(kTest, !owner.is_of_this_process());
        CRUCIBLE_TEST_ASSERT(kTest, gives_ebadf(::fixy::fs::write_full(kTest, owner.ref(), ::fixy::TextView{"1"})));
        // The fork closed the number of the owner, so one of the two ends can get it.
        auto const [first, second] = open_pair();
        { UnsharedSocket const ended = std::move(owner); }
        CRUCIBLE_TEST_ASSERT(kTest, writes_one(first.ref()) && reads_one(second.ref()));
        return CopyFork::end_child<void>();
    }
    CRUCIBLE_TEST_ASSERT(kTest, forked.has_child_ended_well());
    CRUCIBLE_TEST_ASSERT(kTest, owner.is_of_this_process() && writes_one(owner.ref()) && reads_one(peer.ref()));
    ::fixy::check::pass(kTest, "  test_the_copy_of_a_child_acts_on_nothing: PASSED\n");
}

// A child of a child closes no number that its parent opened after the first fork.
void test_a_child_of_a_child_keeps_the_later_numbers() {
    auto [mine, peer] = open_pair();
    UnsharedSocket const owner = hold(std::move(mine));
    require_clean_end(fp::spawn_child(kTest, []() noexcept {
                          auto const [first, second] = open_pair();
                          require_clean_end(fp::spawn_child(kTest, [&first, &second]() noexcept {
                                                CRUCIBLE_TEST_ASSERT(kTest, writes_one(first.ref()));
                                                CRUCIBLE_TEST_ASSERT(kTest, reads_one(second.ref()));
                                            }).expect("the child starts a child"));
                      }).expect("the test starts a child"));
    CRUCIBLE_TEST_ASSERT(kTest, writes_one(owner.ref()) && reads_one(peer.ref()));
    ::fixy::check::pass(kTest, "  test_a_child_of_a_child_keeps_the_later_numbers: PASSED\n");
}

// The mint refuses an empty handle, and an empty owner is of no process.
void test_an_empty_handle_gives_no_owner() {
    CRUCIBLE_TEST_ASSERT(kTest, gives_ebadf(::fixy::os::mint_unshared_handle(kTest, UnixSocket{})));
    UnsharedSocket const none{};
    CRUCIBLE_TEST_ASSERT(kTest, !none.is_of_this_process());
    ::fixy::check::pass(kTest, "  test_an_empty_handle_gives_no_owner: PASSED\n");
}

}  // namespace

int main() {
    test_a_living_child_keeps_no_number();
    test_the_copy_of_a_child_acts_on_nothing();
    test_a_child_of_a_child_keeps_the_later_numbers();
    test_an_empty_handle_gives_no_owner();
    ::fixy::check::pass(kTest, "test_os_unshared_handle: PASSED\n");
    return 0;
}

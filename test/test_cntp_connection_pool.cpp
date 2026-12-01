#include <crucible/cntp/ConnectionPool.h>
#include <crucible/cntp/ConnectionPoolRuntime.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <atomic>
#include "tcp_socket.h"
#include <cstddef>
#include <cstdio>
#include <string_view>
#include <thread>
#include <type_traits>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace cntp = crucible::cntp;
namespace cog = crucible::cog;
namespace fe = ::foundation::effects;

namespace {

[[nodiscard]] cog::CogIdentity remote(std::uint64_t lo) {
    cog::CogIdentity id{};
    id.uuid = cog::Uuid{0xC0A5ull, lo};
    id.kind = cog::CogKind::NicPort;
    return id;
}

// One TCP socket for each number below 256 that a case names.  The bank
// opens the socket of a number at its first use and keeps it open to its own
// end.  main holds the bank, so no pool of a case holds the shared ref of a
// closed socket.  Two numbers give two sockets, and one number gives one
// socket each time.  Only the main thread uses the bank, and a handle stays on
// its thread (fixy/os/Handle.h).
class SocketBank {
public:
    [[nodiscard]] cntp::SocketFd socket(int number) {
        ::fixy::Index<256> const position = ::fixy::Index<256>::check(static_cast<std::size_t>(number))
                                                .expect("the number of a test socket is below 256");
        if (!sockets_.at(position).is_open()) {
            ::fixy::TestRunnerCtx const ctx{fe::testing::test()};
            sockets_.set(position, crucible::test::open_tcp_socket(ctx));
            CRUCIBLE_TEST_ASSERT(kTest, sockets_.at(position).is_open());
        }
        return ::fixy::net::share_socket(sockets_.at(position).ref());
    }

private:
    ::foundation::core::FixedArray<crucible::test::TcpSocket, 256> sockets_{};
};

[[nodiscard]] cntp::LinearConnection<cntp::TransportClass::MtlsTcp>
connection(SocketBank& bank, int fd, cog::CogIdentity const& id, std::uint64_t connection_id) {
    cntp::SocketFd const socket = bank.socket(fd);
    auto cid = cntp::admit_connection_id(connection_id);
    CRUCIBLE_TEST_ASSERT(kTest, cid.is_ok());
    auto conn = cntp::mint_connection<cntp::TransportClass::MtlsTcp>(
        socket, id, std::move(cid).expect("the connection id is positive"));
    return std::move(conn).expect("the remote of the test is valid");
}

// The value of a call that succeeds in this test.
template <class Value>
Value take(::fixy::Result<Value, cntp::PoolError> result) {
    return std::move(result).expect("the call succeeds in this test");
}

// The error of a call that fails in this test.  A call that succeeds ends
// the process.
template <class Value>
cntp::PoolError error_of(::fixy::Result<Value, cntp::PoolError> result) {
    return std::move(result).match(
        [](Value) noexcept -> cntp::PoolError { ::fixy::fatal("the call succeeds, and the test expects an error"); },
        [](cntp::PoolError error) noexcept { return error; });
}

using MtlsConnection = cntp::LinearConnection<cntp::TransportClass::MtlsTcp>;

// The connection that a lease lends to its body.
using LentConnection = cntp::Connection<cntp::TransportClass::MtlsTcp>;

cntp::PoolError error_of(::fixy::Result<MtlsConnection, cntp::PoolError> result) {
    return std::move(result).match(
        [](MtlsConnection made) noexcept -> cntp::PoolError {
            drop(std::move(made));
            ::fixy::fatal("the mint succeeds, and the test expects an error");
        },
        [](cntp::PoolError error) noexcept { return error; });
}

[[nodiscard]] cntp::PoolConfig config(std::uint16_t per_remote, std::uint64_t idle_ns) {
    return cntp::PoolConfig{
        .max_per_remote = cntp::admit_pool_size(per_remote).expect("the pool size is positive"),
        .max_idle_ns = cntp::admit_idle_timeout_ns(idle_ns).expect("the idle timeout is positive"),
    };
}

void test_admission_and_names(SocketBank& bank) {
    static_assert(cntp::transport_class_name(cntp::TransportClass::RdmaRcQp) == "RdmaRcQp");
    static_assert(cntp::pool_error_name(cntp::PoolError::PoolFull) == "PoolFull");
    static_assert(cntp::pool_event_kind_name(cntp::PoolEventKind::Returned) == "returned");
    static_assert(cntp::pool_event_kind_name(cntp::PoolEventKind::EvictedUnhealthy) == "evicted_unhealthy");
    CRUCIBLE_TEST_ASSERT(kTest, cntp::transport_class_name(static_cast<cntp::TransportClass>(255))
                                    == "<unknown TransportClass>");

    auto size = cntp::admit_pool_size(4);
    auto zero_size = cntp::admit_pool_size(0);
    auto idle = cntp::admit_idle_timeout_ns(1000);
    auto zero_idle = cntp::admit_idle_timeout_ns(0);
    auto id = cntp::admit_connection_id(77);
    auto zero_id = cntp::admit_connection_id(0);

    CRUCIBLE_TEST_ASSERT(kTest, size.is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, zero_size.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, zero_size.err() == ::fixy::some(cntp::PoolError::InvalidPoolSize));
    CRUCIBLE_TEST_ASSERT(kTest, idle.is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, zero_idle.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, zero_idle.err() == ::fixy::some(cntp::PoolError::InvalidIdleTimeout));
    CRUCIBLE_TEST_ASSERT(kTest, id.is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, zero_id.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, zero_id.err() == ::fixy::some(cntp::PoolError::InvalidConnectionId));
    auto const admitted_id = std::move(id).expect("77 is positive");

    cog::CogIdentity empty{};
    cntp::SocketFd const socket = bank.socket(100);
    auto bad = cntp::mint_connection<cntp::TransportClass::MtlsTcp>(socket, empty, admitted_id);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(std::move(bad)) == cntp::PoolError::InvalidRemoteCog);

    // A connection holds an open socket, so the empty ref is refused.
    auto closed = cntp::mint_connection<cntp::TransportClass::MtlsTcp>(cntp::SocketFd{}, remote(9), admitted_id);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(std::move(closed)) == cntp::PoolError::ClosedSocket);

    auto good = cntp::mint_connection<cntp::TransportClass::MtlsTcp>(socket, remote(9), admitted_id);
    MtlsConnection made = take(std::move(good));
    CRUCIBLE_TEST_ASSERT(kTest, made.peek().socket() == socket);
    CRUCIBLE_TEST_ASSERT(kTest, !(made.peek().socket() == bank.socket(101)));
    CRUCIBLE_TEST_ASSERT(kTest, made.peek().remote_uuid() == remote(9).uuid);
    CRUCIBLE_TEST_ASSERT(kTest, made.peek().connection_id().value() == 77);
    drop(std::move(made));

    ::fixy::check::pass(kTest, "  test_admission_and_names:       PASSED\n");
}

void test_lease_return_and_capacity(SocketBank& bank) {
    ::fixy::ColdInitCtx init{fe::testing::init()};
    ::fixy::BgLoadCtx bg{fe::testing::bg()};
    auto id = remote(1);
    auto pool = cntp::mint_connection_pool<cntp::TransportClass::MtlsTcp, 2, 2>(init);

    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 10, id, 1), 100).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 11, id, 2), 100).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, error_of(pool.add_connection(bg, connection(bank, 12, id, 3), 100))
                                    == cntp::PoolError::PoolFull);
    CRUCIBLE_TEST_ASSERT(kTest, pool.available_count(bg, id) == 2);

    // The body reads the leased connection while the pool counts its slot as
    // leased, and the door gives the slot back after the body.
    auto const& reader = pool;
    cntp::SocketFd const first_socket = bank.socket(10);
    std::uint16_t const free_in_body = take(pool.with_lease(
        bg, id, cntp::PoolNanoseconds{200}, [&reader, bg, id, first_socket](LentConnection const& lent) noexcept {
            static_assert(std::is_const_v<std::remove_reference_t<decltype(lent)>>,
                          "a lease reads its connection and cannot rewrite it");
            CRUCIBLE_TEST_ASSERT(kTest, lent.remote_uuid() == id.uuid);
            CRUCIBLE_TEST_ASSERT(kTest, lent.socket() == first_socket);
            return reader.available_count(bg, id);
        }));
    CRUCIBLE_TEST_ASSERT(kTest, free_in_body == 1);
    CRUCIBLE_TEST_ASSERT(kTest, pool.available_count(bg, id) == 2);

    CRUCIBLE_TEST_ASSERT(kTest, pool.event_count(bg) >= 4);
    CRUCIBLE_TEST_ASSERT(kTest, take(pool.event_at(bg, 0)).value().kind == cntp::PoolEventKind::Added);
    CRUCIBLE_TEST_ASSERT(kTest, take(pool.event_at(bg, 2)).value().kind == cntp::PoolEventKind::Leased);
    CRUCIBLE_TEST_ASSERT(kTest, take(pool.event_at(bg, 3)).value().kind == cntp::PoolEventKind::Returned);

    // A body that gives void gives Unit, and the door records the same return.
    pool.with_lease(bg, id, cntp::PoolNanoseconds{300}, [](LentConnection const&) noexcept {})
        .expect("the lease succeeds in this test");
    CRUCIBLE_TEST_ASSERT(kTest, pool.available_count(bg, id) == 2);
    CRUCIBLE_TEST_ASSERT(kTest, take(pool.event_at(bg, pool.event_count(bg) - 1)).value().kind
                                    == cntp::PoolEventKind::Returned);

    // A body leases again on the same pool, so two slots are leased at once.
    // Each door gives its own slot back.
    std::uint16_t const free_in_inner_body = take(
        pool.with_lease(bg, id, cntp::PoolNanoseconds{400}, [&pool, &reader, bg, id](LentConnection const&) noexcept {
            return take(
                pool.with_lease(bg, id, cntp::PoolNanoseconds{401}, [&reader, bg, id](LentConnection const&) noexcept {
                    return reader.available_count(bg, id);
                }));
        }));
    CRUCIBLE_TEST_ASSERT(kTest, free_in_inner_body == 0);
    CRUCIBLE_TEST_ASSERT(kTest, pool.available_count(bg, id) == 2);

    ::fixy::check::pass(kTest, "  test_lease_return_and_capacity: PASSED\n");
}

void test_unhealthy_idle_and_quarantine_eviction(SocketBank& bank) {
    ::fixy::ColdInitCtx init{fe::testing::init()};
    ::fixy::BgLoadCtx bg{fe::testing::bg()};
    auto id = remote(2);
    auto pool = cntp::mint_connection_pool<cntp::TransportClass::MtlsTcp, 2, 2>(init, config(2, 50));

    cntp::SocketFd const fd20 = bank.socket(20);
    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 20, id, 20), 10).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 21, id, 21), 10).is_ok());
    pool.mark_unhealthy(bg, id, fd20);
    pool.evict_unhealthy(bg, id);
    CRUCIBLE_TEST_ASSERT(kTest, pool.available_count(bg, id) == 1);
    pool.evict_idle(bg, id, 70);
    CRUCIBLE_TEST_ASSERT(kTest, pool.available_count(bg, id) == 0);

    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 22, id, 22), 100).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 23, id, 23), 100).is_ok());
    // A drain while a lease lives keeps the leased slot, and the return of the
    // lease drains it.
    pool.with_lease(bg, id, cntp::PoolNanoseconds{110},
                    [&pool, bg, id](LentConnection const&) noexcept {
                        CRUCIBLE_TEST_ASSERT(kTest, pool.available_count(bg, id) == 1);
                        pool.drain_quarantined(bg, id);
                        CRUCIBLE_TEST_ASSERT(kTest, pool.available_count(bg, id) == 0);
                    })
        .expect("the lease succeeds in this test");
    CRUCIBLE_TEST_ASSERT(
        kTest, error_of(pool.with_lease(bg, id, cntp::PoolNanoseconds{120}, [](LentConnection const&) noexcept {}))
                   == cntp::PoolError::PoolEmpty);

    ::fixy::check::pass(kTest, "  test_unhealthy_idle_and_quarantine_eviction: PASSED\n");
}

void test_quarantined_remote_refuses_a_lease(SocketBank& bank) {
    ::fixy::ColdInitCtx init{fe::testing::init()};
    ::fixy::BgLoadCtx bg{fe::testing::bg()};
    auto id = remote(4);
    auto pool = cntp::mint_connection_pool<cntp::TransportClass::MtlsTcp, 2, 2>(init);

    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 90, id, 90), 0).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 91, id, 91), 0).is_ok());
    pool.with_lease(bg, id, cntp::PoolNanoseconds{0},
                    [&pool, bg, id](LentConnection const&) noexcept {
                        pool.drain_quarantined(bg, id);

                        // The leased slot stays, quarantined, so the remote is
                        // still counted and a new lease for it is refused by
                        // name.
                        CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 1u);
                        CRUCIBLE_TEST_ASSERT(kTest, error_of(pool.with_lease(bg, id, cntp::PoolNanoseconds{1},
                                                                             [](LentConnection const&) noexcept {}))
                                                        == cntp::PoolError::RemoteQuarantined);
                    })
        .expect("the lease succeeds in this test");
    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 0u);

    ::fixy::check::pass(kTest, "  test_quarantined_remote_refuses_a_lease: PASSED\n");
}

// A lease that fails runs no body and takes no slot.  A lease that runs its
// body gives its slot back after the body, each time.
void test_lease_gives_each_slot_back(SocketBank& bank) {
    ::fixy::ColdInitCtx init{fe::testing::init()};
    ::fixy::BgLoadCtx bg{fe::testing::bg()};
    auto id = remote(5);
    auto pool = cntp::mint_connection_pool<cntp::TransportClass::MtlsTcp, 2, 2>(init);
    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 110, id, 110), 0).is_ok());

    int runs = 0;
    CRUCIBLE_TEST_ASSERT(kTest, error_of(pool.with_lease(bg, remote(6), cntp::PoolNanoseconds{1},
                                                         [&runs](LentConnection const&) noexcept { ++runs; }))
                                    == cntp::PoolError::PoolEmpty);
    cog::CogIdentity const empty{};
    CRUCIBLE_TEST_ASSERT(kTest, error_of(pool.with_lease(bg, empty, cntp::PoolNanoseconds{2},
                                                         [&runs](LentConnection const&) noexcept { ++runs; }))
                                    == cntp::PoolError::InvalidRemoteCog);
    CRUCIBLE_TEST_ASSERT(kTest, runs == 0);
    CRUCIBLE_TEST_ASSERT(kTest, pool.available_count(bg, id) == 1);

    auto const& reader = pool;
    for (std::uint64_t round = 0; round < 16; ++round) {
        std::uint16_t const free_in_body = take(pool.with_lease(
            bg, id, cntp::PoolNanoseconds{round}, [&reader, &runs, bg, id](LentConnection const&) noexcept {
                ++runs;
                return reader.available_count(bg, id);
            }));
        CRUCIBLE_TEST_ASSERT(kTest, free_in_body == 0);
        CRUCIBLE_TEST_ASSERT(kTest, pool.available_count(bg, id) == 1);
    }
    CRUCIBLE_TEST_ASSERT(kTest, runs == 16);

    ::fixy::check::pass(kTest, "  test_lease_gives_each_slot_back: PASSED\n");
}

void test_configured_per_remote_limit(SocketBank& bank) {
    ::fixy::ColdInitCtx init{fe::testing::init()};
    ::fixy::BgLoadCtx bg{fe::testing::bg()};
    auto id = remote(3);
    auto pool = cntp::mint_connection_pool<cntp::TransportClass::MtlsTcp, 2, 2>(init, config(1, 1000));

    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 30, id, 30), 0).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, error_of(pool.add_connection(bg, connection(bank, 31, id, 31), 0))
                                    == cntp::PoolError::PoolFull);

    ::fixy::check::pass(kTest, "  test_configured_per_remote_limit: PASSED\n");
}

void test_event_ring_wrap_chronological_order(SocketBank& bank) {
    // Indexing is chronological, not by physical slot.  Only a ring
    // that has wrapped can tell the two apart: until then the oldest
    // event happens to sit at slot zero.  Once it wraps, the oldest
    // survivor sits at the slot about to be overwritten and slot zero
    // holds a much newer event.
    //
    // Two remotes with two connections each give room for eight
    // events.  Two additions plus four lease-and-return cycles produce
    // ten, so the first two fall off and the survivors are numbered
    // three through ten.
    ::fixy::ColdInitCtx init{fe::testing::init()};
    ::fixy::BgLoadCtx bg{fe::testing::bg()};
    auto id = remote(10);
    auto pool = cntp::mint_connection_pool<cntp::TransportClass::MtlsTcp, 2, 2>(init);

    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 40, id, 1), 100).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 41, id, 2), 100).is_ok());
    for (int i = 0; i < 4; ++i) {
        // The door gives the slot back after the body, and that is what
        // records the return event.
        pool.with_lease(bg, id, cntp::PoolNanoseconds{std::uint64_t{200} + std::uint64_t(i)},
                        [](LentConnection const&) noexcept {})
            .expect("the lease succeeds in this test");
    }

    CRUCIBLE_TEST_ASSERT(kTest, pool.event_count(bg) == 8u);

    CRUCIBLE_TEST_ASSERT(kTest, take(pool.event_at(bg, 0)).value().sequence == 3u);
    CRUCIBLE_TEST_ASSERT(kTest, take(pool.event_at(bg, 7)).value().sequence == 10u);

    std::uint64_t prev = 0;
    for (std::size_t k = 0; k < pool.event_count(bg); ++k) {
        std::uint64_t const sequence = take(pool.event_at(bg, k)).value().sequence;
        CRUCIBLE_TEST_ASSERT(kTest, sequence > prev);
        prev = sequence;
    }
    CRUCIBLE_TEST_ASSERT(kTest, prev == 10u);

    CRUCIBLE_TEST_ASSERT(kTest, error_of(pool.event_at(bg, 8)) == cntp::PoolError::InvalidConnectionId);

    ::fixy::check::pass(kTest, "  test_event_ring_wrap_chronological_order: PASSED\n");
}

void test_distinct_remote_counter_parity(SocketBank& bank) {
    // The distinct-remote count is a cached counter rather than a
    // scan, so every path that can change it has to maintain it.  This
    // walks all of those paths and checks the count after each one.
    ::fixy::ColdInitCtx init{fe::testing::init()};
    ::fixy::BgLoadCtx bg{fe::testing::bg()};
    auto first = remote(20);
    auto second = remote(21);
    auto third = remote(22);
    auto pool = cntp::mint_connection_pool<cntp::TransportClass::MtlsTcp, 3, 2>(init, config(2, 50));

    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 0u);

    // Only the first connection to a remote raises the count.
    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 50, first, 1), 0).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 1u);

    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 51, first, 2), 0).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 1u);

    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 60, second, 3), 0).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 2u);

    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 70, third, 4), 0).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 3u);

    // The admission gate reads that same counter, so a fourth remote
    // is refused once three are held.
    auto fourth = remote(23);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(pool.add_connection(bg, connection(bank, 80, fourth, 5), 0))
                                    == cntp::PoolError::PoolFull);
    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 3u);

    // Evicting one unhealthy connection leaves the remote with its
    // other one, so the count does not move.
    cntp::SocketFd const fd50 = bank.socket(50);
    pool.mark_unhealthy(bg, first, fd50);
    pool.evict_unhealthy(bg, first);
    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 3u);

    // Evicting the last connection to a remote does move it.
    pool.evict_idle(bg, first, /*now_ns=*/100);
    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 2u);

    // Draining a remote that holds no lease drops it outright.
    pool.drain_quarantined(bg, second);
    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 1u);

    CRUCIBLE_TEST_ASSERT(kTest, pool.add_connection(bg, connection(bank, 80, fourth, 5), 0).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 2u);

    // A connection marked unhealthy while leased is drained when the
    // lease comes back, and it was the remote's only one.
    cntp::SocketFd const fd70 = bank.socket(70);
    pool.with_lease(bg, third, cntp::PoolNanoseconds{0},
                    [&pool, bg, third, fd70](LentConnection const&) noexcept { pool.mark_unhealthy(bg, third, fd70); })
        .expect("the lease succeeds in this test");
    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 1u);

    ::fixy::check::pass(kTest, "  test_distinct_remote_counter_parity: PASSED\n");
}

// Two background threads take and return leases on one pool at once.  The
// gate serializes them, so every lease finds a free slot or an honest
// refusal, and the count of free connections is whole at the end.
void test_concurrent_leases_keep_the_count(SocketBank& bank) {
    ::fixy::ColdInitCtx init{fe::testing::init()};
    ::fixy::BgLoadCtx bg{fe::testing::bg()};
    auto id = remote(30);
    auto pool = cntp::mint_connection_pool<cntp::TransportClass::MtlsTcp, 1, 4>(init);
    for (int fd = 0; fd < 4; ++fd) {
        CRUCIBLE_TEST_ASSERT(
            kTest,
            pool.add_connection(bg, connection(bank, 200 + fd, id, static_cast<std::uint64_t>(fd + 1)), 0).is_ok());
    }

    std::atomic<int> granted{0};
    auto worker = [&]() noexcept {
        for (int round = 0; round < 2000; ++round) {
            auto leased = pool.with_lease(bg, id, cntp::PoolNanoseconds{static_cast<std::uint64_t>(round)},
                                          [](LentConnection const&) noexcept {});
            if (leased.is_ok()) {
                granted.fetch_add(1, std::memory_order_relaxed);
            } else {
                CRUCIBLE_TEST_ASSERT(kTest, error_of(std::move(leased)) == cntp::PoolError::PoolEmpty);
            }
        }
    };
    {
        std::jthread left{worker};
        std::jthread right{worker};
    }
    CRUCIBLE_TEST_ASSERT(kTest, granted.load() > 0);
    CRUCIBLE_TEST_ASSERT(kTest, pool.available_count(bg, id) == 4);
    CRUCIBLE_TEST_ASSERT(kTest, pool.distinct_remote_count(bg) == 1u);

    ::fixy::check::pass(kTest, "  test_concurrent_leases_keep_the_count: PASSED\n");
}

void test_gate_cache_line_isolation() {
    // The gate and the counters beside it must occupy separate cache
    // lines, so that a waiter on the gate does not share a line with
    // writes to the counters.  Alignment on the type is what buys that
    // separation.
    using PoolT = cntp::ConnectionPool<cntp::TransportClass::MtlsTcp, 2, 2>;
    static_assert(alignof(PoolT) >= 64u, "The pool must be aligned to a cache line so that the "
                                         "gate does not share one with the counters.");
    ::fixy::check::pass(kTest, "  test_gate_cache_line_isolation: PASSED\n");
}

}  // namespace

int main() {
    static_assert(cntp::PoolTransportClass<cntp::TransportClass::MtlsTcp>);
    static_assert(!cntp::PoolTransportClass<static_cast<cntp::TransportClass>(255)>);
    // No transport class has the value 3, so the pool refuses it.
    static_assert(!cntp::PoolTransportClass<static_cast<cntp::TransportClass>(3)>);
    static_assert(sizeof(cntp::PositivePoolSize) == sizeof(std::uint16_t));
    static_assert(sizeof(cntp::PositiveIdleTimeoutNs) == sizeof(std::uint64_t));
    static_assert(sizeof(cntp::DeclaredPoolEvent) == sizeof(cntp::PoolEvent));
    static_assert(std::same_as<cntp::DeclaredPoolEvent::tag_type, cntp::declared::Pool>);
    static_assert(::fixy::KeyedTag<cntp::declared::Pool>);
    static_assert(!std::copy_constructible<cntp::LinearConnection<cntp::TransportClass::MtlsTcp>>);
    static_assert(!std::is_default_constructible_v<cntp::Connection<cntp::TransportClass::MtlsTcp>>);
    static_assert(!std::is_default_constructible_v<cntp::ConnectionPool<cntp::TransportClass::MtlsTcp, 2, 2>>);
    static_assert(cntp::CtxFitsConnectionPoolMint<::fixy::ColdInitCtx>);
    static_assert(!cntp::CtxFitsConnectionPoolMint<::fixy::BgDrainCtx>);
    static_assert(cntp::CtxFitsConnectionPoolRuntime<::fixy::BgLoadCtx>);
    static_assert(cntp::CtxFitsConnectionPoolRuntime<::fixy::TestRunnerCtx>);
    static_assert(!cntp::CtxFitsConnectionPoolRuntime<::fixy::BgDrainCtx>);
    static_assert(!cntp::CtxFitsConnectionPoolRuntime<::fixy::HotFgCtx>);

    ::fixy::report(::fixy::Sink::Out, "test_cntp_connection_pool:\n");
    SocketBank bank{};
    test_admission_and_names(bank);
    test_lease_return_and_capacity(bank);
    test_unhealthy_idle_and_quarantine_eviction(bank);
    test_quarantined_remote_refuses_a_lease(bank);
    test_lease_gives_each_slot_back(bank);
    test_configured_per_remote_limit(bank);
    test_event_ring_wrap_chronological_order(bank);
    test_distinct_remote_counter_parity(bank);
    test_concurrent_leases_keep_the_count(bank);
    test_gate_cache_line_isolation();
    ::fixy::check::pass(kTest, "test_cntp_connection_pool: all PASSED\n");
    return 0;
}

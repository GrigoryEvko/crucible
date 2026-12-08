#include <crucible/cntp/Pacing.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Socket.h>
#include <foundation/effects/Effect.h>

#include <array>
#include "tcp_socket.h"
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <type_traits>

#include <net/if.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace cntp = crucible::cntp;

namespace {

// Probes for the construction guarantee on NicInterfaceName.  The length
// is private and from() is its only writer, so a caller cannot install a
// length that no validation saw.  Before that,
// `cntp::NicInterfaceName n{}; n.size = 200;` was well-formed and the
// value reached the memcpy plus indexed NUL store into ifreq::ifr_name in
// configure_hardware_timestamping, a char[IFNAMSIZ].
template <typename T>
concept HasWritableLengthMember = requires(T value) { value.size = static_cast<std::uint8_t>(200); };

template <typename T>
concept HasReadableByteMember = requires(T value) { value.bytes; };

// The value of a call that succeeds in this test.
template <class Value>
Value take(::fixy::Result<Value, cntp::PacingError> result) {
    return std::move(result).expect("the call succeeds in this test");
}

// The error of a call that fails in this test.  A call that succeeds ends
// the process.
template <class Value>
cntp::PacingError error_of(::fixy::Result<Value, cntp::PacingError> result) {
    return std::move(result).err().expect("the call fails in this test");
}

// True when the test runs under the emulator of a cross build, qemu user mode
// (test/CMakeLists.txt sets the definition).
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

// True when the emulator refused the pacing rate.  qemu user mode has no
// SO_MAX_PACING_RATE, and the door of the socket gives its enoprotoopt.  A
// real kernel takes the option.
[[nodiscard]] bool is_emulator_refusal(::fixy::TestRunnerCtx const& test_ctx, cntp::SocketFd fd,
                                       cntp::PositivePacingRate rate) {
    if (!kIsUnderEmulator) return false;
    return ::fixy::net::set_max_pacing_rate(test_ctx, fd, ::fixy::net::PacingRate{rate.value()})
               .err()
               .value_or(::foundation::os::Errno{})
        == ::foundation::os::Errno::enoprotoopt;
}

void test_interface_name_admission() {
    cntp::NicInterfaceName const lo = take(cntp::NicInterfaceName::from("lo"));
    CRUCIBLE_TEST_ASSERT(kTest, lo.view() == "lo");

    cntp::NicInterfaceName const colon = take(cntp::NicInterfaceName::from("enp1s0f0:1"));
    CRUCIBLE_TEST_ASSERT(kTest, colon.view() == "enp1s0f0:1");

    // A name of max_bytes - 1 characters fits beside its zero, and one more
    // character does not.
    cntp::NicInterfaceName const longest = take(cntp::NicInterfaceName::from("0123456789abcde"));
    CRUCIBLE_TEST_ASSERT(kTest, longest.view().size() == cntp::NicInterfaceName::max_bytes - 1);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::NicInterfaceName::from("0123456789abcdef"))
                                    == cntp::PacingError::InvalidInterfaceName);

    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::NicInterfaceName::from("")) == cntp::PacingError::InvalidInterfaceName);
    CRUCIBLE_TEST_ASSERT(kTest,
                         error_of(cntp::NicInterfaceName::from("../eth0")) == cntp::PacingError::InvalidInterfaceName);

    // "." and ".." name a directory and no interface, and the kernel refuses
    // them as interface names.  A sysfs path of either would leave the
    // directory of the interface.
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::NicInterfaceName::from(".")) == cntp::PacingError::InvalidInterfaceName);
    CRUCIBLE_TEST_ASSERT(kTest,
                         error_of(cntp::NicInterfaceName::from("..")) == cntp::PacingError::InvalidInterfaceName);
    cntp::NicInterfaceName const three_dots = take(cntp::NicInterfaceName::from("..."));
    CRUCIBLE_TEST_ASSERT(kTest, three_dots.view() == "...");

    ::fixy::check::pass(kTest, "  test_interface_name_admission: PASSED\n");
}

// The sysfs path of a name stays in the directory of the interface.
void test_interface_path() {
    cntp::NicInterfaceName const lo = take(cntp::NicInterfaceName::from("lo"));
    cntp::detail::InterfacePath const path = cntp::detail::interface_path_of(lo, "ifindex");
    CRUCIBLE_TEST_ASSERT(kTest, path.c_text().view() == "/sys/class/net/lo/ifindex");

    // The index of a missing interface is refused.  The name holds the
    // characters that the type admits, and no interface has it.
    cntp::NicInterfaceName const missing = take(cntp::NicInterfaceName::from("no-such-nic.0"));
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::detail::read_interface_index(kTest.cap().io, kTest.cap().block, missing))
                                    == cntp::PacingError::InterfaceNotFound);

    ::fixy::check::pass(kTest, "  test_interface_path:           PASSED\n");
}

void test_qdisc_parse() {
    cntp::Qdisc const fq = take(cntp::qdisc_from_kernel_name("fq"));
    CRUCIBLE_TEST_ASSERT(kTest, fq == cntp::Qdisc::Fq);
    CRUCIBLE_TEST_ASSERT(kTest, cntp::qdisc_name(fq) == "fq");

    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::qdisc_from_kernel_name("fq_codel")) == cntp::Qdisc::FqCodel);
    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::qdisc_from_kernel_name("pfifo_fast")) == cntp::Qdisc::Pfifo);
    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::qdisc_from_kernel_name("mq")) == cntp::Qdisc::Mq);
    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::qdisc_from_kernel_name("noqueue")) == cntp::Qdisc::Noqueue);
    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::qdisc_from_kernel_name("cake")) == cntp::Qdisc::Other);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::qdisc_from_kernel_name("")) == cntp::PacingError::QdiscKindMissing);

    CRUCIBLE_TEST_ASSERT(kTest,
                         take(cntp::parse_tc_qdisc_show("qdisc fq 8001: root refcnt 2 limit 10000p flow_limit 100p\n"))
                             == cntp::Qdisc::Fq);
    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::parse_tc_qdisc_show("qdisc fq_codel 0: root\n")) == cntp::Qdisc::FqCodel);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::parse_tc_qdisc_show("class htb 1:1 root"))
                                    == cntp::PacingError::QdiscKindMissing);
    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::parse_tc_qdisc_show("noise qdisc   mq 0: root\n")) == cntp::Qdisc::Mq);
    CRUCIBLE_TEST_ASSERT(kTest,
                         take(cntp::parse_tc_qdisc_show("qdisc a_very_long_queue_kind 0: root")) == cntp::Qdisc::Other);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::parse_tc_qdisc_show("qdisc \n")) == cntp::PacingError::QdiscKindMissing);

    ::fixy::check::pass(kTest, "  test_qdisc_parse:              PASSED\n");
}

// A part of a qdisc dump reply: a message of a different request, the
// message of the root qdisc fq of one interface, and the end of the dump.
// The fields are the records of Pacing.h, so the part has no padding.
struct QdiscReplyPart final {
    cntp::detail::NetlinkHeader foreign_header{};
    cntp::detail::NetlinkHeader qdisc_header{};
    cntp::detail::TrafficControlMessage qdisc_message{};
    cntp::detail::RouteAttribute kind_attribute{};
    std::uint8_t kind_first = 'f';
    std::uint8_t kind_second = 'q';
    std::uint8_t kind_zero = 0;
    std::uint8_t kind_pad = 0;
    cntp::detail::NetlinkHeader done_header{};
    std::int32_t done_status = 0;
};

[[nodiscard]] QdiscReplyPart qdisc_reply_part(std::int32_t interface_index) {
    constexpr std::uint32_t header_bytes = sizeof(cntp::detail::NetlinkHeader);
    constexpr std::uint32_t qdisc_bytes =
        header_bytes + sizeof(cntp::detail::TrafficControlMessage) + sizeof(cntp::detail::RouteAttribute) + 4;
    QdiscReplyPart part{};
    part.foreign_header.length = header_bytes;
    part.foreign_header.type = cntp::detail::route_new_qdisc;
    part.foreign_header.sequence = cntp::detail::qdisc_dump_sequence + 8;
    part.qdisc_header.length = qdisc_bytes;
    part.qdisc_header.type = cntp::detail::route_new_qdisc;
    part.qdisc_header.sequence = cntp::detail::qdisc_dump_sequence;
    part.qdisc_message.interface_index = interface_index;
    part.qdisc_message.parent = cntp::detail::root_parent;
    part.kind_attribute.length = sizeof(cntp::detail::RouteAttribute) + 3;
    part.kind_attribute.type = cntp::detail::qdisc_kind_attribute;
    part.done_header.length = header_bytes + sizeof(std::int32_t);
    part.done_header.type = cntp::detail::netlink_done;
    part.done_header.sequence = cntp::detail::qdisc_dump_sequence;
    return part;
}

// The scan of a dump reply finds the root qdisc of its interface, skips the
// message of a different request, and stops at the end of the dump.
void test_qdisc_reply_scan() {
    QdiscReplyPart const part = qdisc_reply_part(7);

    auto found = cntp::detail::scan_qdisc_reply(::fixy::bytes(part), 7);
    CRUCIBLE_TEST_ASSERT(kTest, found.is_some());
    CRUCIBLE_TEST_ASSERT(kTest, take(std::move(found).expect("the part names the root qdisc of interface 7"))
                                    == cntp::Qdisc::Fq);

    // The part names no qdisc of interface 8, so the scan reaches the end.
    auto ended = cntp::detail::scan_qdisc_reply(::fixy::bytes(part), 8);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(std::move(ended).expect("the part holds the end of the dump"))
                                    == cntp::PacingError::QdiscKindMissing);

    // The message of a different request alone holds no answer.
    CRUCIBLE_TEST_ASSERT(kTest, cntp::detail::scan_qdisc_reply(::fixy::bytes(part.foreign_header), 7).is_none());

    // A message whose length passes the end of the part is refused.
    QdiscReplyPart cut = part;
    cut.qdisc_header.length = 4096;
    auto refused = cntp::detail::scan_qdisc_reply(::fixy::bytes(cut), 7);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(std::move(refused).expect("the scan refuses the cut message"))
                                    == cntp::PacingError::NetlinkReceiveFailed);

    ::fixy::check::pass(kTest, "  test_qdisc_reply_scan:         PASSED\n");
}

void test_mint_and_rate_surfaces() {
    cntp::NicInterfaceName const lo = take(cntp::NicInterfaceName::from("lo"));

    auto config = cntp::mint_bbr_qdisc_config<cntp::Qdisc::FqCodel>(lo);
    static_assert(std::same_as<decltype(config), cntp::DeclaredQdiscConfig>);
    CRUCIBLE_TEST_ASSERT(kTest, config.value().interface.view() == "lo");
    CRUCIBLE_TEST_ASSERT(kTest, config.value().required == cntp::Qdisc::FqCodel);
    CRUCIBLE_TEST_ASSERT(kTest, !config.value().allow_auto_config);

    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::admit_pacing_rate(1000000)).value() == 1000000);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::admit_pacing_rate(0)) == cntp::PacingError::InvalidPacingRate);

    ::fixy::check::pass(kTest, "  test_mint_and_rate_surfaces:   PASSED\n");
}

void test_live_socket_pacing_if_available() {
    // The rate is a socket option, and the test runner context carries the
    // IO and Block that the socket option gate asks for.
    ::fixy::TestRunnerCtx test_ctx{::foundation::effects::testing::test()};
    crucible::test::TcpSocket const socket = crucible::test::open_tcp_socket(test_ctx);
    CRUCIBLE_TEST_ASSERT(kTest, socket.is_open());

    cntp::SocketFd const fd = ::fixy::net::share_socket(socket.ref());

    cntp::PositivePacingRate const rate = take(cntp::admit_pacing_rate(1000000));
    auto const set = cntp::set_socket_pacing_rate(test_ctx, fd, rate);
    if (set.is_err() && is_emulator_refusal(test_ctx, fd, rate)) {
        ::fixy::report(::fixy::Sink::Out,
                       "  test_live_socket_pacing_if_available: SKIPPED (qemu-user has no SO_MAX_PACING_RATE)\n");
        return;
    }
    CRUCIBLE_TEST_ASSERT(kTest, set.is_ok());

    ::fixy::check::pass(kTest, "  test_live_socket_pacing_if_available: PASSED\n");
}

void test_live_loopback_qdisc_query_if_available() {
    unsigned const kernel_index = ::if_nametoindex("lo");
    if (kernel_index == 0) {
        ::fixy::report(::fixy::Sink::Out, "  test_live_loopback_qdisc_query_if_available: SKIPPED\n");
        return;
    }

    // The index from sysfs is the index that the kernel gives for the name.
    cntp::NicInterfaceName const lo = take(cntp::NicInterfaceName::from("lo"));
    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::detail::read_interface_index(kTest.cap().io, kTest.cap().block, lo))
                                    == static_cast<std::int32_t>(kernel_index));
    // The socket door wants IO and Block, and the test runner context
    // carries both.
    ::fixy::TestRunnerCtx test_ctx{::foundation::effects::testing::test()};
    auto queried = cntp::query_active_qdisc(test_ctx, lo);
    if (queried.is_err()) {
        cntp::PacingError const refusal = error_of(std::move(queried));
        CRUCIBLE_TEST_ASSERT(kTest, refusal == cntp::PacingError::QdiscKindMissing
                                        || refusal == cntp::PacingError::NetlinkOpenFailed
                                        || refusal == cntp::PacingError::NetlinkSendFailed
                                        || refusal == cntp::PacingError::NetlinkReceiveFailed);
        ::fixy::report(::fixy::Sink::Out, "  test_live_loopback_qdisc_query_if_available: SKIPPED\n");
        return;
    }

    cntp::Qdisc const active = take(std::move(queried));
    CRUCIBLE_TEST_ASSERT(kTest, active == cntp::Qdisc::Fq || active == cntp::Qdisc::FqCodel
                                    || active == cntp::Qdisc::Pfifo || active == cntp::Qdisc::Mq
                                    || active == cntp::Qdisc::Noqueue || active == cntp::Qdisc::Other);
    ::fixy::check::pass(kTest, "  test_live_loopback_qdisc_query_if_available: PASSED\n");
}

}  // namespace

int main() {
    static_assert(sizeof(cntp::PositivePacingRate) == sizeof(std::uint64_t));
    static_assert(sizeof(cntp::DeclaredQdiscConfig) == sizeof(cntp::QdiscConfig));
    static_assert(cntp::BbrCompatibleQdisc<cntp::Qdisc::Fq>);
    static_assert(cntp::BbrCompatibleQdisc<cntp::Qdisc::FqCodel>);
    static_assert(!cntp::BbrCompatibleQdisc<cntp::Qdisc::Pfifo>);
    static_assert(std::is_trivially_copy_constructible_v<cntp::NicInterfaceName>
                  && std::is_trivially_destructible_v<cntp::NicInterfaceName>);
    static_assert(std::is_trivially_copy_constructible_v<cntp::QdiscConfig>
                  && std::is_trivially_destructible_v<cntp::QdiscConfig>);
    static_assert(!::fixy::net::CtxFitsSocketMint<::fixy::ColdInitCtx, ::fixy::net::socket_kind::NetlinkRoute>,
                  "a context without Block must not open the netlink socket the qdisc query needs");
    static_assert(!cntp::CtxFitsSocketOption<::fixy::ColdInitCtx>,
                  "a context without Block must not set the pacing rate: the call takes the socket lock");

    // The length and the bytes are unreachable from outside, the type is
    // not an aggregate, and there is no constructor that takes a length,
    // so from() is the only way a length is ever set.
    static_assert(!HasWritableLengthMember<cntp::NicInterfaceName>);
    static_assert(!HasReadableByteMember<cntp::NicInterfaceName>);
    static_assert(!std::is_aggregate_v<cntp::NicInterfaceName>);
    static_assert(!std::is_constructible_v<cntp::NicInterfaceName, std::array<char, cntp::NicInterfaceName::max_bytes>,
                                           std::uint8_t>);
    // Default construction stays available and yields the empty name,
    // which every consumer treats as "no interface selected".
    static_assert(std::is_nothrow_default_constructible_v<cntp::NicInterfaceName>);
    static_assert([] {
        cntp::NicInterfaceName const empty{};
        return empty.view().size() == 0;
    }());
    // The guarantee every consumer relies on when it copies view() into a
    // fixed-size kernel field.
    static_assert([] {
        cntp::NicInterfaceName const eth0 = cntp::NicInterfaceName::from("eth0").expect("eth0 is an interface name");
        return eth0.view().size() < cntp::NicInterfaceName::max_bytes;
    }());
    static_assert(std::same_as<cntp::DeclaredQdiscConfig::tag_type, cntp::declared::Pacing>);
    static_assert(::fixy::KeyedTag<cntp::declared::Pacing>);

    ::fixy::report(::fixy::Sink::Out, "test_cntp_pacing:\n");
    test_interface_name_admission();
    test_interface_path();
    test_qdisc_parse();
    test_qdisc_reply_scan();
    test_mint_and_rate_surfaces();
    test_live_socket_pacing_if_available();
    test_live_loopback_qdisc_query_if_available();
    ::fixy::check::pass(kTest, "test_cntp_pacing: all PASSED\n");
    return 0;
}

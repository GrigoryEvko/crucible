#include <crucible/cntp/IncastControl.h>
#include <crucible/cntp/IncastControlRuntime.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include "tcp_socket.h"
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <type_traits>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace cntp = crucible::cntp;
namespace fe = ::foundation::effects;

namespace {

// The value of a call that succeeds in this test.
template <class Value>
Value take(::fixy::Result<Value, cntp::IncastError> result) {
    return std::move(result).expect("the call succeeds in this test");
}

// The error of a call that fails in this test.  A call that succeeds ends
// the process.
template <class Value>
cntp::IncastError error_of(::fixy::Result<Value, cntp::IncastError> result) {
    return std::move(result).err().expect("the call fails in this test");
}

void test_admission_and_names() {
    CRUCIBLE_TEST_ASSERT(kTest, cntp::incast_error_name(cntp::IncastError::CreditUnavailable) == "CreditUnavailable");

    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::admit_credit_bytes(64 * 1024)).value() == 64 * 1024);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::admit_credit_bytes(0)) == cntp::IncastError::InvalidCreditBytes);

    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::admit_rto_min_usec(10000)).value() == 10000);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::admit_rto_min_usec(0)) == cntp::IncastError::InvalidRtoMin);

    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::admit_sender_count(64)).value() == 64);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::admit_sender_count(0)) == cntp::IncastError::InvalidSenderCount);

    ::fixy::check::pass(kTest, "  test_admission_and_names: PASSED\n");
}

void test_config_minting() {
    cntp::PositiveCreditBytes const credit = take(cntp::admit_credit_bytes(32 * 1024));
    cntp::PositiveRtoMinUsec const rto = take(cntp::admit_rto_min_usec(10000));
    cntp::PositiveSenderCount const senders = take(cntp::admit_sender_count(32));

    // DCTCP comes only from the mint of a lossless link, with the choice that
    // mint_cc_choice checked.
    auto config = cntp::mint_dctcp_incast_config<cntp::LinkClass::LosslessDatacenterFabric>(credit, rto, senders);
    static_assert(std::same_as<decltype(config), cntp::DeclaredIncastConfig>);
    auto const is_dctcp = [](cntp::DeclaredCcChoice const& choice) noexcept {
        cntp::CcSelection const& selection = choice.value();
        return selection.algorithm == cntp::CcAlgorithm::Dctcp && selection.kernel_name.view() == "dctcp";
    };
    CRUCIBLE_TEST_ASSERT(kTest, config.value().congestion_control.is_some_and(is_dctcp));
    CRUCIBLE_TEST_ASSERT(kTest, config.value().enable_ecn);
    CRUCIBLE_TEST_ASSERT(kTest, config.value().enable_credit_pacing);
    CRUCIBLE_TEST_ASSERT(kTest, config.value().initial_credit_bytes.value() == 32 * 1024);
    CRUCIBLE_TEST_ASSERT(kTest, config.value().expected_senders.value() == 32);

    cntp::DeclaredIncastConfig const manual = cntp::mint_incast_config(cntp::IncastConfig{
        .enable_ecn = false,
        .rto_min_usec = rto,
        .enable_credit_pacing = true,
        .initial_credit_bytes = credit,
        .expected_senders = senders,
    });
    CRUCIBLE_TEST_ASSERT(kTest, manual.value().congestion_control.is_none());
    cntp::DeclaredIncastConfig const preset = cntp::mint_incast_config(cntp::IncastConfig{});
    CRUCIBLE_TEST_ASSERT(kTest, preset.value().congestion_control.is_none());

    ::fixy::check::pass(kTest, "  test_config_minting:      PASSED\n");
}

// A config of mint_incast_config names no link, so it carries no choice of
// congestion control, and the apply keeps the algorithm of the socket.  Only
// the option of the minimum retransmit timeout can fail, on a kernel that
// has no such option.
void test_default_config_keeps_the_algorithm() {
    ::fixy::TestRunnerCtx test_ctx{fe::testing::test()};
    crucible::test::TcpSocket const socket = crucible::test::open_tcp_socket(test_ctx);
    CRUCIBLE_TEST_ASSERT(kTest, socket.is_open());
    cntp::SocketFd const fd = ::fixy::net::share_socket(socket.ref());

    cntp::CcAlgorithm const before =
        cntp::query_cc_for_socket(test_ctx, fd).expect("a TCP socket has a congestion control");
    auto applied = cntp::apply_incast_config(test_ctx, fd, cntp::mint_incast_config(cntp::IncastConfig{}));
    if (applied.is_err()) {
        cntp::IncastError const refusal = error_of(std::move(applied));
        CRUCIBLE_TEST_ASSERT(kTest, refusal == cntp::IncastError::SetRtoMinFailed
                                        || refusal == cntp::IncastError::UnsupportedRtoMinSockOpt);
    }
    cntp::CcAlgorithm const after =
        cntp::query_cc_for_socket(test_ctx, fd).expect("a TCP socket has a congestion control");
    CRUCIBLE_TEST_ASSERT(kTest, after == before);

    ::fixy::check::pass(kTest, "  test_default_config_keeps_the_algorithm: PASSED\n");
}

void test_credit_pacing_state() {
    ::fixy::ColdInitCtx init{fe::testing::init()};
    ::fixy::BgDrainCtx bg{fe::testing::bg()};
    auto controller = cntp::mint_incast_controller<2>(init);

    // The credit flows key their sockets by identity, and no call of this
    // test reaches the kernel.
    cntp::SocketIdentity const fd0{std::uint32_t{10}};
    cntp::SocketIdentity const fd1{std::uint32_t{11}};
    cntp::SocketIdentity const fd2{std::uint32_t{12}};
    cntp::PositiveCreditBytes const initial = take(cntp::admit_credit_bytes(4096));
    cntp::PositiveCreditBytes const extra = take(cntp::admit_credit_bytes(1024));

    CRUCIBLE_TEST_ASSERT(kTest, controller.start_credit_flow(init, fd0, initial).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, take(controller.outstanding_credit(fd0)).value() == 4096);

    cntp::IncastCreditGrant const grant = take(controller.issue_credit(bg, fd0, extra, 7));
    CRUCIBLE_TEST_ASSERT(kTest, grant.socket == fd0);
    CRUCIBLE_TEST_ASSERT(kTest, grant.bytes.value() == extra.value());
    CRUCIBLE_TEST_ASSERT(kTest, grant.sequence == 7);

    // The consume call polls once and never blocks.  The first drains the
    // whole balance, 4096 started plus 1024 issued, and the second finds
    // nothing left because no further credit was granted between them.
    CRUCIBLE_TEST_ASSERT(kTest, take(controller.try_consume_credit(bg, fd0)).value() == 5120);
    CRUCIBLE_TEST_ASSERT(kTest,
                         error_of(controller.try_consume_credit(bg, fd0)) == cntp::IncastError::CreditUnavailable);

    // The signature must carry no timeout parameter.  A parameter that is
    // accepted and then ignored reads as a working timeout to every
    // caller.  Naming the exact member type is what pins it.
    using ConsumeFn = ::fixy::Result<cntp::PositiveCreditBytes, cntp::IncastError> (cntp::IncastController<2>::*)(
        ::fixy::BgDrainCtx const&, cntp::SocketIdentity) noexcept;
    static_cast<void>(static_cast<ConsumeFn>(&cntp::IncastController<2>::try_consume_credit<::fixy::BgDrainCtx>));

    CRUCIBLE_TEST_ASSERT(kTest, controller.start_credit_flow(init, fd1, initial).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest,
                         error_of(controller.start_credit_flow(init, fd2, initial)) == cntp::IncastError::TooManyFlows);

    ::fixy::check::pass(kTest, "  test_credit_pacing_state: PASSED\n");
}

void test_live_rto_if_available() {
    // The timeout is a socket option, and the test runner context carries
    // the IO and Block that the socket option gate asks for.
    ::fixy::TestRunnerCtx test_ctx{fe::testing::test()};
    crucible::test::TcpSocket const socket = crucible::test::open_tcp_socket(test_ctx);
    CRUCIBLE_TEST_ASSERT(kTest, socket.is_open());

    cntp::SocketFd const fd = ::fixy::net::share_socket(socket.ref());
    cntp::PositiveRtoMinUsec const rto = take(cntp::admit_rto_min_usec(10000));
    auto set = cntp::set_socket_rto_min_usec(test_ctx, fd, rto);
    if (set.is_err()) {
        cntp::IncastError const refusal = error_of(std::move(set));
        CRUCIBLE_TEST_ASSERT(kTest, refusal == cntp::IncastError::SetRtoMinFailed
                                        || refusal == cntp::IncastError::UnsupportedRtoMinSockOpt);
        ::fixy::report(::fixy::Sink::Out, "  test_live_rto_if_available: SKIPPED\n");
        return;
    }

    ::fixy::check::pass(kTest, "  test_live_rto_if_available: PASSED\n");
}

}  // namespace

int main() {
    static_assert(sizeof(cntp::PositiveCreditBytes) == sizeof(std::uint32_t));
    static_assert(sizeof(cntp::PositiveRtoMinUsec) == sizeof(std::uint32_t));
    static_assert(sizeof(cntp::DeclaredIncastConfig) == sizeof(cntp::IncastConfig));
    static_assert(std::is_trivially_copy_constructible_v<cntp::IncastConfig>
                  && std::is_trivially_destructible_v<cntp::IncastConfig>);
    static_assert(!std::is_trivially_copyable_v<cntp::IncastConfig>,
                  "a refined field must keep a byte copy from building a config");
    static_assert(std::same_as<cntp::DeclaredIncastConfig::tag_type, cntp::declared::Incast>);
    static_assert(::fixy::KeyedTag<cntp::declared::Incast>);
    static_assert(cntp::CtxFitsIncastConfigure<::fixy::ColdInitCtx>);
    static_assert(cntp::CtxFitsIncastConfigure<::fixy::BgDrainCtx>);
    static_assert(!cntp::CtxFitsIncastConfigure<::fixy::HotFgCtx>);
    static_assert(cntp::CtxFitsIncastCredit<::fixy::BgDrainCtx>);
    static_assert(!cntp::CtxFitsIncastCredit<::fixy::HotFgCtx>);
    static_assert(cntp::CtxFitsIncastApply<::fixy::InitLoadCtx>);
    static_assert(!cntp::CtxFitsIncastApply<::fixy::ColdInitCtx>,
                  "a context without Block can neither read the algorithm list nor set a socket option");

    ::fixy::report(::fixy::Sink::Out, "test_cntp_incast_control:\n");
    test_admission_and_names();
    test_config_minting();
    test_default_config_keeps_the_algorithm();
    test_credit_pacing_state();
    test_live_rto_if_available();
    ::fixy::check::pass(kTest, "test_cntp_incast_control: all PASSED\n");
    return 0;
}

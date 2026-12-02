#include <crucible/cntp/CongestionControl.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include "tcp_socket.h"
#include <cstdio>
#include <type_traits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace cntp = crucible::cntp;
namespace fe = ::foundation::effects;

namespace {

struct UserCc {
    static consteval ::fixy::TextView congestion_control_name() noexcept { return "user_cc"; }
};

// True when the test runs under the emulator of a cross build, qemu user mode
// (test/CMakeLists.txt sets the definition).
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

// True when the emulator refused the name of choice.  qemu user mode gives
// TCP_CONGESTION the four bytes of an int, so a name of more than four
// characters reaches the kernel cut, and the kernel answers enoent.  A real
// kernel takes each name of its list.
[[nodiscard]] bool is_emulator_refusal(::fixy::InitLoadCtx const& load, cntp::SocketFd fd,
                                       cntp::DeclaredCcChoice const& choice) {
    if (!kIsUnderEmulator) return false;
    return ::fixy::net::set_tcp_congestion(load, fd, choice.value().kernel_name.view())
               .err()
               .value_or(::foundation::os::Errno{})
        == ::foundation::os::Errno::enoent;
}

// The value of a call that succeeds in this test.
template <class Value>
Value take(::fixy::Result<Value, cntp::CcError> result) {
    return std::move(result).expect("the call succeeds in this test");
}

// The error of a call that fails in this test.  A call that succeeds ends
// the process.
template <class Value>
cntp::CcError error_of(::fixy::Result<Value, cntp::CcError> result) {
    return std::move(result).err().expect("the call fails in this test");
}

void test_name_admission() {
    cntp::KernelCcName const cubic = take(cntp::KernelCcName::from("cubic"));
    CRUCIBLE_TEST_ASSERT(kTest, cubic.view() == "cubic");
    // The name of a literal passes the same check at compile time.
    cntp::KernelCcName const literal = cntp::kernel_cc_name("cubic");
    CRUCIBLE_TEST_ASSERT(kTest, literal.view() == "cubic");

    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::KernelCcName::from("cu bic")) == cntp::CcError::InvalidAlgorithmName);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::KernelCcName::from("Cubic")) == cntp::CcError::InvalidAlgorithmName);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::KernelCcName::from("")) == cntp::CcError::InvalidAlgorithmName);

    // A name of max_bytes - 1 characters fits beside its zero, and one more
    // character does not.
    cntp::KernelCcName const longest = take(cntp::KernelCcName::from("0123456789abcde"));
    CRUCIBLE_TEST_ASSERT(kTest, longest.view().size() == cntp::KernelCcName::max_bytes - 1);
    CRUCIBLE_TEST_ASSERT(kTest,
                         error_of(cntp::KernelCcName::from("0123456789abcdef")) == cntp::CcError::InvalidAlgorithmName);

    ::fixy::check::pass(kTest, "  test_name_admission:                     PASSED\n");
}

void test_availability_parse_and_recommendation() {
    // The kernel calls the first BBR version "bbr" outright, and
    // "bbr3" is a separate out-of-tree name.  Parsing keeps the two
    // apart rather than treating one as a prefix of the other.
    cntp::CcAvailability const parsed = take(cntp::parse_available_congestion_control("reno cubic bbr dctcp vegas\n"));
    CRUCIBLE_TEST_ASSERT(kTest, parsed.contains(cntp::CcAlgorithm::Reno));
    CRUCIBLE_TEST_ASSERT(kTest, parsed.contains(cntp::CcAlgorithm::Cubic));
    CRUCIBLE_TEST_ASSERT(kTest, parsed.contains(cntp::CcAlgorithm::Bbr1));
    CRUCIBLE_TEST_ASSERT(kTest, !parsed.contains(cntp::CcAlgorithm::Bbr3));
    CRUCIBLE_TEST_ASSERT(kTest, !parsed.contains(cntp::CcAlgorithm::Bbr2));
    CRUCIBLE_TEST_ASSERT(kTest, parsed.contains(cntp::CcAlgorithm::Dctcp));

    cntp::DeclaredCcChoice const cross = take(cntp::recommend_cc<cntp::LinkClass::CrossDatacenter>(parsed));
    CRUCIBLE_TEST_ASSERT(kTest, cross.value().algorithm == cntp::CcAlgorithm::Bbr1);
    CRUCIBLE_TEST_ASSERT(kTest, cross.value().kernel_name.view() == "bbr");

    cntp::DeclaredCcChoice const fabric = take(cntp::recommend_cc<cntp::LinkClass::LosslessDatacenterFabric>(parsed));
    CRUCIBLE_TEST_ASSERT(kTest, fabric.value().algorithm == cntp::CcAlgorithm::Dctcp);

    cntp::CcAvailability const bbr3_only = take(cntp::parse_available_congestion_control("reno cubic bbr3\n"));
    CRUCIBLE_TEST_ASSERT(kTest, bbr3_only.contains(cntp::CcAlgorithm::Bbr3));
    CRUCIBLE_TEST_ASSERT(kTest, !bbr3_only.contains(cntp::CcAlgorithm::Bbr1));
    cntp::DeclaredCcChoice const bbr3_cross = take(cntp::recommend_cc<cntp::LinkClass::CrossDatacenter>(bbr3_only));
    CRUCIBLE_TEST_ASSERT(kTest, bbr3_cross.value().algorithm == cntp::CcAlgorithm::Bbr3);
    CRUCIBLE_TEST_ASSERT(kTest, bbr3_cross.value().kernel_name.view() == "bbr3");

    cntp::CcAvailability const bbr2_only = take(cntp::parse_available_congestion_control("reno cubic bbr2\n"));
    cntp::DeclaredCcChoice const bbr2_cross = take(cntp::recommend_cc<cntp::LinkClass::CrossDatacenter>(bbr2_only));
    CRUCIBLE_TEST_ASSERT(kTest, bbr2_cross.value().algorithm == cntp::CcAlgorithm::Bbr2);

    cntp::CcAvailability const legacy = take(cntp::parse_available_congestion_control("reno cubic\n"));
    cntp::DeclaredCcChoice const fallback = take(cntp::recommend_cc<cntp::LinkClass::CrossDatacenter>(legacy));
    CRUCIBLE_TEST_ASSERT(kTest, fallback.value().algorithm == cntp::CcAlgorithm::Cubic);

    // Runs of spaces, a list with no final newline and a custom module parse.
    // A name that is no kernel name refuses the list.
    cntp::CcAvailability const spaced = take(cntp::parse_available_congestion_control("  reno\t\tuser_cc  vegas"));
    CRUCIBLE_TEST_ASSERT(kTest, spaced.contains(cntp::CcAlgorithm::Reno));
    CRUCIBLE_TEST_ASSERT(kTest, spaced.contains(cntp::CcAlgorithm::Vegas));
    CRUCIBLE_TEST_ASSERT(kTest, !spaced.contains(cntp::CcAlgorithm::Custom));
    CRUCIBLE_TEST_ASSERT(kTest, !take(cntp::parse_available_congestion_control("")).contains(cntp::CcAlgorithm::Cubic));
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::parse_available_congestion_control("reno Cubic\n"))
                                    == cntp::CcError::InvalidAlgorithmName);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::algorithm_from_kernel_name("0123456789abcdef"))
                                    == cntp::CcError::InvalidAlgorithmName);
    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::algorithm_from_kernel_name("user_cc")) == cntp::CcAlgorithm::Custom);

    ::fixy::check::pass(kTest, "  test_availability_parse_and_recommendation: PASSED\n");
}

void test_mint_surfaces() {
    auto cubic = cntp::mint_cc_choice<cntp::CcAlgorithm::Cubic, cntp::LinkClass::CrossDatacenter>();
    static_assert(std::same_as<decltype(cubic), cntp::DeclaredCcChoice>);
    CRUCIBLE_TEST_ASSERT(kTest, cubic.value().algorithm == cntp::CcAlgorithm::Cubic);
    CRUCIBLE_TEST_ASSERT(kTest, cubic.value().kernel_name.view() == "cubic");

    auto custom = cntp::mint_custom_cc_choice<UserCc, cntp::LinkClass::PublicInternet>();
    CRUCIBLE_TEST_ASSERT(kTest, custom.value().algorithm == cntp::CcAlgorithm::Custom);
    CRUCIBLE_TEST_ASSERT(kTest, custom.value().kernel_name.view() == "user_cc");

    ::fixy::check::pass(kTest, "  test_mint_surfaces:                       PASSED\n");
}

void test_live_socket_roundtrip_if_available() {
    ::fixy::InitLoadCtx load{fe::testing::init()};
    crucible::test::TcpSocket const socket = crucible::test::open_tcp_socket(load);
    CRUCIBLE_TEST_ASSERT(kTest, socket.is_open());

    cntp::SocketFd const fd = ::fixy::net::share_socket(socket.ref());

    auto availability = cntp::read_available_congestion_control(load);
    if (availability.is_err()) {
        ::fixy::report(::fixy::Sink::Out, "  test_live_socket_roundtrip_if_available: SKIPPED\n");
        return;
    }

    auto choice = cntp::recommend_cc<cntp::LinkClass::CrossDatacenter>(take(std::move(availability)));
    if (choice.is_err()) {
        ::fixy::report(::fixy::Sink::Out, "  test_live_socket_roundtrip_if_available: SKIPPED\n");
        return;
    }
    cntp::DeclaredCcChoice const chosen = take(std::move(choice));

    auto const set = cntp::set_cc_for_socket(load, fd, chosen);
    if (set.is_err() && is_emulator_refusal(load, fd, chosen)) {
        ::fixy::report(::fixy::Sink::Out,
                       "  test_live_socket_roundtrip_if_available: SKIPPED (qemu-user cuts the name to an int)\n");
        return;
    }
    CRUCIBLE_TEST_ASSERT(kTest, set.is_ok());

    // The kernel echoes back the name it was given, and the reverse
    // mapping is one-to-one per BBR version, so the query returns the
    // algorithm that was set and not a neighbouring one.
    CRUCIBLE_TEST_ASSERT(kTest, take(cntp::query_cc_for_socket(load, fd)) == chosen.value().algorithm);

    cntp::CcSelection const selection = take(cntp::query_cc_selection_for_socket(load, fd));
    CRUCIBLE_TEST_ASSERT(kTest, selection.kernel_name.view().size() != 0);

    ::fixy::check::pass(kTest, "  test_live_socket_roundtrip_if_available: PASSED\n");
}

// Each gated form reaches the kernel and reports the failure of its own
// call.  The empty ref passes the type, and the kernel then refuses its
// descriptor.
void test_gated_forms_report_kernel_refusal() {
    cntp::SocketFd const fd{};

    auto choice = cntp::mint_cc_choice<cntp::CcAlgorithm::Cubic, cntp::LinkClass::CrossDatacenter>();

    // The load context carries IO and Block, so every socket gate below
    // admits it.  The assertions at file scope show which contexts the
    // gate refuses.
    ::fixy::InitLoadCtx load{fe::testing::init()};

    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::set_cc_for_socket(load, fd, choice)) == cntp::CcError::SetSockOptFailed);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(cntp::query_cc_for_socket(load, fd)) == cntp::CcError::GetSockOptFailed);
    CRUCIBLE_TEST_ASSERT(kTest,
                         error_of(cntp::query_cc_selection_for_socket(load, fd)) == cntp::CcError::GetSockOptFailed);

    // The list changes nothing and depends only on the running kernel, so
    // kernel_supports must answer from the same list for every algorithm.
    auto listed = cntp::read_available_congestion_control(load);
    for (auto algo :
         {cntp::CcAlgorithm::Cubic, cntp::CcAlgorithm::Reno, cntp::CcAlgorithm::Bbr1, cntp::CcAlgorithm::Bbr2,
          cntp::CcAlgorithm::Bbr3, cntp::CcAlgorithm::Dctcp, cntp::CcAlgorithm::Vegas}) {
        bool const is_listed =
            listed.match([algo](cntp::CcAvailability const& availability) { return availability.contains(algo); },
                         [](cntp::CcError) { return false; });
        CRUCIBLE_TEST_ASSERT(kTest, cntp::kernel_supports(load, algo) == is_listed);
    }

    ::fixy::check::pass(kTest, "  test_gated_forms_report_kernel_refusal: PASSED\n");
}

}  // namespace

// The gate is checked through the concept rather than by attempting
// the call.  A requires-expression naming the call inside a static
// assertion is a hard error under this compiler instead of a
// substitution failure, so it cannot serve as a negative witness.
static_assert(cntp::CtxFitsSocketOption<::fixy::InitLoadCtx>,
              "The startup load context carries IO and Block, so it may set a socket option.");
static_assert(cntp::CtxFitsSocketOption<::fixy::BgLoadCtx>,
              "The background load context carries IO and Block, so it may set a socket option.");
static_assert(cntp::CtxFitsSocketOption<::fixy::TestRunnerCtx>);
static_assert(!cntp::CtxFitsSocketOption<::fixy::ColdInitCtx>,
              "A cold-init context lacks Block, and a socket option call takes the socket lock.");
static_assert(!cntp::CtxFitsSocketOption<::fixy::BgCompileCtx>,
              "A background-compile context lacks Block, and a socket option call takes the socket lock.");
static_assert(!cntp::CtxFitsSocketOption<::fixy::HotFgCtx>,
              "A hot foreground context must not reach a socket option call.  That is what the gate is for.");
static_assert(!cntp::CtxFitsSocketOption<::fixy::BgDrainCtx>, "A background-drain context carries no IO.");
static_assert(::fixy::fs::CtxFitsFileMint<::fixy::InitLoadCtx, cntp::ProcFileReadMode>,
              "The startup load context carries IO and Block, so it may read the algorithm list.");
static_assert(!::fixy::fs::CtxFitsFileMint<::fixy::ColdInitCtx, cntp::ProcFileReadMode>,
              "A cold-init context lacks Block, so the fs door refuses it the /proc read.");

int main() {
    static_assert(sizeof(cntp::SocketFd) == sizeof(int) + sizeof(std::uint32_t));
    static_assert(sizeof(cntp::DeclaredCcChoice) == sizeof(cntp::CcSelection));
    static_assert(cntp::CcCompatible<cntp::CcAlgorithm::Dctcp, cntp::LinkClass::LosslessDatacenterFabric>);
    static_assert(!cntp::CcCompatible<cntp::CcAlgorithm::Dctcp, cntp::LinkClass::CrossDatacenter>);
    static_assert(cntp::CustomCcModule<UserCc>);
    static_assert(std::is_trivially_copy_constructible_v<cntp::KernelCcName>);
    static_assert(std::is_trivially_copy_constructible_v<cntp::CcSelection>);
    static_assert(std::is_trivially_destructible_v<cntp::CcSelection>);
    static_assert(std::same_as<cntp::DeclaredCcChoice::tag_type, cntp::declared::CcChoice>);
    static_assert(::fixy::KeyedTag<cntp::declared::CcChoice>);

    CRUCIBLE_TEST_ASSERT(kTest, cntp::cc_algorithm_name(cntp::CcAlgorithm::Bbr3) == "bbr3");
    CRUCIBLE_TEST_ASSERT(kTest, cntp::link_class_name(cntp::LinkClass::PublicInternet) == "public-internet");

    ::fixy::report(::fixy::Sink::Out, "test_cntp_congestion_control:\n");
    test_name_admission();
    test_availability_parse_and_recommendation();
    test_mint_surfaces();
    test_gated_forms_report_kernel_refusal();
    test_live_socket_roundtrip_if_available();
    ::fixy::check::pass(kTest, "test_cntp_congestion_control: all PASSED\n");
    return 0;
}

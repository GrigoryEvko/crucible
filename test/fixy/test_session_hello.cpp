// The hello frame of a versioned session (fixy/session/Hello.h).
//
// The golden frame below holds its 32 bytes as literal hex.  A change of the
// session layer that moved one byte of the frame would break the first
// exchange between two builds, so the encoder must give these bytes, and the
// decoder must read them back.  The decoder refuses a short frame, a wrong
// magic, an unknown layout version and a reserved byte that is not zero,
// each with its own reason.

#include <fixy/check/Check.h>
#include <fixy/Ctx.h>
#include <fixy/session/Hello.h>

#include <cstddef>
#include <cstdint>

namespace test_session_hello_types {

namespace s = ::fixy::session;
namespace core = ::foundation::core;

// Versions 2 to 3, and the digest 0x0123456789ABCDEF.
inline constexpr s::HelloFrame kFrame{.versions = s::Versions{.oldest = 2, .current = 3},
                                      .digest = 0x0123456789ABCDEFULL};

inline constexpr s::HelloBytes kGolden{
    std::byte{0x43}, std::byte{0x52}, std::byte{0x55}, std::byte{0x58},  // "CRUX"
    std::byte{0x48}, std::byte{0x45}, std::byte{0x4C}, std::byte{0x4F},  // "HELO"
    std::byte{0x02}, std::byte{0x00},  // layout version 2
    std::byte{0x00}, std::byte{0x00}, std::byte{0x00}, std::byte{0x00},  // reserved
    std::byte{0x00}, std::byte{0x00},  // reserved
    std::byte{0x02}, std::byte{0x00}, std::byte{0x00}, std::byte{0x00},  // oldest 2
    std::byte{0x03}, std::byte{0x00}, std::byte{0x00}, std::byte{0x00},  // current 3
    std::byte{0xEF}, std::byte{0xCD}, std::byte{0xAB}, std::byte{0x89},  // digest, low half
    std::byte{0x67}, std::byte{0x45}, std::byte{0x23}, std::byte{0x01},  // digest, high half
};

// The golden frame with the byte at `place` replaced by `value`.
[[nodiscard]] constexpr s::HelloBytes with_byte(std::size_t place, std::byte value) noexcept {
    return core::build_fixed_array<std::byte, s::hello_frame_size>([place, value](auto run) noexcept {
        std::size_t at = 0;
        for (std::byte& byte : run) {
            byte = at == place ? value : *kGolden.view().get(at).expect("a byte of the golden frame");
            ++at;
        }
    });
}

[[nodiscard]] constexpr bool is_refused_with(s::HelloBytes const& bytes, s::HelloRefusal reason) noexcept {
    auto const decoded = s::decode_hello(bytes.view());
    return decoded.is_err() && decoded.err().expect("the reason of the refusal") == reason;
}

[[nodiscard]] constexpr bool reads_back(s::HelloBytes const& bytes) noexcept {
    if (!s::decode_hello(bytes.view()).is_ok()) return false;
    s::HelloFrame const frame = s::decode_hello(bytes.view()).expect("the frame is valid");
    return frame.versions.oldest == 2 && frame.versions.current == 3 && frame.digest == 0x0123456789ABCDEFULL;
}

static_assert(s::encode_hello(kFrame) == kGolden, "the encoder gives the golden bytes");
static_assert(reads_back(kGolden), "the decoder reads the golden bytes back");

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The same facts at run time, and a frame that is one byte short.
void run_golden_frame() {
    CRUCIBLE_TEST_ASSERT(kTest, s::encode_hello(kFrame) == kGolden);
    CRUCIBLE_TEST_ASSERT(kTest, reads_back(kGolden));
    auto const short_view = kGolden.view().window(0, s::hello_frame_size - 1).expect("a window of the frame");
    auto const decoded = s::decode_hello(short_view);
    CRUCIBLE_TEST_ASSERT(kTest, decoded.is_err()
                                    && decoded.err().expect("the reason of the refusal") == s::HelloRefusal::truncated);
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(with_byte(0, std::byte{0x44}), s::HelloRefusal::wrong_magic));
    // A frame of layout 1 holds a digest of the names of the types, so this
    // build refuses it, and a frame of layout 3 too.
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(with_byte(8, std::byte{0x01}), s::HelloRefusal::unknown_layout));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(with_byte(8, std::byte{0x03}), s::HelloRefusal::unknown_layout));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(with_byte(9, std::byte{0x01}), s::HelloRefusal::unknown_layout));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(with_byte(12, std::byte{0x01}), s::HelloRefusal::reserved_not_zero));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(with_byte(15, std::byte{0x80}), s::HelloRefusal::reserved_not_zero));
    CRUCIBLE_TEST_ASSERT(kTest,
                         is_refused_with(with_byte(16, std::byte{0x04}), s::HelloRefusal::versions_out_of_order));
}

}  // namespace

}  // namespace test_session_hello_types

int main() {
    test_session_hello_types::run_golden_frame();
    ::fixy::check::pass(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}, "test_session_hello: OK\n");
    return 0;
}

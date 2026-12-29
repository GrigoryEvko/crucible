// Negative-compile test.  This file must fail to compile.
//
// The producer of a log outside the base holds a file that owes its close, and its class states no
// annotation of its own.  So the annotation of the class tells nothing, and the members decide.  A
// detach of the session would drop the producer with the open file.
//
// Expected diagnostic: the deleted detach of a session whose Resource owes a consume.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/channels/LocalLogSession.h>
#include <fixy/session/Handle.h>
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {
namespace s = ::fixy::session;

struct [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]] LogFile final {
    LogFile() noexcept = default;
    LogFile(LogFile&&) noexcept {}
    LogFile(LogFile const&) = delete("a file has one owner");
    LogFile& operator=(LogFile const&) = delete("a file has one owner");
    LogFile& operator=(LogFile&&) = delete("a file has one owner for its life");
    ~LogFile() = default;
    void close() && noexcept {}
};
struct FileLog {
    using value_type = int;
    class [[nodiscard]] ProducerEnd {
        LogFile file_{};

    public:
        using channel_type = FileLog;
        static constexpr s::Network session_network = s::Network::Local;
        [[nodiscard]] bool try_append_one_pure(auto const&, int const&) noexcept { return true; }
        void close() && noexcept { std::move(file_).close(); }
    };
    class [[nodiscard]] ConsumerEnd {
    public:
        using channel_type = FileLog;
        static constexpr s::Network session_network = s::Network::Local;
        [[nodiscard]] ::fixy::Option<int> try_drain_one() noexcept { return ::fixy::none; }
    };
};
}  // namespace

int main() {
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto session = s::SessionMintDoor::open_pole<s::DefaultAbandonmentPolicy>(ctx, FileLog::ProducerEnd{});
    std::move(session).detach(s::detach_reason::AsyncCancellation{});
    return 0;
}

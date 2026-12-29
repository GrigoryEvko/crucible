#include <crucible/cntp/PathSwap.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <foundation/Linear.h>

#include <utility>

// The swap detaches the session on the old path, and the old path ends there.
// This old path owes its close, as a socket does, so nobody could close it, and
// the swap refuses it.  commit_sender is deprecated as a stub, and the pragma
// keeps that warning out, so the old path is the one reason this file does not
// compile.

#pragma GCC diagnostic ignored "-Wdeprecated-declarations"

struct [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]] Socketlike final {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int descriptor = 0;
    explicit Socketlike(int opened) noexcept : descriptor{opened} {}
    Socketlike(Socketlike&& other) noexcept : descriptor{other.descriptor} {}
    Socketlike(Socketlike const&) = delete("a descriptor has one owner");
    Socketlike& operator=(Socketlike const&) = delete("a descriptor has one owner");
    Socketlike& operator=(Socketlike&&) = delete("a descriptor has one owner for its life");
    ~Socketlike() = default;
    [[nodiscard]] int close() && noexcept { return descriptor; }
};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int id = 0;
};

int main() {
    namespace cntp = crucible::cntp;
    namespace fe = ::foundation::effects;
    namespace sess = ::fixy::session;

    ::fixy::ColdInitCtx init{fe::testing::init()};
    ::fixy::BgLoadCtx bg{fe::testing::bg()};
    auto swapper = cntp::mint_path_swapper(init);
    auto handle = sess::mint_session<sess::Send<int, sess::End>>(bg, Socketlike{1});
    auto swapped = swapper.commit_sender(bg, std::move(handle), Wire{.id = 2}, cntp::SwapNanoseconds{0});
    static_cast<void>(swapped);
    return 0;
}

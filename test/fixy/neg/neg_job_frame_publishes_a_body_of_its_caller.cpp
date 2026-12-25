// Negative compile test.  This file must fail to compile.
//
// A class of the caller is the Owner of a job frame, so it makes the proofs and the
// keys of the frame itself.  It publishes a named object of its own, which keeps a
// Ref of its own local in a member, and it reads the member after the run.  Only a
// WorkerPool publishes a job, because its join gives a half that nobody reads after
// the run.

#include <fixy/concurrent/WorkerPool.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/os/FpControl.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;
namespace cc = ::fixy::concurrent;

struct Member {};

struct KeepsNumber {
    rig::Element kept{rig::core::none};
    void operator()(Member&) noexcept {
        rig::SharedNumber const local{};
        rig::Element& target = kept;
        target = rig::core::some(rig::core::to(local));
    }
};

struct OwnPool {
    using Frame = cc::JobFrame<Member, OwnPool>;

    [[nodiscard]] static int run() noexcept {
        KeepsNumber body{};
        Member member{};
        Frame frame{};
        ::foundation::SoleWriterProof<OwnPool, cc::FramePublisher> const publisher{};
        frame.publish(Frame::PublishKey{publisher}, body, ::foundation::os::FpControlWord::at_process_start());
        ::foundation::SoleWriterProof<OwnPool, cc::FrameThief> const thief{};
        static_cast<void>(frame.run_stolen(Frame::ThiefKey{thief}, member, 0));
        return body.kept.match([](auto const& number) noexcept { return number->value.load_acquire(); },
                               []() noexcept { return 0; });
    }
};

int main() { return OwnPool::run(); }

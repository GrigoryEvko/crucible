// A PlainFileSystemScope is the one plain file system of its thread, and its end ends
// it.  A copy would end it two times, so the copy is deleted.

#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>

#include <foundation/effects/Effect.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

int main() {
    fixy::TestRunnerCtx const test{eff::testing::test()};
    fs::PlainFileSystemScope const plain = fs::PlainFileSystemScope::arm(test);
    fs::PlainFileSystemScope const copy{plain};
    return 0;
}

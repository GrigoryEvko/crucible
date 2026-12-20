// A RootedPath carries the rights that its locate asked of its root (the root
// set of fixy/os/Fs.h).  A path of a reader cannot make a file, so an open
// that makes its file is refused.

#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>

namespace fs = fixy::fs;

namespace {

using WriteTruncate = fixy::atom::fs::mode<fs::open_mode::WriteTruncate>;

[[maybe_unused]] bool makes(fixy::TestRunnerCtx const& ctx, fs::RootedPath<fs::read_root_rights> const& path) {
    return fs::mint_file_at<WriteTruncate>(ctx, path).is_ok();
}

}  // namespace

int main() { return 0; }

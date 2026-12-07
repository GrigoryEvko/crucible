// Microbench of the full write of fixy/os/Fs.h on one thread.
//
// The row is one call of write_full of one byte on an unnamed regular file of
// /tmp.  A regular file raises no SIGPIPE, so the door makes the write alone,
// with no block of the signal.  The harness prints the percentiles of one call
// and the spread of the row.

#include <fixy/Core.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>

#include <cstddef>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;

// A background context that opens a file and writes to it.
using FileCtx = eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO, eff::Effect::Block>>;

// The wall time of one row, in milliseconds.
constexpr std::size_t kRowWallMs = 2000;

}  // namespace

int main() {
    bench::elevate_priority();
    FileCtx const ctx{eff::testing::bg()};
    fs::DirectoryHandle const tmp =
        fs::open_directory(ctx,
                           fixy::sanitize_path(fixy::mint_tagged<fixy::tags::source::External>(fixy::TextView{"/tmp"}))
                               .expect("/tmp passes the sanitizer"))
            .expect("/tmp opens");
    fs::TemporaryFile const file = fs::mint_temporary_file_at(ctx, tmp.ref()).expect("a file of /tmp").consume();
    fixy::FixedArray<std::byte, 1> const byte{};

    bench::Run run{"write_full of one byte on a regular file"};
    if (int const core = bench::env_core(); core >= 0) static_cast<void>(run.core(core));
    static_cast<void>(run.max_wall_ms(kRowWallMs));
    bench::Report const written =
        run.measure([&] { bench::do_not_optimize(fs::write_full(ctx, file.ref(), byte.view()).is_ok()); });
    written.print_text();
    return 0;
}

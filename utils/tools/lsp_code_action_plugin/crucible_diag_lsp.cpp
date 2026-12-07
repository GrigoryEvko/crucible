// Reads one JSON diagnostic of foundation/diag/JsonEmitter.h on each line of
// standard input, and writes one LSP CodeAction for each line that is not
// empty to standard output.  The exit status is 1 when a read fails or a
// line holds more characters than the buffer of the reader, and 0 at the end
// of the input.

#include "CodeAction.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Stdio.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstddef>

namespace {

namespace lsp = ::crucible::tools::lsp_code_action;

using Reader = ::fixy::os::LineReader<lsp::kMaxLineCharacters>;

// The exit status of each line of standard input, until the end of the input
// or the first error.
[[nodiscard]] int write_each_action(::fixy::InitLoadCtx const& ctx, Reader& reader) noexcept {
    while (true) {
        bool has_ended = false;
        bool has_failed = false;
        reader
            .with_next_line(ctx,
                            [&ctx](::fixy::TextView text) noexcept {
                                if (text.size() == 0) return;
                                lsp::write_lsp_code_action(ctx.cap().alloc, text);
                            })
            .match([&](::fixy::Option<::fixy::Unit> line) { has_ended = line.is_none(); },
                   [&](::fixy::os::LineError error) {
                       has_failed = true;
                       error.match(
                           [](::foundation::os::Errno code) {
                               ::fixy::report(::fixy::Sink::Err,
                                              "crucible_diag_lsp: the read of standard input failed "
                                              "(errno {})\n",
                                              ::foundation::os::error_number(code));
                           },
                           [](::fixy::os::LineTooLong) {
                               ::fixy::report(::fixy::Sink::Err,
                                              "crucible_diag_lsp: a line of standard input holds more "
                                              "than {} characters\n",
                                              lsp::kMaxLineCharacters);
                           });
                   });
        if (has_failed) return 1;
        if (has_ended) return 0;
    }
}

}  // namespace

int main() {
    ::fixy::InitLoadCtx const ctx{::foundation::effects::host::InitOwner::mint_init_context()};
    // The reader holds a buffer of one megabyte, so it lives in a Box of main
    // and not on the stack.  No body reaches it there.
    auto [status, reader] = ::fixy::with_mut(::fixy::mint_box<Reader>(ctx.cap().alloc),
                                             [&ctx](Reader& lines) noexcept { return write_each_action(ctx, lines); });
    static_cast<void>(reader);
    return status;
}

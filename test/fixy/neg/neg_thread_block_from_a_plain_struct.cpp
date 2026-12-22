// mint_thread_block refuses a value that is no context, so no caller starts a
// raw thread with a token of its own.

#include <fixy/os/ThreadBlock.h>

namespace {

struct Token {};

[[maybe_unused]] void attempt(Token const& token) {
    [[maybe_unused]] auto refused = fixy::thread::mint_thread_block(token);
}

}  // namespace

int main() { return 0; }

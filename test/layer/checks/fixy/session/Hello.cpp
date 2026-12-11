// The compile-time checks of fixy/session/Hello.h.

#include <fixy/session/Hello.h>

namespace fixy::session {

// The layout holds 32 bytes, and its fields cover them in order with no gap.
static_assert(HelloBytes::size() == hello_frame_size);
static_assert(hello_layout_at == hello_magic_at + 8 && hello_reserved_at == hello_layout_at + 2
                  && hello_oldest_at == hello_reserved_at + 6 && hello_current_at == hello_oldest_at + 4
                  && hello_digest_at == hello_current_at + 4 && hello_frame_size == hello_digest_at + 8,
              "the magic, the layout version, the reserved bytes, the two versions and the digest cover the frame");
static_assert(encode_hello(HelloFrame{}).size() == hello_frame_size);

}  // namespace fixy::session

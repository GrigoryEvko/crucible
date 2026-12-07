// A function with internal linkage that holds a static local carries the
// marker CRUCIBLE_PROCESS_WIDE.  The marker states the attribute visibility
// default, so that each library shares the one local.  GCC refuses that
// attribute on a function with internal linkage (-Wattributes, an error of
// each build), so a static function cannot carry the marker.
#include <foundation/Platform.h>

CRUCIBLE_PROCESS_WIDE static int next_marked_id() noexcept {
    static int last = 0;
    last += 1;
    return last;
}

int main() { return next_marked_id(); }

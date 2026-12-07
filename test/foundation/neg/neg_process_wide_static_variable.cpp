// A variable with internal linkage carries the marker CRUCIBLE_PROCESS_WIDE.
// The marker states the attribute visibility default, so that each library
// shares one object.  GCC refuses that attribute on a declaration with
// internal linkage (-Wattributes, an error of each build), so a static
// variable cannot carry the marker.
#include <foundation/Platform.h>

CRUCIBLE_PROCESS_WIDE static int marked_count = 0;

int main() { return marked_count; }

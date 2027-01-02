#pragma once

// Whether ThreadSanitizer watches the program of a test.
//
//   kIsUnderThreadSanitizer   true in the tsan build
//
// ThreadSanitizer makes each access of memory some times slower, and it keeps records of its own for each byte that a thread
// wrote, for the life of the process.  It finds races between threads alone.  So a program of one thread takes fewer steps
// there, and a program of some threads holds fewer bytes.

namespace crucible::test {

#if defined(__SANITIZE_THREAD__)
inline constexpr bool kIsUnderThreadSanitizer = true;
#else
inline constexpr bool kIsUnderThreadSanitizer = false;
#endif

}  // namespace crucible::test

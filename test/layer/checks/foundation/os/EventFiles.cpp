// The compile-time checks of foundation/os/EventFiles.h.

#include <foundation/os/EventFiles.h>

#include <type_traits>

namespace foundation::os {

// The files belong to the table of one thread, so the object stays in the frame of that thread.
static_assert(!std::is_copy_constructible_v<EventFiles> && !std::is_move_constructible_v<EventFiles>);
static_assert(!std::is_copy_assignable_v<EventFiles> && !std::is_move_assignable_v<EventFiles>);

// The waker goes through one atomic cell, so it has no padding and at most eight bytes.
static_assert(sizeof(EventWaker) == 8 && std::has_unique_object_representations_v<EventWaker>);

// The thread copies no message queue and no file of NFS, SMB, CIFS, Lustre, Ceph or FUSE, and no file of a kind that
// nobody named.
static_assert(!is_copy_harmless(FileSystemType{0x19800202}) && !is_copy_harmless(FileSystemType{0x6969})
              && !is_copy_harmless(FileSystemType{0xfe534d42}) && !is_copy_harmless(FileSystemType{0xff534d42})
              && !is_copy_harmless(FileSystemType{0x0bd00bd0}) && !is_copy_harmless(FileSystemType{0x00c36400})
              && !is_copy_harmless(FileSystemType{0x65735546}) && !is_copy_harmless(FileSystemType{0}));
static_assert(is_copy_harmless(FileSystemType::pipes) && is_copy_harmless(FileSystemType::sockets)
              && is_copy_harmless(FileSystemType::terminals) && is_copy_harmless(FileSystemType::tmpfs));

// A sleep that found nothing ended at its time.
static_assert(EventSleep{}.end == EventSleepEnd::time_over && EventWaker{}.thread == 0);

}  // namespace foundation::os

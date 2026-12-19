// A reservation refuses its decommits only with the key that the test door
// of fixy/os/DecommitRefusal.h makes, so a call of the reservation with no
// key does not compile.

#include <foundation/os/PageSource.h>

[[maybe_unused]] static void refuse(::foundation::os::Reservation& reservation) { reservation.refuse_decommits(); }

int main() { return 0; }

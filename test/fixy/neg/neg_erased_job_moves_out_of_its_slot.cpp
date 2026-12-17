// Negative compile test.  This file must fail to compile.
//
// An erased job holds the address of a body in the frame of a join, so it
// lives in its slot and does not move.  A moved job could outlive its body in
// a channel or a Box, and a job that a move left behind would stay runnable.
//
// Expected diagnostic: the deleted move of ErasedJob, with its reason.

#include <fixy/concurrent/ErasedJob.h>

#include <utility>

struct MovedJobWorker {};

void move_out_of_the_slot(::fixy::concurrent::ErasedJob<MovedJobWorker>& job);

void move_out_of_the_slot(::fixy::concurrent::ErasedJob<MovedJobWorker>& job) {
    ::fixy::concurrent::ErasedJob<MovedJobWorker> moved{std::move(job)};
    static_cast<void>(moved);
}

int main() { return 0; }

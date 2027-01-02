#pragma once

// The door that starts the threads of the base and joins them.
//
// A task is the address of a frame and the function that runs the task from
// that frame.  run_thread_tasks starts one thread for each task, runs the task
// on its thread, and joins each thread before it returns.  The door calls
// pthread_create through fixy/os/RawThread.h, whose source is the one owner
// of <pthread.h>, and it joins through pthread_join (the end of a thread).  It
// uses no std::thread, no mutex, no condition variable and no thread key.  It
// joins with the cancellation of
// the calling thread off, so no call of the door is a cancellation point.  The
// list of the caller holds each task, so the door allocates nothing.
//
// Options
//     Each thread of one call gets the options of the call: the size of its
//     stack, the size of the guard area below the stack, its name and its
//     CPUs.  The defaults do not read the environment.  The stack has 8 MiB,
//     which is the stack of a thread under the default RLIMIT_STACK of Linux,
//     and the guard has one page of 4 KiB.  glibc rounds the guard up to the
//     page size of the host.  A guard of zero bytes is refused, because a
//     stack with no guard lets an overflow write over other memory with no
//     signal.  An empty name keeps the name of the thread that starts the new
//     thread, and an empty mask keeps its CPUs.  A new thread takes its name
//     before its task runs, and it takes its CPUs when it starts.  The door
//     records no pin event for those CPUs, so no CpuPinned proof of
//     fixy/os/CpuPinned.h is in force on the thread until it pins through
//     fixy/os/Sched.h.
//
//     The placement tells how the threads share the mask.  SharedMask gives
//     each thread each CPU of the mask, and the scheduler places them.
//     OneCpuEach gives the thread of the task k only the CPU k of the mask,
//     in ascending order of the CPUs, modulo the count of the CPUs.  So no
//     two of the first tasks, up to that count, share a CPU.  On isolated
//     CPUs, such as the cores of a bench, no load balancer moves a thread, and
//     a thread with a mask of several CPUs stays on the CPU of the thread that
//     starts it.  There, OneCpuEach is the only way to run the threads of one
//     call on more than one CPU.  The placement of an empty mask changes
//     nothing.
//
// Threads that talk
//     Two bodies of one call of run_joined talk when each owns an end of one
//     channel type (fixy/os/TalkingBodies.h).  The door puts the threads of such
//     bodies onto the CPUs of one L3 group with a free core for each of them, so
//     each wake finds an idle CPU near the data.  fixy/concurrent/ThreadPlaces.h
//     states the rule and the cases in which Linux chooses.  Options with a mask take
//     the place of the rule.
//
//     A thread with a place can start threads of its own.  They start from the CPUs
//     that the first starter could use (ThreadPlace::allowed), so the masks do not
//     become narrower from start to start.  When code changes the mask of the thread
//     after its start, that mask counts.  The stages of a pipeline and a program that
//     the thread starts begin from the same CPUs (fixy/os/StarterCpus.h).
//
//     The place reaches each thread that other code starts from such a thread, such as
//     the threads of a library with a pool of its own.  They keep the CPUs of the one L3
//     group for their life, also after the call.  The door cannot see them.  So a caller
//     whose body starts them gives the call ThreadOptions with the mask of its own CPUs.
//     Then no thread of the call gets a place.
//
// Start near the starter
//     Each other thread begins on a CPU of the L3 group of its starter, and then it
//     can use each CPU of its starter.  So it starts beside the data that its starter
//     wrote, and the kernel wakes no far CPU for it.  Its mask is wide from then on,
//     because a thread that is alone in a full L3 group would wait there while other
//     CPUs are idle.  When a call starts more threads than the group has cores, the
//     rest begins on the node.  Before the load of the host facts, and with a mask in
//     the options, Linux and the options choose.
//
//     Threads whose data does not fit one L3 cache read it from the memory, and the
//     links of one L3 group carry less than the links of the host.  So such threads
//     begin where Linux puts them (ThreadBegin::Anywhere).  The loops and the spawns of
//     fixy/concurrent/Spawn.h know their bytes, and ParallelismRule chooses for them.
//     The caller of a door of this header states ThreadOptions::begin itself.  Four
//     threads that sum an array of 256 MiB take 7.6 ms near their starter and 6.2 ms
//     anywhere, on a host with 16 MiB in each L3 cache.  For an array of up to 14 MiB, the
//     start near the starter takes 24 to 35 % less time (kNearStartEighths of
//     fixy/concurrent/ParallelismRule.h).
//
//     The starter takes the mask of its threads for the time of the starts, because
//     a new thread takes the mask of the thread that starts it (fixy/os/StarterMask.h).
//     Then the starter has its own mask again.  Each change of the mask ends the pin
//     proofs of the starter (fixy/os/CpuPinned.h).  A starter with one CPU keeps them,
//     because its threads begin on that CPU too.
//
// Scheduling policy
//     A new thread takes the scheduling policy of the thread that starts it,
//     apart from a real-time policy.  Under SCHED_FIFO or SCHED_RR of the
//     starter, the new thread starts with SCHED_OTHER and the priority 0.  A
//     new thread spins at its start gate before it sleeps there, and it can
//     share the one CPU of its starter.  With a real-time policy of equal
//     priority, the spin would hold that CPU, and the starter could not run
//     again to open the gate.  A body
//     that needs a real-time policy sets it itself through fixy/os/Sched.h,
//     after its gate.  SCHED_BATCH and SCHED_IDLE stay, because the kernel
//     refuses an unprivileged move from SCHED_IDLE to SCHED_OTHER with eperm.
//     The door reads the policy of the starter at each start (start_policy_of).
//
// Floating-point control
//     A new thread starts with the floating-point control of the thread that
//     starts it, because pthread_create copies it.  So the threads that a
//     thread starts inside a frame of foundation/os/FpControl.h compute in the
//     mode of the frame.  The control of a thread that lives longer than the
//     frame stays.  So a pool gives each job the control of the thread that
//     gave it away (the mode of a job of fixy/concurrent/WorkerPool.h).
//
// Errors
//     A start that fails before the first thread runs is the error of the
//     Result, with the error number of the call that failed: eagain when the
//     process or the host has no resources for one more thread, enomem when the
//     kernel refuses the memory of its alternate stack or the C library has no
//     room for the handlers of a fork, eperm when
//     the caller has no permission for an option, einval for an option that
//     is not valid, and the error of the read of the policy of the starter.
//     No thread of the call runs then.  When a body or a
//     continuation of the call holds a linear value, the error is a
//     RefusedStart: the error number and each part of the call, which no door
//     ran, so no door drops a linear value in silence.  The caller starts a
//     part again, or ends it through end_unrun_body of foundation/Linear.h
//     with a reason.  The error of each other call is the error number
//     (start_error_t).  A start that fails after other threads of the call
//     started gives the same error, and no task of the call runs then: each
//     new thread waits at the start gate of its task before it runs the task.
//     The door opens each gate when each thread of the call has started.
//     When a start fails, the door closes the gate of each started thread,
//     each such thread ends with no task, and the door joins it.  So a started
//     task never waits for a task that did not start.  A join whose sleep
//     fails ends the process, because the door started and joins each thread
//     one time.
//
// Wait at a start gate
//     A new thread spins at its gate for kShortSpin of
//     foundation/os/WaitBudget.h, about one wake cost, so a gate that opens at
//     once costs no call of the kernel.  Then it sleeps on the word of the gate,
//     whose protocol loses no wake (SleeperWord of foundation/os/SleeperWord.h).
//     A start can take long while the door starts the other threads of the call,
//     such as under ThreadSanitizer or on a loaded host, and a spin for that whole
//     time would burn the CPU that the door needs.  The door that opens or closes
//     a gate makes a system call only when the thread sleeps there.  A start is
//     cold, so the wait is on no hot path.
//
// End of a thread
//     Each thread starts joinable, and the task holds its handle.  A join is one
//     sleep in pthread_join: until the kernel clears the thread id of the thread
//     at its exit and wakes the futex of that word.  Before that, the thread
//     ended its body and ran the destructors of its thread storage and of its
//     thread keys, and the hooks of the base are one of them
//     (foundation/os/ThreadExit.h).  So a join returns after each piece of state
//     of the base of the thread has ended, and the slot of the thread is free.
//     It returns also when the body ends its thread itself, through pthread_exit
//     or a cancel, because no code of the base on the thread has to tell its end.
//     Such a body skips the end of its duty, and the exit hook then gives its heap
//     back (the life of a heap of foundation/alloc/Root.h).
//     A slow destructor costs the joiner no CPU time, and the sleep has no limit.
//
//     Two last acts follow a body that returns.  When the C library refused a
//     hook of the base, the thread runs the hooks that wait.  Then it turns its
//     cancellation off.  A late cancel would act in the destructor of a thread
//     key, and the C library then runs no destructor more, so the thread would
//     keep its heap and its slot.
//
//     Each library that holds the base stays loaded (nodelete), so a dlclose
//     cannot unmap the code of the start function or of a hook under a thread
//     that has not ended.
//
//     The join frees the record of the thread and puts its stack into the stack
//     cache of glibc.  The cache takes a stack for a new thread only after the
//     kernel cleared the thread id of the ended one, so no new thread runs on a
//     stack that an old thread still uses.  It holds at most the tunable
//     glibc.pthread.stack_cache_size, 40 MiB, and glibc unmaps the stacks past
//     it.
//
//     The join does not give a process of one thread.  The kernel clears the
//     thread id before it takes the thread out of the process, so
//     /proc/self/task and the count of RLIMIT_NPROC can hold the thread for
//     some time after the join.
//
//     When the base starts its threads with a clone of its own, the kernel
//     clears a thread id word of the base at the exit of a thread and wakes
//     its futex.  That form needs neither glibc nor a pidfd, and it replaces
//     the sleep in pthread_join then.
//
// Wait of the caller
//     A start calls pthread_create.  A join first posts the open envelopes of
//     the heap of the caller, because the sleep can last for the life of the
//     other thread, and a freed block in an open envelope would wait as long
//     (foundation/alloc/Outbox.h).  Then it sleeps in pthread_join, with no spin
//     before that sleep.  run_joined holds the caller from
//     the first start to the last join.  So the caller cannot open a gate of
//     its bodies between the starts and the joins, and bodies that wait for
//     each other need a wait of their own.  run_beside and run_beside_each run
//     a continuation on the caller between the starts and the joins.
//
//     A spin of a body is correct only when each body has a CPU of its own,
//     such as through OneCpuEach over one CPU for each body.  On a CPU that
//     two bodies share, a spin holds the CPU until the scheduler ends its time
//     slice, some milliseconds, while the body that it waits for cannot run.
//     Bodies that can share a CPU wait with SpinFor of
//     fixy/concurrent/EventCount.h, which parks after its time.
//
// Alternate stack
//     Each thread that the door starts holds a ThreadSignalStack of
//     fixy/os/Signal.h while its task runs.  The handler of a fatal signal
//     then runs on that stack, also when the task overflows its own stack.
//     The starter maps the memory of the stack before it starts the thread, and
//     the task holds it.  So a refused map is an error of the start: enomem, such
//     as at the most mappings of the process.  The thread puts back its earlier
//     alternate stack when its task returns, and the join unmaps the memory.  A
//     body that ends its thread itself, through pthread_exit or a cancel, thus
//     leaves no map.  A thread that the base does not start gets no alternate stack
//     from the door.  The stack costs six system calls for each thread: mmap and
//     mprotect of the starter, three calls of sigaltstack of the thread, and munmap
//     of the joiner.  A start that gives the thread such a stack itself
//     (gives_signal_stack() of fixy/os/RawThread.h) has none of these maps, and the
//     thread keeps that stack until its end.
//
// Timer slack
//     The kernel can end a sleep later than its deadline by the timer slack of
//     the thread, so that one interrupt ends more than one sleep.  The preset of
//     Linux is 50 microseconds, which is long beside a deadline of the base.  So
//     each thread of the door takes a slack of one nanosecond before its task
//     runs, with one call of prctl.  Threads that sleep together on one CPU then
//     take more interrupts.  A thread that the base does not start keeps its
//     slack.  A new thread has the slack of the thread that starts it, so a
//     thread that a body starts through another library has the slack of the
//     body.  A thread of a real-time policy has no slack, and the call changes
//     nothing for it.
//
// Threads of a call
//     A door takes ThreadOptions, and each thread of the call starts and ends in the call.
//     It can also take the owner of some parked threads, ParkedThreads of
//     fixy/os/ParkedThreads.h.  The threads then stay for the next call, and a call of
//     bodies that wait on each other starts no thread.  The doors are the same:
//     run_joined, run_beside, run_beside_each, run_beside_rights and
//     mint_permission_fork of fixy/concurrent/PermissionFork.h.  That header says what a
//     body finds on such a thread, and why the caller names the owner.
//
// Owned thread
//     start_thread_task starts the thread of one task, and join_thread_task
//     joins it later through the handle in the task.  The two are the door
//     of the OwnedThread of fixy/os/OwnedThread.h, which holds the task, the
//     name and the body in a frame of its own.  The errors of a start and of
//     a join are the errors above.
//
// Fork hook
//     run_in_fork_child registers a function that the child of a fork runs
//     before fork returns in the child, as a child hook of the fork door of
//     foundation/os/Fork.h.  A child has only the thread that called fork, so
//     a hook can drop the state of the other threads of the parent.
//
// Context of a body
//     A body of run_joined takes no argument, or the context of its thread as
//     its one parameter.  A body that needs a context takes it there and
//     captures none, so no context of one thread reaches the body through a
//     capture (foundation/Closure.h).  The thread of a body mints the context
//     of that body from the context of the call, and gives it to the body
//     only: body_context_t<Ctx, Site, I>, the row of the context of the call
//     and the brand child_thread<brand of the caller, Site, I>
//     (foundation/effects/Ctx.h).  The context of the body exists only on its
//     thread, and the context of the call never leaves the caller.  Site is
//     the scope brand of the call, a defaulted last template parameter, so
//     the bodies of two call sites have two brands, and the result of the
//     call holds no value of the brand (foundation/core/ScopeMint.h).
//
//     A brand is a type, so it tells apart the bodies of two call sites and
//     the bodies of two indexes of one call.  It does not tell apart two runs
//     of one call site: the bodies of the same index of a call in a loop have
//     one brand.  The context of a body proves a thread of that body of that
//     call site, not one thread.
//
// Holders of a body
//     A door mints no key for a body.  A body that opens frames of an owner
//     holds a holder of its own key (Keyed of foundation/core/Keyed.h): it
//     builds the holder in place, or it owns a Box of a class that holds one.
//     A body can borrow a holder of the caller, and the closure check refuses
//     a second thread that can write the holder at the same time (the closure
//     of a body).  A frame body of a holder that starts a thread for a body
//     that reaches the holder meets the gate of that frame, which refuses each
//     body that reaches the holder.  So no thread of a door opens a second
//     frame of a holder whose frame is open.
//
// Bodies by move
//     run_joined, run_joined_raw_probe and run_beside take each body as an
//     rvalue, and they move each body into a parameter by value of the frame of
//     the door before the first start.  So two bodies are two objects, also
//     when the caller moves one object two times, and no two threads call one
//     object.  A body that the caller names as an lvalue meets a deleted
//     overload with the reason.  Without it, one mutable body given two times
//     would write its own captures from two threads.  Each body then moves
//     into a FrameSlot of the frame.  The thread of a body takes it out of its
//     slot and gives it to the once door call_once of foundation/Linear.h,
//     which owns it, calls it one time and ends it.  A continuation goes
//     through the once door too.  After the join, expect_taken checks each
//     slot, and the end of a full slot ends the process: the door drops no
//     body.  The body owns each value that it captures by value, and it
//     consumes each linear one on each path (the kind capture-unconsumed of
//     the rule must-consume).  A body that the caller reads after the call
//     gives that value back as its result (the results).
//
// Results
//     A body of run_joined gives a value, or gives nothing.  Each thread
//     writes the value of its body into a slot of its own in the frame of
//     the call, and the join orders that write before the read of the
//     caller.  The call then gives a Record of the value of each body, in the
//     order of the bodies, with Unit for a body that gives nothing.  When no
//     body gives a value, the call gives Unit.  So a body needs no slot of
//     its caller for its result.  A value crosses from the thread of its body
//     to the caller, so it is Sendable.  Each borrow in it is a loan of a call
//     (BorrowsOnlyFromCalls of foundation/core/Choice.h).  Such a call encloses
//     the call of the door, so its loan outlives the join.  Sendable refuses a
//     loan through which one can write its object, unless two threads can write
//     the object at the same time, as an Atomic.  The result of the door names
//     no value of its own call (LeavesScope of foundation/core/ScopeMint.h).
//     The slot takes the value by an assignment of an Option, so a linear value
//     is refused.
//
// Stores of a body
//     A body can write an object of its caller that it captures, where the
//     closure check admits the capture (the closure of a body).  It stores no
//     borrow there.  The stack of its thread ends before the call returns, so
//     a borrow of an object of the body would dangle in the object of the
//     caller.  A continuation runs in a frame that also ends before the call
//     returns.  So run_joined, run_beside and run_beside_each refuse a body
//     and a continuation with a capture that can keep a borrow
//     (StoresNoBorrowOutside of foundation/core/CaptureStore.h), as each frame
//     door does.  A deleted twin of each door gives the reason.  The threads of
//     run_beside_each call one object, so its body has the refusal of the
//     closure check, which also reads the mutable members of the object.  The
//     check reads types and not stores, so it also refuses a capture by reference of
//     a large object that holds a borrow.  Such a body captures the parts that
//     it uses, or it calls the object through a class whose doors take no
//     borrow (synchronized_by_proof of foundation/core/TypeParts.h).
//
// Channel of another body
//     One body can hold a side of a channel while another body of the same call
//     owns the channel, such as through a Box.  The owner can see the end of the
//     other side and end the channel before the last touch of that side.  So
//     each door that runs two bodies of its caller at the same time refuses that
//     pair (EndNoChannelOfAnother of foundation/core/ChannelOwner.h).  The owner
//     stays in the frame around the call, which ends after the join.  The doors:
//       - run_joined, run_beside, run_beside_each and run_beside_rights here.  A
//         right of run_beside_rights counts as a body.
//       - mint_permission_fork of fixy/concurrent/PermissionFork.h, and thus the
//         threads of mint_spawn and the fork of a session.
//       - join of a worker of fixy/concurrent/WorkerPool.h.
//     These doors ask nothing:
//       - run_joined_raw_probe, which asks no fact of the state that its bodies
//         share (the raw probe).
//       - A loop of a pool or of mint_parallel_for.  Its threads call one const
//         object, so no thread moves an owner out of the captures of that object.
//       - A run of a pipeline, with its start call.  Its stages hold handles, and
//         the frame door that gave a handle refused an owner of the channel in its
//         body, which holds the whole run.
//
// Closure of a body
//     run_joined checks each body with check_closure of foundation/Closure.h,
//     and a refusal is a static_assert whose message is the verdict.  One
//     body crosses to one thread while the caller waits, so its policy is
//     joined_sole_policy (SoleThread).  Two or more bodies run at the same
//     time, so each has joined_concurrent_policy (ConcurrentThreads).  The
//     check reads each body alone, so two bodies that reach one object
//     through two borrows are each refused where a borrow is not
//     Synchronized: the check fails closed.
//
// Gate
//     run_joined takes a context that owns Bg or Init, the authority to start
//     threads, and that owns Alloc, because the join posts the open envelopes
//     of the heap of the caller (the wait of the caller).  The list form and the
//     owned form in detail take the tag of Alloc and have no gate of
//     their own.  Their callers in the base hold the gate: the fork of
//     fixy/concurrent/PermissionFork.h, the parallel loop of
//     fixy/concurrent/Spawn.h, the pipeline of fixy/concurrent/Pipeline.h and
//     the mint of fixy/os/OwnedThread.h.  run_in_fork_child changes the process
//     for each fork after it, so it takes a context that owns Init.
//
// Raw probe
//     run_joined_raw_probe is run_joined for a test that probes raw behavior,
//     such as the memory orders of an atomic.  Its bodies share plain state,
//     and the order of the probe publishes it.  No type can state that, so the
//     door does not ask the transfer facts of the state that its bodies share.
//     It also refuses no store of a borrow, because a probe of a queue or of a
//     cache puts an object of its caller into it.  So a body of a probe keeps
//     no borrow of its own frame there, and no check tells it.  The door still
//     refuses a captured context (foundation/Closure.h).  The second context
//     owns Test, which only the testing door of foundation/effects/Effect.h
//     gives, so code that ships cannot call it.  The reason is a string
//     literal, which names the probe at the call.
//
// Thread beside the caller
//     run_beside starts one thread that runs the body, runs the continuation
//     on the calling thread at the same time, and joins the thread when the
//     continuation returns.  So the body ends before the call returns, and it
//     can borrow the locals of the caller.  The continuation gets no owner of
//     the thread, so no thread leaves the call.  The body moves into the frame
//     of the door (the bodies by move), and the door takes the continuation by
//     value, so the continuation cannot reach the object of the body while
//     the thread calls it.  The body takes no argument
//     or the context of the call, as a body of run_joined does, and the
//     values of the body and of the continuation come back as the results
//     tell.
//
//     The policy of the body is BesideCaller (foundation/Closure.h, rule 8),
//     which is stricter than the policy of run_joined.  In run_joined the
//     caller waits, so a body can read a Shareable object through a reference
//     to const.  Beside the caller, the continuation runs at the same time
//     and can write each object of the frame, also one that the body reads
//     through a reference to const, and the check cannot see that alias.  So
//     each borrow of the body is Synchronized, such as an Atomic, and each
//     value of the body is SendableBeside (foundation/Transfer.h): a value
//     that refers to an object of the frame, such as a View, refers only to a
//     Synchronized object.  The end of a channel moves into the body, and the
//     body ends it.  The door checks its body with check_closure under
//     beside_caller_policy, and the verdict is the message of a refusal.
//
//     run_beside_each is the counted form.  It starts count threads, and each
//     thread calls one shared body with its index, from 0 to count less one.
//     The continuation runs on the calling thread at the same time, and the
//     door joins each thread when the continuation returns.  The threads call
//     one object at the same time, so the policy beside_each_policy also asks
//     each value of the body to be Shareable, and a linear body is refused
//     because the door calls it more than one time.  A body that owns a
//     linear value, such as the one consumer of a channel, goes to run_beside,
//     and the continuation of that call can run the counted form.  The body
//     gives no value: a thread writes its result into a Synchronized object.
//     The bound of the count is a template argument, and the frame of the door
//     holds a task and a frame for each thread up to that bound, so the door
//     allocates nothing.  The options of the call are the options of each
//     thread.  With OneCpuEach, the thread of index k takes the CPU k of the
//     mask in ascending order of the CPUs (the options), and not the CPU of
//     some other order of the caller.  So a caller with threads that have one
//     role each gives each role a call of its own.  The errors are the
//     errors: a first start that fails is the error of the call, and then the
//     continuation does not run.
//
// Fork beside the threads of a call
//     A continuation can fork the process, for example to start a program.
//     The child holds only the thread that called fork, so the threads of the
//     call do not run there, and the child has no value of a body.  A child
//     that starts a program or ends with _exit in the continuation does so
//     with no other effect of the door.  When the continuation returns in the
//     child, the join ends the child with the reason, and the parent goes on
//     and joins its threads.  The child ends also when each body had ended
//     before the fork, so its end does not depend on the time of a body.  The
//     run of a pipeline does the same for a fork in its start call
//     (CallProcess).  A call with no thread has no join, and its child goes on.
//     A child of _Fork or of a raw clone runs no handler of the C library, so
//     the join does not see it, and it must not return (OwnerProcess of
//     foundation/os/Fork.h).
//
// Thread for each right
//     run_beside_rights is the counted form for threads that each hold one
//     right, such as the right to arrive at a latch.  It takes a FixedList of
//     the rights, starts one thread for each of them, and gives the right at
//     position k to the thread of index k by value:
//
//         run_beside_rights(ctx, options, std::move(arrivals),
//                           [](BesideIndex index, Arrival arrival, auto const& own_ctx) noexcept {
//                               ...
//                               return std::move(arrival).arrive(own_ctx);
//                           },
//                           continuation);
//
//     The body gives back the EndProof of its right (foundation/EndProof.h),
//     and only the consumer of the right makes one.  So a body that lets its
//     right end on some path does not compile, and no other side waits for a
//     right that nobody used.  The body is one shared object, as that of
//     run_beside_each, with the same policy.  Each right moves to a thread that
//     runs beside the caller, so its class is SendableBeside, as each value that a
//     body of run_beside owns.
//
//     A thread that needs more than one right gets them in a Record, such as its
//     consumer of one channel and its producer of a second one.  Its body gives back a
//     Record with the proof of each part, in the order of the parts.  So the proof of
//     one part does not stand for a lost part of a different class.  Two parts of one
//     class have one type of proof, and a moved proof can move again, so there only the
//     rules must-consume and use-after-move of the quarantine plugin see the lost part.
//
//     The third argument of the body is the context of its thread, with the
//     row of the context of the call.  The thread mints it (the context of a
//     body).  The threads of one call run at the same time and would share one
//     brand, so the door erases the brand: the context names no thread, and no
//     pin takes it (erase_thread of foundation/effects/Ctx.h).
//
//     A first start that fails runs no body.  Its error is a RefusedStart with
//     the list of the rights, in their order, and the continuation.

#include <fixy/atoms/Syscall.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/TalkingBodies.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/Brand.h>
#include <foundation/Closure.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/ChannelOwner.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/GuardedRegion.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/SleeperWord.h>
#include <foundation/os/ThreadExit.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::thread {

// The stack of a thread under the default RLIMIT_STACK of Linux.
inline constexpr std::size_t default_stack_bytes = std::size_t{8} << 20;

// One page of 4 KiB.  glibc rounds a guard up to the page size of the host.
inline constexpr std::size_t default_guard_bytes = std::size_t{4} << 10;

namespace detail {

struct thread_task;

}  // namespace detail

// The name of a thread: a literal of 1 to 15 characters, the bound of the
// name of a task of the Linux kernel, which cuts a longer name with no
// error.  A name comes only from a string literal, and it holds its own
// copy of the characters, with zero bytes after them.  A default name is
// empty, and a thread with no name keeps the name of the thread that starts
// it.
//
// The class is structural, so a name is also a template argument:
// ThreadNamed<"crucible-bg"> of fixy/os/ThreadName.h names its thread in
// its type.  A structural class has public members, so the characters are
// const, and no code changes a name after its constructor.
class ThreadName {
public:
    // The bytes of a name: 15 characters and the zero after them.
    static constexpr std::size_t capacity = 16;

    char const text[capacity];

    constexpr ThreadName() noexcept : text{} {}

    template <std::size_t Length>
        requires(Length >= 2 && Length <= capacity)
    consteval ThreadName(char const (&literal)[Length]) noexcept
        : ThreadName{literal, std::make_index_sequence<capacity>{}} {
        // A zero byte before the end would cut the name, and a literal
        // always ends with one.  A read past a constant array, or a zero
        // byte at the wrong place, stops the constant evaluation.
        for (std::size_t index = 0; index + 1 < Length; ++index) {
            if (literal[index] == '\0') name_holds_a_zero_byte_();
        }
        if (literal[Length - 1] != '\0') name_holds_a_zero_byte_();
    }

    [[nodiscard]] constexpr bool is_named() const noexcept { return text[0] != '\0'; }

    // The characters with the zero after them.
    [[nodiscard]] constexpr char const* c_str() const noexcept { return text; }

    // The count of the characters, without the zero.
    [[nodiscard]] constexpr std::size_t visible_length() const noexcept {
        std::size_t length = 0;
        while (length < capacity && text[length] != '\0') {
            ++length;
        }
        return length;
    }

private:
    // Each byte of the name: a character of the literal, or a zero after
    // the literal.
    template <std::size_t Length, std::size_t... Index>
    consteval ThreadName(char const (&literal)[Length], std::index_sequence<Index...>) noexcept
        : text{(Index < Length ? literal[Index] : '\0')...} {}

    // Not constexpr, so a call of it stops the constant evaluation of the
    // constructor, and the diagnostic names it.
    static void name_holds_a_zero_byte_() noexcept;
};

// How the threads of one call share the CPUs of the mask of the options (the
// options).
enum class ThreadPlacement : std::uint8_t {
    // Each thread takes each CPU of the mask.
    SharedMask,
    // The thread of the task k takes the CPU k of the mask, modulo the count
    // of the CPUs of the mask.
    OneCpuEach,
};

// Where the threads of one call begin (the start near the starter).
enum class ThreadBegin : std::uint8_t {
    // On the CPUs of the L3 group of the starter.
    NearStarter,
    // On the CPU that Linux chooses on the CPUs of the starter.
    Anywhere,
};

// The options of each thread of one call (the options).
struct ThreadOptions {
    std::size_t stack_bytes = default_stack_bytes;
    std::size_t guard_bytes = default_guard_bytes;
    ThreadName name{};
    ::foundation::algebra::lattices::AffinityMask affinity{};
    ThreadPlacement placement = ThreadPlacement::SharedMask;
    // No value for a call that leaves the choice to its door: a loop chooses by its bytes,
    // and each other call begins near its starter.
    ::foundation::core::Option<ThreadBegin> begin{};
};

// The place of one thread of a call whose threads talk (the threads that talk).
// The call writes the group, and the thread door writes the other fields.
struct ThreadPlace {
    TalkGroup group{0};
    // The CPU that the thread claims in the table of the process, or none for a
    // thread with no place.
    ::foundation::core::Option<::foundation::algebra::lattices::CpuIndex> core{};
    // The mask of the thread, which is empty for a thread with no place.
    ::foundation::algebra::lattices::AffinityMask cpus{};
    // The CPUs that the starter of the thread could use.
    ::foundation::algebra::lattices::AffinityMask allowed{};
};

// The CPUs from which a thread with the mask now starts its threads: the CPUs that
// its own starter could use while the mask is the one of its place, else the mask.
[[nodiscard]] constexpr ::foundation::algebra::lattices::AffinityMask
widen_to_starter(::foundation::algebra::lattices::AffinityMask const& now, ThreadPlace const& place) noexcept {
    return now == place.cpus ? place.allowed : now;
}

// A count of the seats of one owner of parked threads (fixy/os/ParkedThreads.h): at least
// one, and at most one for each CPU that a mask can name.
template <std::size_t Max>
concept ParkedCount = Max >= 1 && Max <= ::foundation::algebra::lattices::cpu_capacity;

// An owner of threads that stay between the calls, which a door takes in place of its options.
// It names the threads of one call, and the most bodies of one call.  ParkedThreads of
// fixy/os/ParkedThreads.h is the one of the base.
template <typename Owner>
concept KeepsThreads = requires { typename Owner::CallThreads; } && ParkedCount<Owner::most_bodies>;

// The reason of a call whose type states more bodies than the owner has seats.
#define CRUCIBLE_MORE_BODIES_THAN_SEATS_REFUSAL                                                                   \
    "this call has more bodies than its ParkedThreads has seats, so it would start new threads each time.  Give " \
    "mint_parked_threads<Max> a Max of at least the count of the bodies (the seats of fixy/os/ParkedThreads.h)"

// How a new thread takes its scheduling policy (the scheduling policy).
enum class StartPolicy : std::uint8_t {
    // The policy and the priority of the starter.
    inherit,
    // SCHED_OTHER with the priority 0.
    ordinary,
};

// The start policy of a new thread for the policy word of its starter, as
// sched_getattr gives it (KernelSchedAttr of foundation/os/SchedWords.h).  A
// real-time word gives ordinary, and each other word gives inherit.
[[nodiscard]] constexpr StartPolicy start_policy_of(std::uint32_t starter_policy) noexcept {
    bool const is_real_time =
        starter_policy == ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::os::kSchedFifo)
        || starter_policy == ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::os::kSchedRoundRobin);
    return is_real_time ? StartPolicy::ordinary : StartPolicy::inherit;
}

// A context that may start threads and join them: one that owns Bg or Init, and
// Alloc for the post of the join, over a source from which a door mints the
// context of each child thread (the gate).
template <typename Ctx>
concept CtxStartsThreads =
    ::foundation::effects::IsCtx<Ctx>
    && ::foundation::effects::CtxOwnsAnyOf<Ctx, ::foundation::effects::Effect::Bg, ::foundation::effects::Effect::Init>
    && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
    && ::foundation::effects::CtxGivesThreadContexts<Ctx>;

// The context of the body of the index Index of one call of a thread door at
// the call site Site, from the context Ctx of the call (the context of a
// body).  It has the row of Ctx and the brand of the thread of that body.
template <typename Ctx, typename Site, std::size_t Index>
using body_context_t = ::foundation::effects::child_context_t<
    Ctx, ::foundation::effects::child_thread<::foundation::effects::brand_of_t<Ctx>, Site, Index>>;

namespace detail {

// The start gate of one task (the errors): the new thread runs its task only
// after the door writes run, and it ends with no task when the door writes
// cancel (the wait at a start gate).
enum class StartGate : std::uint32_t {
    wait[[= ::foundation::os::waited_on{}]],
    run[[= ::foundation::os::ends_waits{}]],
    cancel[[= ::foundation::os::ends_waits{}]],
};

// One task.  The caller writes the work, and it can write the name of the
// thread of the task.  The door writes the name of the options into a task
// with no name, and it writes the start gate.  The work is the frame of the
// task with the function that takes exactly that frame (ErasedCall of
// foundation/core/CallRef.h).  The frame and the name live in the frame of the
// caller, which waits in the door until each thread has joined.  The gate is a
// SleeperWord (foundation/os/SleeperWord.h), so only a state reaches it, and a
// task does not copy or move: a caller builds each task in its place.
struct thread_task {
    ::foundation::core::ErasedCall work{};
    ThreadName const* name = nullptr;
    ::foundation::os::SleeperWord<StartGate> start_gate{StartGate::run};
    std::uint32_t gate_padding{0};
    // The pthread_t of the thread, which the start writes and the join gives
    // to pthread_join.  The source of fixy/os/RawThread.h holds that the two
    // types have one size.
    std::uint64_t handle = 0;
    // The memory of the alternate stack of the thread (the alternate stack), from
    // the start to the join.  Both write it, and the thread reads it in between.
    ::foundation::core::Option<::foundation::os::GuardedRegion> signal_stack{};
    // The place of the thread in the frame of the call, or null for a thread of a
    // call whose threads do not talk.
    ThreadPlace const* place = nullptr;
    // The mask that the thread takes when it runs, or the empty mask for a thread that
    // keeps the mask of its start (the start near the starter).  The starter writes it
    // before the start.
    ::foundation::algebra::lattices::AffinityMask own_cpus{};
};

// The CPUs from which the calling thread starts its threads (the threads that
// talk), or the empty mask when the kernel does not give the mask of the thread.
// Complexity: one system call.
[[nodiscard]] ::foundation::algebra::lattices::AffinityMask read_starter_cpus() noexcept;

// Starts one thread for each task with the options, runs each task on its
// thread, and joins each thread before it returns (the errors).  The tag is for
// the post of each join.  Complexity: one start and one join for each task.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
run_thread_tasks(::foundation::core::View<thread_task> tasks, ThreadOptions const& options,
                 ::foundation::core::Alloc alloc) noexcept;

// run_thread_tasks for tasks whose bodies talk, with a place for each task in the
// order of the tasks (the threads that talk).  The caller wrote the group of each
// place.  The call claims a core for each thread that gets a place, and it gives
// the cores back after the joins.  Each task names its place also after the call,
// so the places must end after the tasks.  The body is in
// src/fixy/concurrent/ThreadPlaces.cpp, because the claims and the kept topology
// are parts of fixy/concurrent.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
run_talking_thread_tasks(::foundation::core::View<thread_task> tasks,
                         ::foundation::core::View<ThreadPlace> places CRUCIBLE_LIFETIMEBOUND,
                         ThreadOptions const& options, ::foundation::core::Alloc alloc) noexcept;

// Starts one thread for each task with the options (the errors).  The tasks
// live until join_thread_tasks returns for them.  The tag is for the joins
// after a start that failed.  Complexity: one start for each task.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
start_thread_tasks(::foundation::core::View<thread_task> tasks, ThreadOptions const& options,
                   ::foundation::core::Alloc alloc) noexcept;

// Joins the thread of each task that start_thread_tasks started, in the
// order of the tasks (the end of a thread).  Complexity: one join for each
// task.
void join_thread_tasks(::foundation::core::View<thread_task> tasks, ::foundation::core::Alloc alloc) noexcept;

// Starts one thread that runs the task with the options (the owned thread).
// The caller writes the work and the name of the task, and the task lives
// until join_thread_task returns for it.  A refused option or
// a start that fails is the error, with the error number of the call, and
// then no thread runs.  Complexity: one start.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
start_thread_task(thread_task& task, ThreadOptions const& options) noexcept;

// Waits until the thread of a task that a start of the door started has
// ended (the end of a thread).  The task can end as soon as the join
// returns.  Before it sleeps, the join posts the open envelopes of the heap of
// the caller, with the tag (the wait of the caller).  A join that the C library
// refuses ends the process.  Complexity: one post and one sleep.
void join_thread_task(thread_task& task, ::foundation::core::Alloc alloc) noexcept;

// The process of a call that runs code of its caller between the start of its threads and their
// join, both in its own frame (the fork beside the threads of a call).  The call builds the object
// before the start, and asks it before the join.  An OwnedThread has no use for it, because its
// owner keeps the process of its start.
//
// The two bodies are in the source file, so each call of a door stays small.  Each one costs one
// load.
class CallProcess final {
public:
    CallProcess() noexcept;

    // Ends a child of a fork that came after the constructor, when the call has a thread.
    void expect_at_a_join(std::size_t threads) const noexcept;

private:
    ::foundation::os::ForkEpoch const epoch_;
};

// The options of the thread at a position, from 0, for a caller that starts each thread in a
// call of its own, such as the seats of a pool.  Under OneCpuEach, the thread takes the CPU
// of its position in the mask, modulo the count of the CPUs.  Each other option stays as it
// is.  Complexity: linear in the CPUs of the mask.
[[nodiscard]] ThreadOptions options_of_thread(ThreadOptions const& options, std::uint32_t position) noexcept;

// Gives the calling thread a name, through prctl(PR_SET_NAME).  The type
// holds the bound of the name, and the name is in the memory of the caller,
// so the call cannot fail, and the door reads no error.
void name_calling_thread(ThreadName const& name) noexcept;
// The same call with the key of its caller, in a source file of its own.
void name_calling_thread_sys(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::prctl> key,
                             ThreadName const& name) noexcept;

// True when a body of run_joined takes the context Ctx of its thread (the
// context of a body).  The door calls each body one time as an rvalue through
// the once door (the bodies by move), so the test is the call of the once door
// (OnceClosure of foundation/Linear.h), and the body can hold a linear value.
template <typename Ctx, typename Body>
inline constexpr bool takes_context_ =
    ::foundation::linear::OnceClosure<Body, Ctx const&> && ::foundation::linear::OnceNothrowClosure<Body, Ctx const&>;

// The forms of a body of run_joined and run_beside: no argument, or the
// context (the context of a body).
enum class JoinedForm : std::uint8_t {
    none,
    bare,
    context,
};

// The form of a body with the context Ctx, or none when no form fits.
template <typename Ctx, typename Body>
consteval JoinedForm joined_form_() noexcept {
    if constexpr (takes_context_<Ctx, Body>) {
        return JoinedForm::context;
    } else if constexpr (::foundation::linear::OnceClosure<Body> && ::foundation::linear::OnceNothrowClosure<Body>) {
        return JoinedForm::bare;
    } else {
        return JoinedForm::none;
    }
}

// The type that a call of a body gives, void included (the results).  Only the
// result of the form of the body is read (once_result_t of
// foundation/Linear.h).
template <typename Ctx, typename Body, JoinedForm Form = joined_form_<Ctx, Body>()>
struct joined_call_result_ {};
template <typename Ctx, typename Body>
struct joined_call_result_<Ctx, Body, JoinedForm::bare> {
    using type = ::foundation::linear::once_result_t<Body>;
};
template <typename Ctx, typename Body>
struct joined_call_result_<Ctx, Body, JoinedForm::context> {
    using type = ::foundation::linear::once_result_t<Body, Ctx const&>;
};

template <typename Ctx, typename Body>
using raw_joined_result_t_ = typename joined_call_result_<Ctx, Body>::type;

// The value of a body in the result of run_joined: what the body gives, or
// Unit for a body that gives nothing (the results, body_value_t of
// foundation/core/Choice.h).
template <typename Ctx, typename Body>
using joined_result_t_ = ::foundation::core::body_value_t<raw_joined_result_t_<Ctx, Body>>;

// True when the value of a body can cross to the thread of the caller and
// sit in the result of run_joined (the results).
template <typename Value>
concept JoinedValue = ::foundation::transfer::Sendable<Value> && ::foundation::core::DroppablePayload<Value>
                   && ::foundation::core::BorrowsOnlyFromCalls<Value>;

// True when a part of a call, a body or a continuation, holds a linear value
// (the errors).
template <typename... Parts>
inline constexpr bool holds_linear_part_ = (::foundation::linear::is_linear_v<Parts> || ...);

}  // namespace detail

// The refusal of a start of a call with a part that holds a linear value (the
// errors): the error number of the call that failed, and each part that no
// thread ran, in the order of the call.  The caller binds the parts, and it
// starts each one again or ends it, such as through end_unrun_body of
// foundation/Linear.h.
template <typename... Parts>
struct RefusedStart {
    ::foundation::os::Errno error{};
    ::foundation::core::Record<Parts...> parts{};
};

// The error of a start of a call with these parts (the errors): a
// RefusedStart when a part holds a linear value, and the error number for
// each other call.
template <typename... Parts>
using start_error_t =
    std::conditional_t<detail::holds_linear_part_<Parts...>, RefusedStart<Parts...>, ::foundation::os::Errno>;

// The slot of one body in the frame of a thread door (the bodies by move).  It
// holds the body from the start of the call until the thread of the body
// takes it out through the address that its task holds, so the frame keeps it
// in one place.  take() moves the body out and leaves the slot empty, and a
// slot gives its body one time.  The frame checks each slot with expect_taken
// after the join.  The end of a slot that still holds its body ends the
// process: no correct run reaches it, so no door drops a body.  The body is a
// plain member, so the end of the slot ends the moved body in place.
template <typename Body>
class [[nodiscard]][[= ::foundation::linear::linear_when<::foundation::linear::is_linear_type(^^Body)>]]
                   [[= ::foundation::lifetime::no_start_over_bytes{}]] FrameSlot final {
public:
    [[nodiscard]] constexpr explicit FrameSlot(Body&& body) noexcept : held_(static_cast<Body&&>(body)) {}
    FrameSlot(FrameSlot const&) = delete("a frame slot holds its body one time");
    FrameSlot& operator=(FrameSlot const&) = delete("a frame slot holds its body one time");
    FrameSlot& operator=(FrameSlot&&) = delete("a frame slot keeps its body in one place");

    // A move gives the body to the new slot and leaves the source empty.
    [[nodiscard]] constexpr FrameSlot(FrameSlot&& source) noexcept
        : held_(static_cast<Body&&>(source.held_)), is_full_{source.is_full_} {
        source.is_full_ = false;
    }

    constexpr ~FrameSlot() {
        if (is_full_) [[unlikely]] {
            ::foundation::core::fatal("a frame slot ends with a body that no thread took");
        }
    }

    // The body, out of a slot that the caller gives up.
    [[nodiscard]] constexpr Body take() && noexcept {
        if (!is_full_) [[unlikely]] {
            ::foundation::core::fatal("a frame slot gives its body one time");
        }
        is_full_ = false;
        return static_cast<Body&&>(held_);
    }

    Body take() & = delete("take() moves the body out: give the slot up with std::move(slot).take()");
    Body take() const& = delete("take() moves the body out, and a const slot keeps its body");

    // The end of a slot after the join: the process ends with the reason when
    // the slot still holds its body.
    constexpr void expect_taken(::foundation::core::Fmt<> why) && noexcept {
        if (is_full_) [[unlikely]] {
            ::foundation::core::fatal(why);
        }
    }

private:
    Body held_;
    bool is_full_ = true;
};

namespace detail {

// Calls the body one time with the context that it takes, and gives its value.
// A body that takes a context gets the context BodyCtx of its thread, which
// this thread mints from the context of the call, so the context of a body
// exists only on its thread.  The body moves from the frame of the door into
// the once door call_once of foundation/Linear.h on the thread of the body,
// which calls it one time and ends it.
template <typename Ctx, typename BodyCtx, typename Body>
[[nodiscard]] joined_result_t_<BodyCtx, Body> call_joined_body_(Body&& body, Ctx const& ctx) noexcept {
    constexpr JoinedForm form = joined_form_<BodyCtx, Body>();
    if constexpr (form == JoinedForm::context) {
        BodyCtx const body_ctx =
            ::foundation::effects::detail::mint_thread_context_<::foundation::effects::brand_of_t<BodyCtx>>(ctx);
        if constexpr (std::is_void_v<raw_joined_result_t_<BodyCtx, Body>>) {
            ::foundation::linear::call_once(static_cast<Body&&>(body), body_ctx);
            return ::foundation::core::Unit{};
        } else {
            return ::foundation::linear::call_once(static_cast<Body&&>(body), body_ctx);
        }
    } else if constexpr (std::is_void_v<raw_joined_result_t_<BodyCtx, Body>>) {
        ::foundation::linear::call_once(static_cast<Body&&>(body));
        return ::foundation::core::Unit{};
    } else {
        return ::foundation::linear::call_once(static_cast<Body&&>(body));
    }
}

// The frame of one body of run_joined: the slot that holds the body, the
// context of the call and the slot of the value of the body.  It lives in the
// frame of the door, which waits for each thread (the context of a body, the
// bodies by move, the results).  The thread writes the two slots.  It reads the
// context of the call only to mint the context of its body, so its address is a
// pointer to const.
template <typename Ctx, typename BodyCtx, typename Body>
struct joined_frame_ {
    using Value = ::foundation::core::Option<joined_result_t_<BodyCtx, Body>>;

    FrameSlot<Body> body;
    Ctx const* ctx = nullptr;
    Value value{};

    // Takes the body out of its slot, calls it one time, and writes its value.
    // The slot is empty after the take, so the door reads that the thread took
    // the body (the bodies by move).  A body that moves storage: only this thread
    // empties the slot of its frame.  The frame gets no body back, so the thread
    // takes it through the address of the slot and not out of a lent frame.
    [[= ::foundation::linear::moves_own_storage{}]] CRUCIBLE_INLINE static void run(joined_frame_& frame) noexcept {
        FrameSlot<Body>* const slot = __builtin_addressof(frame.body);
        frame.value = Value::some(call_joined_body_<Ctx, BodyCtx, Body>(std::move(*slot).take(), *frame.ctx));
    }

    // The value of the body, after the join.  The process ends with the reason when
    // the thread left the body in its slot or wrote no value.  A door whose bodies
    // give no value tests only the slot.
    [[nodiscard]] joined_result_t_<BodyCtx, Body> take_value() && noexcept {
        std::move(body).expect_taken("the thread of a joined body took it");
        return std::move(value).expect("a joined body ran one time");
    }
};

// Registers hook for the child of each fork (the fork hook), as one row of
// the fork door of foundation/os/Fork.h, which makes the one registration of
// the base with the C library.  The error is the error number of
// pthread_atfork: enomem when the C library has no room for the handlers.
// A full table of the door ends the process with the reason.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
run_in_fork_child_(void (*hook)() noexcept) noexcept;

}  // namespace detail

// A context that can change the process for each fork: one that owns Init.
template <typename Ctx>
concept CtxRegistersForkHooks = ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Init>;

// Registers hook for the child of each fork after the call (the fork hook).
template <typename Ctx>
    requires CtxRegistersForkHooks<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
run_in_fork_child(Ctx const& /*init*/, void (*hook)() noexcept) noexcept {
    return detail::run_in_fork_child_(hook);
}

// A body of a thread whose context is BodyCtx: an object that is not a
// reference and not const, that runs as an rvalue with no argument or with the
// context (the context of a body, the bodies by move), and whose value can
// cross to the caller (the results).
template <typename Body, typename BodyCtx>
concept JoinedBody = !std::is_reference_v<Body> && !std::is_const_v<Body>
                  && (detail::joined_form_<BodyCtx, Body>() != detail::JoinedForm::none)
                  && detail::JoinedValue<detail::joined_result_t_<BodyCtx, Body>>;

// True when a call names a body as an lvalue, which a thread door refuses (the
// bodies by move).
template <typename... Bodies>
concept NamesABodyAsAnLvalue = (std::is_lvalue_reference_v<Bodies> || ...);

namespace detail {

template <typename Ctx, typename Site, typename Order, typename... Bodies>
struct joined_values_;

template <typename Ctx, typename Site, std::size_t... Is, typename... Bodies>
struct joined_values_<Ctx, Site, std::index_sequence<Is...>, Bodies...> {
    using type =
        std::conditional_t<(std::is_void_v<raw_joined_result_t_<body_context_t<Ctx, Site, Is>, Bodies>> && ...),
                           ::foundation::core::Unit,
                           ::foundation::core::Record<joined_result_t_<body_context_t<Ctx, Site, Is>, Bodies>...>>;
};

// True when each body of a call is an object that runs with no argument or
// with the context of the thread of its index.
template <typename Ctx, typename Site, typename... Bodies, std::size_t... Is>
consteval bool fits_joined_forms_(std::index_sequence<Is...> /*order*/) noexcept {
    return ((!std::is_reference_v<Bodies> && !std::is_const_v<Bodies>
             && joined_form_<body_context_t<Ctx, Site, Is>, Bodies>() != JoinedForm::none)
            && ...);
}

// True when the value of each body of a call can cross to the caller.
template <typename Ctx, typename Site, typename... Bodies, std::size_t... Is>
consteval bool fits_joined_values_(std::index_sequence<Is...> /*order*/) noexcept {
    return (JoinedValue<joined_result_t_<body_context_t<Ctx, Site, Is>, Bodies>> && ...);
}

}  // namespace detail

// True when each body of a call of run_joined with the context Ctx at the
// call site Site runs with no argument or with the context of the thread of
// its index (the context of a body, the bodies by move).
template <typename Ctx, typename Site, typename... Bodies>
concept JoinedBodyForms = detail::fits_joined_forms_<Ctx, Site, Bodies...>(std::index_sequence_for<Bodies...>{});

// True when each body of such a call is a JoinedBody of the context of its
// thread: its form fits, and its value crosses to the caller (the results).
// The two parts are two concepts, so a refusal names the part that fails.
template <typename Ctx, typename Site, typename... Bodies>
concept JoinedBodies = JoinedBodyForms<Ctx, Site, Bodies...>
                    && detail::fits_joined_values_<Ctx, Site, Bodies...>(std::index_sequence_for<Bodies...>{});

// The value of a call of run_joined with the context Ctx at the call site Site
// (the results): Unit when no body gives a value, else a Record of the value
// of each body, in the order of the bodies.
template <typename Ctx, typename Site, typename... Bodies>
using joined_values_t = typename detail::joined_values_<Ctx, Site, std::index_sequence_for<Bodies...>, Bodies...>::type;

namespace detail {

// The threads of a call with ThreadOptions, which start and end in the call.
class NewThreads final {
public:
    [[nodiscard]] CRUCIBLE_INLINE static ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    start(::foundation::core::View<thread_task> tasks, ThreadOptions const& options,
          ::foundation::core::Alloc alloc) noexcept {
        return start_thread_tasks(tasks, options, alloc);
    }
    [[nodiscard]] CRUCIBLE_INLINE static ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    start_one(thread_task& task, ThreadOptions const& options, ::foundation::core::Alloc /*alloc*/) noexcept {
        // The task names the name of the options, which live until the join.
        task.name = &options.name;
        return start_thread_task(task, options);
    }
    CRUCIBLE_INLINE static void join(::foundation::core::View<thread_task> tasks,
                                     ::foundation::core::Alloc alloc) noexcept {
        join_thread_tasks(tasks, alloc);
    }
    CRUCIBLE_INLINE static void join_one(thread_task& task, ::foundation::core::Alloc alloc) noexcept {
        join_thread_task(task, alloc);
    }
    // The step behind each join, for the threads that go back to an owner.
    CRUCIBLE_INLINE static void give_back() noexcept {}
};

// The threads of one call, in the frame of its door (the threads of a call).  Source is
// what the caller gave to the door: ThreadOptions const for new threads, or the owner of
// some parked threads, which names its class (fixy/os/ParkedThreads.h).  Each class has the
// doors of NewThreads but start_one, which only new threads have.  A start that fails runs no
// task.
template <typename Source>
struct call_threads_ {
    using type = typename Source::CallThreads;
};
template <>
struct call_threads_<ThreadOptions const> {
    using type = NewThreads;
};
template <typename Source>
using CallThreads = typename call_threads_<Source>::type;

// Runs each task on a thread of the source, and returns after the last one ended.
template <typename Source>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
run_tasks_on_(::foundation::core::View<thread_task> tasks, Source& source, ::foundation::core::Alloc alloc) noexcept {
    if constexpr (std::same_as<Source, ThreadOptions const>) {
        return run_thread_tasks(tasks, source, alloc);
    } else {
        CallThreads<Source> threads{};
        CRUCIBLE_TRY(started, threads.start(tasks, source, alloc));
        threads.join(tasks, alloc);
        threads.give_back();
        return started;
    }
}

// The places of the threads of one call, in the order of its bodies.  Only a call of new
// threads whose bodies talk has places (the threads that talk).  Parked threads keep their
// CPUs from call to call.
template <bool HasPlaces, std::size_t Count>
struct call_places_ final {};
template <std::size_t Count>
struct call_places_<true, Count> final {
    ThreadPlace each[Count]{};
};
template <typename Source, typename... Bodies>
using CallPlaces =
    call_places_<std::same_as<Source, ThreadOptions const> && any_body_talks_v<Bodies...>, sizeof...(Bodies)>;

template <typename Source, typename... Bodies, std::size_t... Is>
[[nodiscard]] constexpr CallPlaces<Source, Bodies...> places_of_bodies_(std::index_sequence<Is...> /*order*/) noexcept {
    if constexpr (std::is_empty_v<CallPlaces<Source, Bodies...>>) {
        return {};
    } else {
        return {{ThreadPlace{.group = talk_groups_v<Bodies...>.at(::foundation::core::index<Is>())}...}};
    }
}

// Runs each task on a new thread with its place.  Each task names its place also after the
// call, so the places must end after the tasks.
template <std::size_t Count>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
run_placed_tasks_(::foundation::core::View<thread_task> tasks, call_places_<true, Count>& places CRUCIBLE_LIFETIMEBOUND,
                  ThreadOptions const& options, ::foundation::core::Alloc alloc) noexcept {
    return run_talking_thread_tasks(tasks, ::foundation::core::detail::view_of_array_(places.each), options, alloc);
}
template <std::size_t Count>
void run_placed_tasks_(::foundation::core::View<thread_task> tasks, call_places_<true, Count>&& places,
                       ThreadOptions const& options, ::foundation::core::Alloc alloc) noexcept =
    delete("the tasks name the places after the call, so a temporary ends too early");

// The same for a call with no places.
template <std::size_t Count, typename Source>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
run_placed_tasks_(::foundation::core::View<thread_task> tasks, call_places_<false, Count>& /*places*/, Source& source,
                  ::foundation::core::Alloc alloc) noexcept {
    return run_tasks_on_(tasks, source, alloc);
}

// Each body is a parameter by value, so each body is an object of this frame,
// also when the caller moves one object two times.  Each body then moves into
// a frame slot, and its thread takes it out (the bodies by move).
template <typename Ctx, typename Site, typename Source, std::size_t... Is, typename... Bodies>
[[nodiscard]] ::foundation::core::Result<joined_values_t<Ctx, Site, Bodies...>, start_error_t<Bodies...>>
run_joined_(Ctx const& ctx, Source& source, std::index_sequence<Is...> /*order*/, Bodies... bodies) noexcept {
    ::foundation::core::Record<joined_frame_<Ctx, body_context_t<Ctx, Site, Is>, Bodies>...> frames{
        joined_frame_<Ctx, body_context_t<Ctx, Site, Is>, Bodies>{
            .body = FrameSlot<Bodies>{static_cast<Bodies&&>(bodies)}, .ctx = &ctx}...};
    // Before the tasks, which name them, so the places end after the tasks.
    CallPlaces<Source, Bodies...> places = places_of_bodies_<Source, Bodies...>(std::index_sequence_for<Bodies...>{});
    thread_task tasks[sizeof...(Bodies)]{
        thread_task{::foundation::core::ErasedCall::of<&joined_frame_<Ctx, body_context_t<Ctx, Site, Is>, Bodies>::run>(
            frames.at(::foundation::core::index<Is>()))}...};
    using Values = joined_values_t<Ctx, Site, Bodies...>;
    using Joined = ::foundation::core::Result<Values, start_error_t<Bodies...>>;
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> const started =
        run_placed_tasks_(::foundation::core::detail::view_of_array_(tasks), places, source,
                          ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx));
    for (::foundation::os::Errno const error : started.err()) {
        // No thread ran its task, so each slot still holds its body (the
        // errors).
        if constexpr (holds_linear_part_<Bodies...>) {
            return Joined{::foundation::core::err(RefusedStart<Bodies...>{
                error, ::foundation::core::Record<Bodies...>{
                           std::move(frames.at(::foundation::core::index<Is>()).body).take()...}})};
        } else {
            (static_cast<void>(std::move(frames.at(::foundation::core::index<Is>()).body).take()), ...);
            return Joined{::foundation::core::err(error)};
        }
    }
    if constexpr (std::same_as<Values, ::foundation::core::Unit>) {
        (std::move(frames.at(::foundation::core::index<Is>()).body).expect_taken("the thread of each body took it"),
         ...);
        return Joined{::foundation::core::Unit{}};
    } else {
        return Joined{Values{std::move(frames.at(::foundation::core::index<Is>())).take_value()...}};
    }
}

}  // namespace detail

// The policies of a body of run_joined (the closure of a body).  One body
// runs on one thread while the caller waits, and two or more bodies run at
// the same time.  The door asks the store gate in its constraint (the stores of
// a body).
inline constexpr ::foundation::closure::DoorPolicy joined_sole_policy{
    ::foundation::closure::Crossing::SoleThread, ::foundation::closure::QttGrade::One,
    ::foundation::closure::BodyStores::AskedByTheDoor};
inline constexpr ::foundation::closure::DoorPolicy joined_concurrent_policy{
    ::foundation::closure::Crossing::ConcurrentThreads, ::foundation::closure::QttGrade::One,
    ::foundation::closure::BodyStores::AskedByTheDoor};

// The policy of each body of a call of run_joined with a count of bodies.
template <std::size_t BodyCount>
inline constexpr ::foundation::closure::DoorPolicy joined_policy_v =
    BodyCount == 1 ? joined_sole_policy : joined_concurrent_policy;

// A body that stores a borrow outside the call of its door, and that the
// closure check admits under the policy (the stores of a body).  A body that the
// closure check refuses is none, so its one error is the verdict of that check,
// which names the capture.
template <typename Body, ::foundation::closure::DoorPolicy Policy>
concept StoringThreadBody = (!::foundation::core::StoresNoBorrowOutside<Body>)
                         && ::foundation::closure::check_closure(^^Body, Policy, "").is_admitted();

// The two parts of a call beside the caller store no borrow outside it (the
// stores of a body): the body under the policy of its door, and the
// continuation, which takes no closure check.
template <typename Body, ::foundation::closure::DoorPolicy Policy, typename Continuation>
concept BesidePartsStoreNoBorrow =
    (!StoringThreadBody<Body, Policy>) && ::foundation::core::StoresNoBorrowOutside<Continuation>;

// The end of the reason of the deleted twin of a thread door whose body or
// continuation stores a borrow outside the call.  Each twin puts the name of its
// door before it.
#define CRUCIBLE_STORING_THREAD_BODY_REFUSAL                                                                        \
    "a body or a continuation of a thread door can store a borrow of its own frame in an object that outlives the " \
    "call.  Capture that object by a const reference, or capture only the part that the body writes.  For a class " \
    "with private members, call it through a class that states synchronized_by_proof{} (StoresNoBorrowOutside of "  \
    "foundation/core/CaptureStore.h)"

// The policy of a body of run_joined_raw_probe (the raw probe): the policy
// of sibling bodies, with no transfer fact of a field.  A probe of a queue or of
// a cache puts a borrow of an object of its caller into it on purpose, so the
// door refuses no store.
inline constexpr ::foundation::closure::DoorPolicy raw_probe_policy{
    .crossing = ::foundation::closure::Crossing::ConcurrentThreads,
    .calls = ::foundation::closure::QttGrade::One,
    .stores = ::foundation::closure::BodyStores::OpenToAProbe,
    .asks_transfer_facts = false,
};

namespace detail {

// The check of one body of run_joined under the policy, as a static_assert
// whose message is the verdict.
template <::foundation::closure::DoorPolicy Policy, typename Body>
consteval void check_joined_body_() noexcept {
    constexpr ::foundation::closure::ClosureVerdict verdict =
        ::foundation::closure::check_closure(^^Body, Policy, "run_joined");
    static_assert(verdict.is_admitted(), verdict);
}

// The check of one body of run_joined_raw_probe.
template <typename Body>
consteval void check_raw_probe_body_() noexcept {
    constexpr ::foundation::closure::ClosureVerdict verdict =
        ::foundation::closure::check_closure(^^Body, raw_probe_policy, "run_joined_raw_probe");
    static_assert(verdict.is_admitted(), verdict);
}

}  // namespace detail

// Runs each body on a thread of its own with the options, and joins each
// thread before it returns.  Each body moves into the frame of the door, and
// the call ends before the frame does (the bodies by move).  The bodies run at
// the same time, so two bodies that share state need a synchronization of
// their own.  The value of the call holds the value of each body (the
// results).  The body of the index I gets the context body_context_t<Ctx,
// Site, I> (the context of a body).
template <typename Ctx, typename... Bodies, ::foundation::brand::IsBrand Site = CRUCIBLE_SCOPE_BRAND>
    requires(!NamesABodyAsAnLvalue<Bodies...>) && CtxStartsThreads<Ctx> && (sizeof...(Bodies) > 0)
         && JoinedBodies<Ctx, Site, Bodies...>
         && ((!StoringThreadBody<Bodies, joined_policy_v<sizeof...(Bodies)>>) && ...)
[[nodiscard]] ::foundation::core::scope_result_t<
    Site, ::foundation::core::Result<joined_values_t<Ctx, Site, Bodies...>, start_error_t<Bodies...>>>
run_joined(Ctx const& ctx, ThreadOptions const& options, Bodies&&... bodies) noexcept {
    (detail::check_joined_body_<joined_policy_v<sizeof...(Bodies)>, Bodies>(), ...);
    static_assert(::foundation::core::EndNoChannelOfAnother<Bodies...>,
                  "run_joined: " CRUCIBLE_CHANNEL_OF_ANOTHER_BODY_REFUSAL);
    return detail::run_joined_<Ctx, Site>(ctx, options, std::index_sequence_for<Bodies...>{},
                                          static_cast<Bodies&&>(bodies)...);
}

// A body that the caller names as an lvalue stays an object of the caller, so
// one object given two times would run on two threads (the bodies by move).
template <typename Ctx, typename... Bodies>
    requires NamesABodyAsAnLvalue<Bodies...>
void run_joined(Ctx const& /*ctx*/, ThreadOptions const& /*options*/, Bodies&&... /*bodies*/) =
    delete("run_joined takes each body by move, so that two bodies are two objects: write the lambda in the call, or "
           "pass std::move(body)");

// A call with a body that stores a borrow outside it binds to this overload, so
// the refusal gives its reason (the stores of a body).  The overload tests no
// call of a body.
template <typename Ctx, typename... Bodies>
    requires(!NamesABodyAsAnLvalue<Bodies...>)
             && CtxStartsThreads<Ctx> && (StoringThreadBody<Bodies, joined_policy_v<sizeof...(Bodies)>> || ...)
void run_joined(Ctx const& /*ctx*/, ThreadOptions const& /*options*/,
                Bodies&&... /*bodies*/) = delete("run_joined: " CRUCIBLE_STORING_THREAD_BODY_REFUSAL);

namespace detail {

// The value of a continuation: what it gives, or Unit when it gives nothing
// (body_value_t of foundation/core/Choice.h).
template <typename Continuation>
using beside_result_t_ = ::foundation::core::body_value_t<::foundation::linear::once_result_t<Continuation>>;

}  // namespace detail

// A continuation of run_beside: an object that is not const, that runs one
// time as an rvalue with no argument on the calling thread through the once
// door (OnceClosure of foundation/Linear.h), and whose value can sit in the
// result (the thread beside the caller).
template <typename Continuation>
concept BesideContinuation =
    ::foundation::linear::OnceClosure<Continuation> && ::foundation::linear::OnceNothrowClosure<Continuation>
    && ::foundation::core::RecordElement<detail::beside_result_t_<Continuation>>;

// The value of a call of run_beside with the context Ctx at the call site
// Site (the results): Unit when neither the body nor the continuation gives a
// value, else a Record of the value of the body and the value of the
// continuation.
template <typename Ctx, typename Site, typename Body, typename Continuation>
using beside_values_t =
    std::conditional_t<std::is_void_v<detail::raw_joined_result_t_<body_context_t<Ctx, Site, 0>, Body>>
                           && std::is_void_v<::foundation::linear::once_result_t<Continuation>>,
                       ::foundation::core::Unit,
                       ::foundation::core::Record<detail::joined_result_t_<body_context_t<Ctx, Site, 0>, Body>,
                                                  detail::beside_result_t_<Continuation>>>;

// The policy of a body of run_beside (the thread beside the caller).  The door
// asks the store gate in its constraint.
inline constexpr ::foundation::closure::DoorPolicy beside_caller_policy{
    ::foundation::closure::Crossing::BesideCaller, ::foundation::closure::QttGrade::One,
    ::foundation::closure::BodyStores::AskedByTheDoor};

namespace detail {

// run_beside with the body and the continuation by value, so each is an
// object of this frame.  The body then moves into a frame slot, and its thread
// takes it out (the bodies by move).
template <typename Ctx, typename Site, typename Source, typename Body, typename Continuation>
[[nodiscard]] ::foundation::core::Result<beside_values_t<Ctx, Site, Body, Continuation>,
                                         start_error_t<Body, Continuation>>
run_beside_(Ctx const& ctx, Source& source, Body body, Continuation continuation) noexcept {
    using BodyCtx = body_context_t<Ctx, Site, 0>;
    using Values = beside_values_t<Ctx, Site, Body, Continuation>;
    using Beside = ::foundation::core::Result<Values, start_error_t<Body, Continuation>>;
    joined_frame_<Ctx, BodyCtx, Body> frame{.body = FrameSlot<Body>{static_cast<Body&&>(body)}, .ctx = &ctx};
    thread_task task{::foundation::core::ErasedCall::of<&joined_frame_<Ctx, BodyCtx, Body>::run>(frame)};
    CallProcess const process{};
    CallThreads<Source> threads{};
    ::foundation::core::Alloc const alloc =
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx);
    // The start keeps a test and an expect.  The refusal gives the body and
    // the continuation back, and the join takes the task, each in this frame.
    // An arm of a match would move the two through its captures.
    // An owner of parked threads holds tasks of its own class, so a task by reference reads as
    // a store into the owner.  It takes the task as a View, as the doors of more bodies do.
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> started = [&]() noexcept {
        if constexpr (std::same_as<CallThreads<Source>, NewThreads>) {
            return threads.start_one(task, source, alloc);
        } else {
            return threads.start(::foundation::core::detail::view_of_object_(task), source, alloc);
        }
    }();
    if (started.is_err()) {
        ::foundation::os::Errno const error = std::move(started).err().expect("a refused start holds its error");
        // No thread ran, so the slot still holds the body (the errors).
        if constexpr (holds_linear_part_<Body, Continuation>) {
            return Beside{::foundation::core::err(RefusedStart<Body, Continuation>{
                error, ::foundation::core::Record<Body, Continuation>{std::move(frame.body).take(),
                                                                      static_cast<Continuation&&>(continuation)}})};
        } else {
            static_cast<void>(std::move(frame.body).take());
            return Beside{::foundation::core::err(error)};
        }
    }
    // The once door owns the continuation, calls it one time and ends it.
    if constexpr (std::is_void_v<::foundation::linear::once_result_t<Continuation>>) {
        ::foundation::linear::call_once(static_cast<Continuation&&>(continuation));
        process.expect_at_a_join(1);
        threads.join_one(task, alloc);
        threads.give_back();
        if constexpr (std::same_as<Values, ::foundation::core::Unit>) {
            std::move(frame.body).expect_taken("the thread of the body took it");
            return Beside{::foundation::core::Unit{}};
        } else {
            return Beside{Values{std::move(frame).take_value(), ::foundation::core::Unit{}}};
        }
    } else {
        beside_result_t_<Continuation> continued =
            ::foundation::linear::call_once(static_cast<Continuation&&>(continuation));
        process.expect_at_a_join(1);
        threads.join_one(task, alloc);
        threads.give_back();
        return Beside{Values{std::move(frame).take_value(), std::move(continued)}};
    }
}

}  // namespace detail

// Runs the body on a thread of its own with the options, runs the
// continuation on the calling thread at the same time, and joins the thread
// when the continuation returns (the thread beside the caller).  A start that
// fails is the error of the call, and the continuation does not run then
// (the errors).  The body gets the context body_context_t<Ctx, Site, 0> (the
// context of a body).
template <typename Ctx, typename Body, typename Continuation, typename... Refused,
          ::foundation::brand::IsBrand Site = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && (!NamesABodyAsAnLvalue<Body>)
         && CtxStartsThreads<Ctx> && JoinedBody<Body, body_context_t<Ctx, Site, 0>> && BesideContinuation<Continuation>
         && BesidePartsStoreNoBorrow<Body, beside_caller_policy, Continuation>
[[nodiscard]] ::foundation::core::scope_result_t<
    Site, ::foundation::core::Result<beside_values_t<Ctx, Site, Body, Continuation>, start_error_t<Body, Continuation>>>
run_beside(Ctx const& ctx, ThreadOptions const& options, Body&& body, Continuation continuation) noexcept {
    constexpr ::foundation::closure::ClosureVerdict verdict =
        ::foundation::closure::check_closure(^^Body, beside_caller_policy, "run_beside");
    static_assert(verdict.is_admitted(), verdict);
    static_assert(::foundation::core::EndNoChannelOfAnother<Body, Continuation>,
                  "run_beside: " CRUCIBLE_CHANNEL_OF_ANOTHER_BODY_REFUSAL);
    return detail::run_beside_<Ctx, Site>(ctx, options, static_cast<Body&&>(body),
                                          static_cast<Continuation&&>(continuation));
}

// A body that the caller names as an lvalue stays an object of the caller
// (the bodies by move).
template <typename Ctx, typename Body, typename Continuation>
    requires NamesABodyAsAnLvalue<Body>
void run_beside(Ctx const& /*ctx*/, ThreadOptions const& /*options*/, Body&& /*body*/,
                Continuation /*continuation*/) = delete("run_beside takes its body by move: write the lambda in the "
                                                        "call, or pass std::move(body)");

// A call with a body or a continuation that stores a borrow outside it binds to
// this overload, so the refusal gives its reason (the stores of a body).
template <typename Ctx, typename Body, typename Continuation>
    requires(!NamesABodyAsAnLvalue<Body>)
             && CtxStartsThreads<Ctx> && (!BesidePartsStoreNoBorrow<Body, beside_caller_policy, Continuation>)
void run_beside(Ctx const& /*ctx*/, ThreadOptions const& /*options*/, Body&& /*body*/,
                Continuation /*continuation*/) = delete("run_beside: " CRUCIBLE_STORING_THREAD_BODY_REFUSAL);

// The index of the thread of a body of run_beside_each, from 0 to the count
// less one (the thread beside the caller).
using BesideIndex = ::foundation::core::Id<struct BesideIndexTag, std::uint32_t>;

// A count of the threads of run_beside_each, from 0 to Max.
template <std::size_t Max>
using BesideCount = ::foundation::core::Index<Max + 1>;

// The policy of a body of run_beside_each: beside the caller, more than one
// call, and one object that many threads call at the same time (the thread
// beside the caller).  The door gives the check the body as a const object,
// because one thread reads what another one left in a mutable member.  The
// constraint of the door asks the store gate of the continuation.
inline constexpr ::foundation::closure::DoorPolicy beside_each_policy{::foundation::closure::Crossing::BesideCaller,
                                                                      ::foundation::closure::QttGrade::Omega,
                                                                      ::foundation::closure::BodyStores::Refused, true};

// A body of run_beside_each: each thread calls it through a reference to
// const with the index of the thread, and it gives nothing.
template <typename Body>
concept BesideEachBody = ::foundation::linear::LentNothrowCall<Body const&, BesideIndex>
                      && std::is_void_v<::foundation::linear::lent_result_t<Body const&, BesideIndex>>;

namespace detail {

// The context of a body of run_beside_rights (the thread for each right): the
// row of the context of the call, and no name of a thread.
struct right_threads_;
template <typename Ctx>
using right_child_t_ = ::foundation::effects::child_thread<::foundation::effects::brand_of_t<Ctx>, right_threads_, 0>;
template <typename Ctx>
using right_context_t_ = decltype(::foundation::effects::erase_thread(
    std::declval<::foundation::effects::child_context_t<Ctx, right_child_t_<Ctx>> const&>()));

// The threads of one call of a counted door, in the frame of that door: the
// frames and the tasks.  Each thread reads the one Shared object of the call and
// its index, and it owns what its Held object holds.
template <typename Shared, typename Held, std::size_t Bound>
class counted_threads_;

// What the thread of one index reads.  The frames live in the frame of a counted
// door, which joins each thread before it returns.
template <typename Shared, typename Held>
struct beside_frame_ {
    Shared const* shared = nullptr;
    BesideIndex index{0};
    // The four bytes after the index, so the frame holds no padding byte, and
    // the array of the frames takes each bound that a BesideCount allows.
    std::uint32_t pad = 0;
    [[no_unique_address]] Held held{};
};

// A thread of run_beside_each holds nothing of its own.
struct holds_nothing_ {};

template <typename Body>
CRUCIBLE_INLINE void run_beside_each_body_(beside_frame_<Body, holds_nothing_> const& frame) noexcept {
    ::foundation::linear::call_lent(*frame.shared, frame.index);
}

// The right of one thread of run_beside_rights, from the call of the door until
// the thread takes it.  The end of a slot that still holds its right ends the
// process: no correct run reaches it, so the door drops no right.
template <typename Right>
class[[= ::foundation::linear::scope_end_door{}]] right_slot_ final {
    ::foundation::core::Option<Right> right_{};

public:
    constexpr right_slot_() noexcept = default;
    right_slot_(right_slot_ const&) = delete("a slot stays in the frame of its thread");
    right_slot_& operator=(right_slot_ const&) = delete("a slot stays in the frame of its thread");
    constexpr ~right_slot_() {
        static_cast<::foundation::core::Option<Right>&&>(right_).expect_none(
            "the slot of a thread ends with a right that no thread took");
    }

    constexpr void fill(Right right) & noexcept { right_.fill(static_cast<Right&&>(right)); }
    [[nodiscard]] constexpr Right take() & noexcept {
        return right_.take().expect("the slot of a thread gives its right one time");
    }
};

// What each thread of one call of run_beside_rights reads.
template <typename Ctx, typename Body>
struct right_call_ {
    Body const* body = nullptr;
    Ctx const* ctx = nullptr;
};

// The thread of one right.  It mints the context of its body, so that context
// exists only on this thread.  The proof that the body gives back holds no
// byte, and its type did its work at the constraint of the door.
template <typename Ctx, typename Body, typename Right>
CRUCIBLE_INLINE void run_beside_right_body_(beside_frame_<right_call_<Ctx, Body>, right_slot_<Right>>& frame) noexcept {
    right_context_t_<Ctx> const own_ctx = ::foundation::effects::erase_thread(
        ::foundation::effects::detail::mint_thread_context_<right_child_t_<Ctx>>(*frame.shared->ctx));
    static_cast<void>(::foundation::linear::call_lent(*frame.shared->body, frame.index, frame.held.take(), own_ctx));
}

// The proof that a right ended: its EndProof, or for a Record of rights a Record with the
// proof of each part (the thread for each right).
template <typename Right>
struct proof_of_right_ {
    using type = ::foundation::EndProof<Right>;
};
template <typename... Parts>
struct proof_of_right_<::foundation::core::Record<Parts...>> {
    using type = ::foundation::core::Record<typename proof_of_right_<Parts>::type...>;
};

}  // namespace detail

// A right that run_beside_rights gives to a thread: a linear value that can move
// to a thread beside its sender (the thread for each right).
template <typename Right>
concept ThreadRight = ::foundation::linear::LinearValue<Right> && ::foundation::transfer::SendableBeside<Right>;

// A body of run_beside_rights: each thread calls it through a reference to const
// with its index, its right by value and its context.
template <typename Body, typename Right, typename Ctx>
concept BesideRightCall =
    ::foundation::linear::LentNothrowCall<Body const&, BesideIndex, Right, detail::right_context_t_<Ctx> const&>;

// Such a body that gives back the proof that its right ended (the thread for
// each right).
template <typename Body, typename Right, typename Ctx>
concept BesideRightBody =
    BesideRightCall<Body, Right, Ctx>
    && std::same_as<
        ::foundation::linear::lent_result_t<Body const&, BesideIndex, Right, detail::right_context_t_<Ctx> const&>,
        typename detail::proof_of_right_<Right>::type>;

// A call with a body or a continuation that stores a borrow outside it binds to
// this overload, so the refusal gives its reason (the stores of a body).
template <typename Ctx, std::size_t Bound, typename Body, typename Continuation>
    requires CtxStartsThreads<Ctx> && (!BesidePartsStoreNoBorrow<Body, beside_each_policy, Continuation>)
void run_beside_each(Ctx const& ctx, ThreadOptions const& options, ::foundation::core::Index<Bound> count, Body body,
                     Continuation continuation) = delete("run_beside_each: " CRUCIBLE_STORING_THREAD_BODY_REFUSAL);

}  // namespace fixy::thread

namespace foundation::core {

// The door of the thread doors of fixy/os/ThreadTasks.h to the key of the
// frame doors (the doors of the owners above foundation/core/Frame.h).  Its
// one member is private, and counted_threads_ is its one friend.  The
// invariant: counted_threads_ reads the runs of its own two FixedArrays, the
// frames and the tasks.  The counted door that builds it in its frame joins each
// thread that reads them before it returns.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class ThreadTasksFrameKeyDoor final : ::foundation::NoObject<ThreadTasksFrameKeyDoor> {
    template <typename Shared, typename Held, std::size_t Bound>
    friend class ::fixy::thread::detail::counted_threads_;

    // The key of the frame doors, for the runs of the arrays of the door.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

}  // namespace foundation::core

namespace fixy::thread {

namespace detail {

template <typename Shared, typename Held, std::size_t Bound>
class counted_threads_ final {
    using Slot = ::foundation::core::Index<Bound>;
    using Frame = beside_frame_<Shared, Held>;
    // Each slot is below Bound, so its index fits the 32 bits of a BesideIndex.
    static_assert(Bound <= (std::size_t{1} << 32), "a counted door of threads: the index of a thread fits in 32 bits");

    ::foundation::core::FixedArray<Frame, Bound> frames_{};
    ::foundation::core::FixedArray<thread_task, Bound> tasks_{};

    // A task holds the address of its frame for the start door of a thread, so
    // the two arrays give their runs through the keyed run of a frame.
    [[nodiscard]] ::foundation::core::View<Frame, Bound> frame_view_() noexcept {
        return frame_run_(::foundation::core::ThreadTasksFrameKeyDoor::key_(), frames_);
    }
    [[nodiscard]] ::foundation::core::View<thread_task, Bound> task_view_() noexcept {
        return frame_run_(::foundation::core::ThreadTasksFrameKeyDoor::key_(), tasks_);
    }

public:
    // Gives a right to the thread of a slot, before the start.
    template <typename Right>
    void give(Slot slot, Right right) noexcept
        requires std::same_as<Held, right_slot_<Right>>
    {
        frame_view_().at(slot).held.fill(static_cast<Right&&>(right));
    }

    // Starts the threads of the first count slots, each with its frame, which Run
    // takes.  The count is an index of the bound, so the prefix of the run of Bound
    // tasks holds them with no check.  A task does not copy, so the loop writes the
    // work of each task.
    template <auto Run, typename Threads, typename Source>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    start(Threads& threads, Shared const& shared, Slot count, Source& source,
          ::foundation::core::Alloc alloc) noexcept {
        for (Slot const slot : ::foundation::core::IndexRange<Bound>{}) {
            if (slot.raw() >= count.raw()) break;
            Frame& frame = frame_view_().at(slot);
            frame.shared = &shared;
            frame.index = BesideIndex{::foundation::core::wrapping_narrow<std::uint32_t>(slot.raw())};
            task_view_().at(slot).work = ::foundation::core::ErasedCall::of<Run>(frame);
        }
        return threads.start(task_view_().prefix(count), source, alloc);
    }

    // Joins the thread of each of the first count slots.
    template <typename Threads>
    void join(Threads& threads, Slot count, ::foundation::core::Alloc alloc) noexcept {
        threads.join(task_view_().prefix(count), alloc);
        threads.give_back();
    }

    // Moves the rights of the first count slots into a list, in their order,
    // after a start that ran no thread.
    template <typename Right>
    [[nodiscard]] ::foundation::core::FixedList<Right, Bound - 1> take_rights_back(Slot count) noexcept
        requires std::same_as<Held, right_slot_<Right>>
    {
        ::foundation::core::FixedList<Right, Bound - 1> rights{};
        for (Slot const slot : ::foundation::core::IndexRange<Bound>{}) {
            if (slot.raw() >= count.raw()) break;
            static_cast<void>(rights.append(frame_view_().at(slot).held.take())
                                  .expect("the list has room for each right of the call"));
        }
        return rights;
    }
};

}  // namespace detail

namespace detail {

// run_beside_each on the threads of the source.
template <typename Ctx, typename Source, std::size_t Bound, typename Body, typename Continuation>
[[nodiscard]] ::foundation::core::Result<beside_result_t_<Continuation>, start_error_t<Continuation>>
run_beside_each_(Ctx const& ctx, Source& source, ::foundation::core::Index<Bound> count, Body body,
                 Continuation continuation) noexcept {
    ::foundation::linear::lend_kept(body);
    constexpr ::foundation::closure::ClosureVerdict verdict =
        ::foundation::closure::check_closure(^^Body const&, beside_each_policy, "run_beside_each");
    static_assert(verdict.is_admitted(), verdict);
    static_assert(::foundation::core::EndNoChannelOfAnother<Body, Continuation>,
                  "run_beside_each: " CRUCIBLE_CHANNEL_OF_ANOTHER_BODY_REFUSAL);
    using Continued = ::foundation::core::Result<beside_result_t_<Continuation>, start_error_t<Continuation>>;
    counted_threads_<Body, holds_nothing_, Bound> frames{};
    CallProcess const process{};
    CallThreads<Source> threads{};
    // The start keeps a test and an expect.  A fixture refuses the body with
    // the static_assert above, and GCC then goes on in this body with the
    // reflected constraints of Option and Result spoiled.  A loop over the
    // error here gives a second error, which hides the reason of the fixture.
    ::foundation::core::Alloc const alloc =
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx);
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> started =
        frames.template start<&run_beside_each_body_<Body>>(threads, body, count, source, alloc);
    if (started.is_err()) {
        ::foundation::os::Errno const error = std::move(started).err().expect("a refused start holds its error");
        // The body holds no linear value (beside_each_policy), so only the
        // continuation can come back (the errors).
        if constexpr (holds_linear_part_<Continuation>) {
            return Continued{::foundation::core::err(RefusedStart<Continuation>{
                error, ::foundation::core::Record<Continuation>{static_cast<Continuation&&>(continuation)}})};
        } else {
            return Continued{::foundation::core::err(error)};
        }
    }
    if constexpr (std::is_void_v<::foundation::linear::once_result_t<Continuation>>) {
        ::foundation::linear::call_once(static_cast<Continuation&&>(continuation));
        process.expect_at_a_join(count.raw());
        frames.join(threads, count, alloc);
        return Continued{::foundation::core::Unit{}};
    } else {
        beside_result_t_<Continuation> continued =
            ::foundation::linear::call_once(static_cast<Continuation&&>(continuation));
        process.expect_at_a_join(count.raw());
        frames.join(threads, count, alloc);
        return Continued{std::move(continued)};
    }
}

// run_beside_rights on the threads of the source.
template <typename Ctx, typename Source, typename Right, std::size_t Max, typename Body, typename Continuation>
[[nodiscard]] ::foundation::core::Result<beside_result_t_<Continuation>,
                                         RefusedStart<::foundation::core::FixedList<Right, Max>, Continuation>>
run_beside_rights_(Ctx const& ctx, Source& source, ::foundation::core::FixedList<Right, Max>&& rights, Body body,
                   Continuation continuation) noexcept {
    ::foundation::linear::lend_kept(body);
    constexpr ::foundation::closure::ClosureVerdict verdict =
        ::foundation::closure::check_closure(^^Body const&, beside_each_policy, "run_beside_rights");
    static_assert(verdict.is_admitted(), verdict);
    // A right can borrow a channel too, so it stands beside the two bodies.
    static_assert(::foundation::core::EndNoChannelOfAnother<Body, Continuation, Right>,
                  "run_beside_rights: " CRUCIBLE_CHANNEL_OF_ANOTHER_BODY_REFUSAL);
    using Rights = ::foundation::core::FixedList<Right, Max>;
    using Continued = ::foundation::core::Result<beside_result_t_<Continuation>, RefusedStart<Rights, Continuation>>;
    BesideCount<Max> const count = BesideCount<Max>::check(rights.size()).expect("a list holds at most Max rights");
    using Call = right_call_<Ctx, Body>;
    Call const call{.body = &body, .ctx = &ctx};
    counted_threads_<Call, right_slot_<Right>, Max + 1> frames{};
    CallProcess const process{};
    CallThreads<Source> threads{};
    // The last right of the list goes first, so no right moves inside the list.
    for (std::size_t left = count.raw(); left != 0; --left) {
        frames.give(BesideCount<Max>::check(left - 1).expect("a position of the list is below Max"),
                    rights.take_last().expect("the list holds each right that it counted"));
    }
    static_cast<Rights&&>(rights).expect_empty("each right of the list has a thread");
    ::foundation::core::Alloc const alloc =
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx);
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> started =
        frames.template start<&run_beside_right_body_<Ctx, Body, Right>>(threads, call, count, source, alloc);
    if (started.is_err()) {
        ::foundation::os::Errno const error = std::move(started).err().expect("a refused start holds its error");
        return Continued{::foundation::core::err(RefusedStart<Rights, Continuation>{
            error, ::foundation::core::Record<Rights, Continuation>{frames.template take_rights_back<Right>(count),
                                                                    static_cast<Continuation&&>(continuation)}})};
    }
    if constexpr (std::is_void_v<::foundation::linear::once_result_t<Continuation>>) {
        ::foundation::linear::call_once(static_cast<Continuation&&>(continuation));
        process.expect_at_a_join(count.raw());
        frames.join(threads, count, alloc);
        return Continued{::foundation::core::Unit{}};
    } else {
        beside_result_t_<Continuation> continued =
            ::foundation::linear::call_once(static_cast<Continuation&&>(continuation));
        process.expect_at_a_join(count.raw());
        frames.join(threads, count, alloc);
        return Continued{std::move(continued)};
    }
}

}  // namespace detail

// Starts count threads with the options, and each calls the body with its
// index.  The continuation runs on the calling thread at the same time, and
// the door joins each thread when the continuation returns (the thread beside
// the caller).  The call gives the value of the continuation, or Unit when it
// gives nothing.  A first start that fails is the error of the call, and then
// no body and no continuation run (the errors).  Complexity: one start and one
// join for each thread, and a frame that holds Bound tasks.
template <typename Ctx, std::size_t Bound, typename Body, typename Continuation>
    requires CtxStartsThreads<Ctx> && BesideEachBody<Body> && BesideContinuation<Continuation>
          && BesidePartsStoreNoBorrow<Body, beside_each_policy, Continuation>
[[nodiscard]] ::foundation::core::Result<detail::beside_result_t_<Continuation>, start_error_t<Continuation>>
run_beside_each(Ctx const& ctx, ThreadOptions const& options, ::foundation::core::Index<Bound> count, Body body,
                Continuation continuation) noexcept {
    return detail::run_beside_each_(ctx, options, count, static_cast<Body&&>(body),
                                    static_cast<Continuation&&>(continuation));
}

// Starts one thread for each right with the options, and the thread of index k
// calls the body with k, the right at position k and its own context (the thread
// for each right).  The body gives back the EndProof of its right.  The
// continuation runs on the calling thread at the same time, and the door joins
// each thread when the continuation returns.  The call gives the value of the
// continuation, or Unit when it gives nothing.  A first start that fails runs no
// body, and its error holds the rights in their order.  Complexity: one start
// and one join for each right, and a frame that holds Max + 1 tasks.
template <typename Ctx, ThreadRight Right, std::size_t Max, typename Body, typename Continuation>
    requires CtxStartsThreads<Ctx> && BesideRightBody<Body, Right, Ctx> && BesideContinuation<Continuation>
          && BesidePartsStoreNoBorrow<Body, beside_each_policy, Continuation>
[[nodiscard]] ::foundation::core::Result<detail::beside_result_t_<Continuation>,
                                         RefusedStart<::foundation::core::FixedList<Right, Max>, Continuation>>
run_beside_rights(Ctx const& ctx, ThreadOptions const& options, ::foundation::core::FixedList<Right, Max>&& rights,
                  Body body, Continuation continuation) noexcept {
    return detail::run_beside_rights_(ctx, options, std::move(rights), static_cast<Body&&>(body),
                                      static_cast<Continuation&&>(continuation));
}

// A body with no proof binds to this overload, so the refusal names the right
// that can end with no use (the thread for each right).
template <typename Ctx, ThreadRight Right, std::size_t Max, typename Body, typename Continuation>
    requires CtxStartsThreads<Ctx> && BesideRightCall<Body, Right, Ctx> && (!BesideRightBody<Body, Right, Ctx>)
void run_beside_rights(Ctx const& ctx, ThreadOptions const& options, ::foundation::core::FixedList<Right, Max>&& rights,
                       Body body, Continuation continuation) =
    delete("run_beside_rights: the body gives back no proof that its right ended at its consumer, so a thread can end "
           "with no arrival, and each other side waits for ever.  Return the EndProof of the right on each path: the "
           "result of its consumer, such as std::move(arrival).arrive(ctx).  For a Record of rights, return a Record "
           "with the proof of each part");

// A right that cannot move to a thread beside its sender binds to this overload,
// so the refusal gives its reason (the thread for each right).
template <typename Ctx, ::foundation::linear::LinearValue Right, std::size_t Max, typename Body, typename Continuation>
    requires CtxStartsThreads<Ctx> && (!::foundation::transfer::SendableBeside<Right>)
void run_beside_rights(Ctx const& ctx, ThreadOptions const& options, ::foundation::core::FixedList<Right, Max>&& rights,
                       Body body, Continuation continuation) =
    delete("run_beside_rights: a right of the list cannot move to a thread that runs beside its sender.  Such a right "
           "holds a borrow of an object that two threads cannot write at the same time, or a value of its own thread "
           "(SendableBeside of foundation/Transfer.h)");

// A call with a body or a continuation that stores a borrow outside it binds to
// this overload, so the refusal gives its reason (the stores of a body).
template <typename Ctx, ThreadRight Right, std::size_t Max, typename Body, typename Continuation>
    requires CtxStartsThreads<Ctx> && BesideRightBody<Body, Right, Ctx>
              && (!BesidePartsStoreNoBorrow<Body, beside_each_policy, Continuation>)
void run_beside_rights(Ctx const& ctx, ThreadOptions const& options, ::foundation::core::FixedList<Right, Max>&& rights,
                       Body body,
                       Continuation continuation) = delete("run_beside_rights: " CRUCIBLE_STORING_THREAD_BODY_REFUSAL);

// The reason of a raw probe (the raw probe).  Only a string literal that is
// not empty gives one, so the reason names the probe at the call.
class RawProbeReason {
public:
    template <std::size_t Length>
        requires(Length > 1)
    consteval RawProbeReason(char const (&literal)[Length]) noexcept : text_{literal} {}

    [[nodiscard]] constexpr ::foundation::core::TextView text() const noexcept { return text_; }

private:
    ::foundation::core::TextView text_{};
};

// A context that is the authority of a raw probe: one that owns Test (the
// raw probe).
template <typename TestCtx>
concept CtxRunsRawProbes = ::foundation::effects::CtxOwnsCapability<TestCtx, ::foundation::effects::Effect::Test>;

// run_joined for a test that probes raw behavior, with the reason of the
// probe (the raw probe).  The bodies, their contexts, the values and the
// errors are those of run_joined.
template <typename Ctx, typename TestCtx, typename... Bodies, ::foundation::brand::IsBrand Site = CRUCIBLE_SCOPE_BRAND>
    requires(!NamesABodyAsAnLvalue<Bodies...>) && CtxStartsThreads<Ctx> && CtxRunsRawProbes<TestCtx>
         && (sizeof...(Bodies) > 0) && JoinedBodies<Ctx, Site, Bodies...>
[[nodiscard]] ::foundation::core::scope_result_t<
    Site, ::foundation::core::Result<joined_values_t<Ctx, Site, Bodies...>, start_error_t<Bodies...>>>
run_joined_raw_probe(Ctx const& ctx, TestCtx const& /*test*/, RawProbeReason /*reason*/, ThreadOptions const& options,
                     Bodies&&... bodies) noexcept {
    (detail::check_raw_probe_body_<Bodies>(), ...);
    return detail::run_joined_<Ctx, Site>(ctx, options, std::index_sequence_for<Bodies...>{},
                                          static_cast<Bodies&&>(bodies)...);
}

// A body that the caller names as an lvalue stays an object of the caller
// (the bodies by move).
template <typename Ctx, typename TestCtx, typename... Bodies>
    requires NamesABodyAsAnLvalue<Bodies...>
void run_joined_raw_probe(Ctx const& /*ctx*/, TestCtx const& /*test*/, RawProbeReason /*reason*/,
                          ThreadOptions const& /*options*/, Bodies&&... /*bodies*/) =
    delete("run_joined_raw_probe takes each body by move, so that two bodies are two objects: write the lambda in "
           "the call, or pass std::move(body)");

}  // namespace fixy::thread

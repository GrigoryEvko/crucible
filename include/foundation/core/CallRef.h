#pragma once

// A reference to a callable of one signature, with no type of the callable
// in its own type.
//
//   CallRef<R(Args...) noexcept>{callable}
//                       the callable object that a name holds
//   CallRef<R(Args...) noexcept>::of<&function>()
//                       a function
//   CallRef<R(Args...) noexcept>::bind<&Class::member>(object)
//                       a member function of an object that a name holds
//   call_ref(args...)   calls the callable with the arguments
//   mint_erased_address(object)
//                       the erased address of an object, which a thunk of
//                       its type reads back (the erased address)
//   ErasedCall::of<&run>(frame)
//                       a frame and the function that takes exactly that
//                       frame, for the work of a thread (the erased call)
//
// Shape
//     A CallRef is two words: the erased address of the callable, and a
//     thunk that calls the callable at that address.  It owns nothing, it
//     allocates nothing, and it has no virtual call.  The signature is
//     noexcept, so a callable that can throw does not fit.  A call is one
//     indirect call through the thunk, and the thunk inlines the call of the
//     callable.
//
// Borrow
//     A CallRef borrows its callable, as a Ref borrows its object.  It
//     refuses the one shape that always dangles: a callable or an object
//     that is a temporary.  The constructor and bind of an rvalue are
//     deleted.  A CallRef has no copy and no move.  No new-expression builds
//     one, and no owner of the base builds one in its storage, such as a Box
//     or a SegmentList (StorableObject of foundation/core/Storage.h).  So it
//     lives where its initializer builds it: in a frame, or in a member of an
//     object that the frame holds.  A function, as of<>
//     gives it, has no object, so it never dangles.
//
//     A CallRef holds an erased address, which is a borrow, so no object of
//     static or thread storage duration holds a CallRef (the erased
//     address).  A const object whose constant initializer names only
//     objects of static storage, such as a CallRef of a function, passes.
//
//     What stays open, stated rather than implied: a member of an object
//     of automatic storage that outlives the callable can still hold a
//     CallRef, and a call through it then reads an object that ended.  The
//     holder keeps the callable alive while a CallRef of it can run.
//
// Door of the base
//     A callable can put a View of its own array into an object that it captures,
//     and it can keep an argument.  The type of a CallRef shows neither.  So a
//     frame door, a wait and a step of a session refuse a CallRef as their body,
//     and they refuse a body that captures one (calls_erased of
//     foundation/core/TypeParts.h, which the store check of
//     foundation/core/CaptureStore.h reads).  A caller has these ways:
//       - It gives the door the callable itself.  A function that takes a body for
//         a door is a template of the body, and it takes no CallRef.
//       - The body calls no CallRef.  It gives a value out, and the caller calls
//         the CallRef after the door returned.
//     A CallRef stays right where no door of the base calls it: as a parameter of
//     a function in a source file, or as a member that its holder calls.  So an
//     object can bind its own member function to itself, as a Vigil does with the
//     callback of its background thread.  The holder calls it outside each door,
//     or in a body of a ProofCell, whose gate does not count a CallRef.
//
// Scope brand
//     A CallRef erases the type of its callable, so its own type names no
//     brand of the callable.  The rule brand-escape reads the brands in the
//     type of an object, so it cannot see a scope brand behind a CallRef.  A
//     static CallRef of a function of a library would then call the function
//     after the scope of with_library closed the library.  So the
//     constructor and bind refuse a callable or an object that holds a scope
//     brand (foundation/Brand.h), as erase_brand of foundation/core/Ref.h
//     refuses a scope brand.
//
//     The walk of the gate (HoldsScopeBrand of foundation/core/ScopeMint.h)
//     reads the template arguments of each class, and
//     the members and the bases of each local class: a closure, or a class
//     that a function defines, also inside a class of that function.  A
//     class of a namespace cannot name a scope brand in a member, because
//     only the body of a scope mint can name its brand.  So the walk reads no
//     member of such a class, and a CallRef of a large object costs a read of
//     its template arguments only.  The walk goes through references,
//     pointers and arrays.  It has no depth limit, so no brand is too deep
//     for it.  It reads each class one time, so it ends on a local class
//     that points to itself.  It is a predicate of the walk engine of
//     foundation/core/TypeWalk.h, so it takes at most 512 types from one
//     root, and a root that reaches more stops the build, as a local class
//     whose state reflection does not show does.
//
// The gates of the shape are the builtins of the compiler.  The gate of the
// scope brand reads the type by reflection.

#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Ref.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/core/TypeParts.h>

#include <cstddef>
#include <meta>

namespace foundation::core {

// A type that holds no scope brand, so a CallRef can erase it (scope brand,
// holds_scope_brand_ of foundation/core/ScopeMint.h).
template <class T>
concept HoldsNoScopeBrand = !detail::holds_scope_brand_(^^T);

// A result of a call that the signature with the result R can give back:
// any result for void, and a result that converts to R otherwise.
template <class Result, class R>
concept CallResultFits = __is_same(R, void) || __is_convertible(Result, R);

// A callable object that a CallRef of R(Args...) noexcept can call: an
// object type that is not const and not volatile, whose call with the
// arguments does not throw and gives a result that fits.
template <class F, class R, class... Args>
concept CallRefTarget = __is_object(F) && !__is_const(F) && !__is_volatile(F) && requires(F& callable, Args&&... args) {
    { callable(static_cast<Args&&>(args)...) } noexcept -> CallResultFits<R>;
};

// A function that a CallRef of R(Args...) noexcept can call.
template <auto Function, class R, class... Args>
concept CallRefFunction = requires(Args&&... args) {
    { Function(static_cast<Args&&>(args)...) } noexcept -> CallResultFits<R>;
};

// A member function of T that a CallRef of R(Args...) noexcept can call on
// an object of T.
template <auto Member, class T, class R, class... Args>
concept CallRefMember = __is_object(T) && requires(T& object, Args&&... args) {
    { (object.*Member)(static_cast<Args&&>(args)...) } noexcept -> CallResultFits<R>;
};

// An object whose address an ErasedAddress can hold: an object type that is
// not an array, not const and not volatile, and no type of bytes.  The
// address of bytes erases no type, and a const object gives a pointer that
// only reads.
template <class T>
concept ErasableObject =
    __is_object(T) && !__is_array(T) && !__is_const(T) && !__is_volatile(T) && !__is_same(T, char)
    && !__is_same(T, signed char) && !__is_same(T, unsigned char) && !__is_same(T, char8_t) && !__is_same(T, std::byte);

class ErasedAddress;

template <class T>
    requires ErasableObject<T>
[[= erasure_door{}]] [[nodiscard]] constexpr ErasedAddress mint_erased_address(T& object) noexcept;

namespace detail {

template <class T>
    requires ErasableObject<T>
[[nodiscard]] constexpr T& restore_erased_(ErasedAddress address) noexcept;

}  // namespace detail

// Erased address
//   The address of an object whose type a holder erases: the callable of a
//   CallRef, or the frame of a task of a thread.  The address is private.
//   Only mint_erased_address builds one from an object, and only
//   detail::restore_erased_<T>(address) reads it back, as a reference to an
//   object of the type T.  So the holder keeps no pointer to void that can
//   write the object: a copy of bytes, read() and recv() take no erased
//   address.  The quarantine plugin reads the conversion in the mint as no
//   view of bytes (the mark erasure_door of foundation/ByteSeal.h), and it
//   refuses each other view of the bytes of a type that holds the tag of a
//   sum.
//
//   The read back names no type of its own, so it reads the address as any
//   type that the caller names.  A holder of the base calls it only with the
//   type that it erased, in the thunk of that type, as a cast back of a
//   pointer to void does.  A different type, or a read back of the empty
//   address that the default constructor gives, is undefined.  So the read
//   back is a door of detail, and the rule owners refuses each use of it
//   outside the base.  The seal refuses std::bit_cast and a lifetime start
//   over bytes, so no address comes from bytes, and the ABI still passes the
//   address in one register.
//
//   An erased address is a borrow of its object, as a View is.  It states
//   refers{} of foundation/Transfer.h with no target, because its type erases
//   the type of the object.  So the rule view-escape of the quarantine plugin
//   refuses an object of static or thread storage duration that holds an
//   erased address (the kind static-borrow), also inside a CallRef or a
//   class that holds one.  Such an object lives past each frame, and code that
//   runs after the end of the object, or inside a frame of its owner, could
//   reach the object through it.  A const object whose constant initializer
//   names only objects of static storage passes.  The store check of a frame
//   body, the walk of the transfer properties and HoldsNoBorrow read an erased
//   address as a borrow with no target, as they read a pointer to void.  The
//   walk of an erased object of foundation/core/Frame.h reads the pointer to
//   void of the erased address.
class [[nodiscard]][[= ::foundation::transfer::refers{}]] ErasedAddress final {
    void* address_ = nullptr;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr explicit ErasedAddress(void* address) noexcept : address_{address} {}

    template <class T>
        requires ErasableObject<T>
    friend constexpr ErasedAddress mint_erased_address(T& object) noexcept;

    template <class T>
        requires ErasableObject<T>
    friend constexpr T& detail::restore_erased_(ErasedAddress address) noexcept;

public:
    // The empty address, of a holder that holds no object, such as a CallRef
    // of a function.
    constexpr ErasedAddress() noexcept = default;
};

// The erased address of an object that a name holds.
template <class T>
    requires ErasableObject<T>
[[= erasure_door{}]] [[nodiscard]] constexpr ErasedAddress mint_erased_address(T& object) noexcept {
    return ErasedAddress{static_cast<void*>(__builtin_addressof(object))};
}

namespace detail {

// The object at the address, as the type T that the holder erased (the
// erased address).  Only a holder of the base calls it, in the thunk of the
// type that it erased.
template <class T>
    requires ErasableObject<T>
[[nodiscard]] constexpr T& restore_erased_(ErasedAddress address) noexcept {
    return *static_cast<T*>(address.address_);
}

}  // namespace detail

// A function that takes exactly the frame: void(Frame&) or void(Frame const&), which
// throws nothing.  A function of a base class of the frame, or of a class that the
// frame converts to, is none.
template <auto Run, class Frame>
concept FrameFunction =
    __is_same(decltype(Run), void (*)(Frame&) noexcept) || __is_same(decltype(Run), void (*)(Frame const&) noexcept);

// Erased call
//   A frame and the function that reads it, for a call that comes later, such as the
//   work of a thread.  of<&run>(frame) takes the two together, and it compiles only
//   when run takes exactly that frame.  So no code names the type of the frame a
//   second time, and no thread reads a frame as another type.
//
//   It is two words: the erased address of the frame, and a thunk that calls run on it.
//   A run that always inlines leaves one function, as a function of the address would
//   be.  A CallRef does not do this work.  It refuses a frame that holds a value of a
//   scope, such as the end of a channel, and it has no empty state and no assignment.
//   An array of tasks needs all three.
//
//   It borrows the frame as an erased address does, so the rule view-escape refuses one
//   in static storage and one that leaves the scope of its frame.  It names no brand of
//   that scope, because one door starts tasks of different frames through one type.
//   The door that takes it keeps the frame alive until the call ended.  It hides what
//   the frame keeps, as a CallRef does, so a frame door refuses a body that captures one
//   (the door of the base).
class [[nodiscard]][[= ::foundation::transfer::refers{}]][[= calls_erased{}]] ErasedCall final {
public:
    // The empty call, of a task that has no work yet.  A call of it ends the process
    // with its reason.
    constexpr ErasedCall() noexcept = default;

    template <auto Run, class Frame>
        requires ErasableObject<Frame> && FrameFunction<Run, Frame>
    [[nodiscard]] static constexpr ErasedCall of(Frame& frame CRUCIBLE_LIFETIMEBOUND) noexcept {
        return ErasedCall{mint_erased_address(frame), &call_<Run, Frame>};
    }

    template <auto Run, class Frame>
        requires(!__is_reference(Frame))
    static void
    of(Frame&&) = delete("a call of a temporary frame dangles at the end of the full expression.  Give of a "
                         "frame that a name holds");

    // False for the empty call.  Each shared library has a thunk of its own for the
    // empty call, so an empty call from another library reads as true here.  A call of
    // it ends the process all the same.
    [[nodiscard]] constexpr bool holds_call() const noexcept { return thunk_ != &refuse_empty_; }

    // Calls the function with its frame.  It reads its two words before the function
    // begins, so the function can end the object that holds it.
    CRUCIBLE_INLINE void operator()() const noexcept { thunk_(frame_); }

private:
    using Thunk = void (*)(ErasedAddress frame) noexcept;

    constexpr ErasedCall(ErasedAddress frame, Thunk thunk) noexcept : frame_{frame}, thunk_{thunk} {}

    template <auto Run, class Frame>
    static void call_(ErasedAddress frame) noexcept {
        Run(detail::restore_erased_<Frame>(frame));
    }

    // The thunk of the empty call.  It stands in the place of a function, so a call
    // needs no test.
    [[noreturn]] CRUCIBLE_COLD static void refuse_empty_(ErasedAddress /*frame*/) noexcept {
        fatal("a call of an ErasedCall that holds no function");
    }

    ErasedAddress frame_{};
    Thunk thunk_ = &refuse_empty_;
};

template <class Signature>
class CallRef;

template <class R, class... Args>
class [[nodiscard]][[= calls_erased{}]] CallRef<R(Args...) noexcept> final {
public:
    // The callable that a name holds, which holds no scope brand.  The address
    // of the callable is the address of the reference.
    template <class F>
        requires CallRefTarget<F, R, Args...> && HoldsNoScopeBrand<F> && (!__is_same(F, CallRef))
    constexpr CallRef(F& callable) noexcept : object_{mint_erased_address(callable)}, thunk_{&call_object_<F>} {}

    // A callable that is a temporary ends at the end of the full expression.
    template <class F>
        requires(!__is_reference(F))
    CallRef(F&&) = delete("a CallRef of a temporary callable dangles at the end of the full expression.  Give the "
                          "CallRef a callable that a name holds");

    // A callable that holds a scope brand (scope brand).
    template <class F>
        requires(__is_object(F) && !HoldsNoScopeBrand<F>)
    CallRef(F&) = delete("a CallRef erases the type of its callable, so the rule brand-escape cannot read a scope "
                         "brand behind it, and a static CallRef would keep a value of the scope past the end of the "
                         "scope.  Call the callable in the scope of its brand");

    // A function, which has no object.
    template <auto Function>
        requires CallRefFunction<Function, R, Args...>
    [[nodiscard]] static constexpr CallRef of() noexcept {
        return CallRef{ErasedAddress{}, &call_function_<Function>};
    }

    // A member function of an object that a name holds, which holds no scope
    // brand.
    template <auto Member, class T>
        requires CallRefMember<Member, T, R, Args...> && HoldsNoScopeBrand<T>
    [[nodiscard]] static constexpr CallRef bind(T& object) noexcept {
        return CallRef{mint_erased_address(object), &call_member_<Member, T>};
    }

    template <auto Member, class T>
        requires(!__is_reference(T))
    static void bind(T&&) = delete("a CallRef of a member of a temporary object dangles at the end of the full "
                                   "expression.  Give bind an object that a name holds");

    // An object that holds a scope brand (scope brand).
    template <auto Member, class T>
        requires(__is_object(T) && !HoldsNoScopeBrand<T>)
    static void bind(T&) = delete("a CallRef erases the type of the object of its member, so the rule brand-escape "
                                  "cannot read a scope brand behind it, and a static CallRef would keep a value of "
                                  "the scope past the end of the scope.  Call the member in the scope of its brand");

    CallRef(CallRef const&) = delete("a CallRef lives where its initializer builds it.  A copy could outlive the "
                                     "callable");
    CallRef(CallRef&&) = delete("a CallRef lives where its initializer builds it.  A move could carry it out of the "
                                "frame");
    CallRef& operator=(CallRef const&) = delete("a CallRef refers to one callable.  Assignment would rebind it");
    CallRef& operator=(CallRef&&) = delete("a CallRef refers to one callable.  Assignment would rebind it");

    static void* operator new(decltype(sizeof(0))) = delete("a CallRef lives in a frame, not on the heap");
    static void* operator new[](decltype(sizeof(0))) = delete("a CallRef lives in a frame, not on the heap");

    // Calls the callable with the arguments.
    constexpr R operator()(Args... args) const noexcept { return thunk_(object_, static_cast<Args&&>(args)...); }

private:
    // The thunk takes each argument by reference, so an argument of a type
    // that cannot move reaches the callable with no move.
    using Thunk = R (*)(ErasedAddress, Args&&...) noexcept;

    constexpr CallRef(ErasedAddress object, Thunk thunk) noexcept : object_{object}, thunk_{thunk} {}

    // A signature with the result void drops the result of the callable.
    template <class F>
    static constexpr R call_object_(ErasedAddress object, Args&&... args) noexcept {
        if constexpr (__is_same(R, void)) {
            static_cast<void>(detail::restore_erased_<F>(object)(static_cast<Args&&>(args)...));
        } else {
            return detail::restore_erased_<F>(object)(static_cast<Args&&>(args)...);
        }
    }

    template <auto Function>
    static constexpr R call_function_(ErasedAddress, Args&&... args) noexcept {
        if constexpr (__is_same(R, void)) {
            static_cast<void>(Function(static_cast<Args&&>(args)...));
        } else {
            return Function(static_cast<Args&&>(args)...);
        }
    }

    template <auto Member, class T>
    static constexpr R call_member_(ErasedAddress object, Args&&... args) noexcept {
        if constexpr (__is_same(R, void)) {
            static_cast<void>((detail::restore_erased_<T>(object).*Member)(static_cast<Args&&>(args)...));
        } else {
            return (detail::restore_erased_<T>(object).*Member)(static_cast<Args&&>(args)...);
        }
    }

    ErasedAddress object_{};
    Thunk thunk_ = nullptr;
};

}  // namespace foundation::core

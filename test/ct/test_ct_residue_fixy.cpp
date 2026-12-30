// The bytes of a key that a call leaves on the dead stack and in the
// registers.
//
// Each form runs with 32 keys, on a stack of its own that holds one fill
// before each call (isolated_call.h).  After each call the test reads the
// whole stack and each call-used register.  A byte that differs between two
// keys depends on the key, so the form left a part of the key, or a value
// that it made from the key.  The one value that can stay is the result that
// the form releases, such as a tag.
//
// The forms are the doors of the tree that hold a key: the tag doors of
// fixy/SipHash.h, the handshake and the admission of fixy/Federation.h, and
// the admission of the private key of mTLS.  Each door runs in its compiled
// body, at the x86-64 level of the unit.  The wrapper of a form reads no
// byte of the key: it passes the address of the Secret and builds the result
// in place.
//
// Two controls run in the same program: one leaves its key in its frame, and
// one leaves its key in a register of each kind.  The test fails when it
// sees one of them clean, so it cannot pass on a call that it does not read.
//
// The test does not read a key that the caller itself holds, such as a Secret
// that the caller moves after the call.

#include "isolated_call.h"

#include <crucible/cntp/MtlsTransport.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Federation.h>
#include <fixy/Secret.h>
#include <fixy/SipHash.h>
#include <fixy/check/Check.h>
#include <foundation/Quarantine.h>
#include <foundation/core/SipHash.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/Mix.h>
#include <foundation/reflect/StableNumber.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

struct[[= ::foundation::reflect::stable_number{1}]] ResidueTestOrg {};

namespace eff = ::foundation::effects;
namespace fc = ::foundation::core;
namespace fed = ::fixy::federation;
namespace fp = ::foundation::permissions;
using ::crucible::cntp::MtlsKeyAlgorithm;
using ::fixy::Secret;
using ::fixy::check::Tally;
using fc::SipKeyBytes;
using fc::SipTag;

inline constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
inline constexpr std::size_t kRounds = 32;
inline constexpr std::size_t kMessageBytes = 40;
inline constexpr std::uint64_t kStackFill = 0x5555555555555555U;

using IoCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO>>;
using Message = ::fixy::FixedArray<std::byte, kMessageBytes>;

// N bytes that depend on the round and on the position.
template <std::size_t N>
[[nodiscard]] ::fixy::FixedArray<std::byte, N> bytes_of_round(std::size_t round) noexcept {
    return ::fixy::build_fixed_array<std::byte, N>([round](auto run) noexcept {
        std::uint64_t at = 0;
        for (std::byte& byte : run) {
            std::uint64_t const word = ::foundation::reflect::fmix64((std::uint64_t{round} << 32) + at + 1);
            byte = static_cast<std::byte>(static_cast<std::uint8_t>(word & 0xFFU));
            ++at;
        }
    });
}

[[nodiscard]] std::uint64_t word_of(SipTag const& tag) noexcept {
    return ::fixy::read_word<::fixy::ByteOrder::little>(tag.view());
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[form-result-in-place]: a wrapper builds the result of a door in place, so no byte of the key goes through a register of the wrapper")

// The storage of one object that the test starts and ends itself.  The slot names
// its own storage, so it stays in one place.
template <class T>
class Slot {
public:
    Slot() noexcept = default;
    Slot(Slot const&) = delete("the object stands in the storage of this slot");
    Slot& operator=(Slot const&) = delete("the object stands in the storage of this slot");

    template <class Make>
    void build(Make const& make) noexcept {
        object_ = ::new(static_cast<void*>(storage_)) T(make());
    }
    [[nodiscard]] T& value() & noexcept { return *object_; }
    [[nodiscard]] T const& value() const& noexcept { return *object_; }
    void value() const&& = delete("the reference borrows the storage");
    void end() noexcept { object_->~T(); }

private:
    alignas(T) unsigned char storage_[sizeof(T)]{};
    T* object_ = nullptr;
};

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

using KeySlot = Slot<Secret<SipKeyBytes>>;

void build_key(KeySlot& slot, std::size_t round) noexcept {
    slot.build([round]() noexcept {
        return ::fixy::mint_secret_from_call([round]() noexcept { return bytes_of_round<SipKeyBytes::size()>(round); });
    });
}

[[nodiscard]] ::fixy::View<std::byte const> prefix(Message const& message CRUCIBLE_LIFETIMEBOUND,
                                                   std::size_t count) noexcept {
    ::fixy::View<std::byte const> const whole = message.view();
    return whole.window(0, count).expect("the count is at most the bytes of the message");
}
void prefix(Message const&&, std::size_t) = delete("the View borrows the message");

// Each form has four parts: prepare() builds the inputs of a round, call() is
// the wrapper, released() gives the word that the form releases, and finish()
// ends the objects of the round.

template <std::size_t Count>
struct SignForm {
    static constexpr ::fixy::TextView name{"siphash::sign"};
    using Signed = decltype(::fixy::siphash::sign(std::declval<Secret<SipKeyBytes>>(),
                                                  std::declval<::fixy::View<std::byte const>>()));
    KeySlot key;
    Slot<Signed> result;
    Message message = bytes_of_round<kMessageBytes>(1000);

    void prepare(std::size_t round) noexcept { build_key(key, round); }
    static void call(SignForm& self) noexcept {
        ::fixy::View<std::byte const> const text = prefix(self.message, Count);
        self.result.build(
            [&self, text]() noexcept { return ::fixy::siphash::sign(std::move(self.key.value()), text); });
    }
    [[nodiscard]] ::fixy::Option<std::uint64_t> released() const noexcept {
        auto const& [kept, tag] = result.value();
        return ::fixy::some(word_of(tag));
    }
    void finish() noexcept {
        result.end();
        key.end();
    }
};

// The tag is the right one, which changes with the key, or one fixed wrong
// tag.  The right tag is an input from outside, so it can stay.  With a wrong
// tag nothing can stay: the tag that the form computed would let a reader
// forge the message.
template <bool IsRight>
struct VerifyForm {
    static constexpr ::fixy::TextView name{IsRight ? "siphash::verify, right tag" : "siphash::verify, wrong tag"};
    using Verified =
        decltype(::fixy::siphash::verify(std::declval<Secret<SipKeyBytes>>(),
                                         std::declval<::fixy::View<std::byte const>>(), std::declval<SipTag const&>()));
    KeySlot key;
    Slot<Verified> result;
    Message message = bytes_of_round<kMessageBytes>(1000);
    SipTag tag{};

    void prepare(std::size_t round) noexcept {
        build_key(key, round);
        if constexpr (IsRight) tag = fc::sip_hash(bytes_of_round<SipKeyBytes::size()>(round), message.view());
    }
    static void call(VerifyForm& self) noexcept {
        ::fixy::View<std::byte const> const text = prefix(self.message, kMessageBytes);
        self.result.build(
            [&self, text]() noexcept { return ::fixy::siphash::verify(std::move(self.key.value()), text, self.tag); });
    }
    [[nodiscard]] ::fixy::Option<std::uint64_t> released() const noexcept {
        auto const& [kept, matches] = result.value();
        CRUCIBLE_FATAL_INVARIANT(matches == IsRight);
        if constexpr (IsRight) return ::fixy::some(word_of(tag));
        return ::fixy::none;
    }
    void finish() noexcept {
        result.end();
        key.end();
    }
};

struct SignHandshakeForm {
    static constexpr ::fixy::TextView name{"federation::sign_handshake"};
    using Signed = decltype(fed::sign_handshake<ResidueTestOrg>(std::declval<Secret<SipKeyBytes>>(),
                                                                fed::PeerKeyFingerprint{}, fed::Nonce{}));
    KeySlot key;
    Slot<Signed> result;

    void prepare(std::size_t round) noexcept { build_key(key, round); }
    static void call(SignHandshakeForm& self) noexcept {
        self.result.build([&self]() noexcept {
            return fed::sign_handshake<ResidueTestOrg>(std::move(self.key.value()), fed::PeerKeyFingerprint{42},
                                                       fed::Nonce{7});
        });
    }
    [[nodiscard]] ::fixy::Option<std::uint64_t> released() const noexcept {
        auto const& [kept, handshake] = result.value();
        return ::fixy::some(handshake.mac.raw());
    }
    void finish() noexcept {
        result.end();
        key.end();
    }
};

using Admission = fp::FederationAdmission<ResidueTestOrg>;
using ResidueTestPolicy = fed::policy::admit_orgs<ResidueTestOrg>;

struct MintAdmissionForm {
    static constexpr ::fixy::TextView name{"mint_federation_admission"};
    IoCtx ctx{eff::testing::bg()};
    KeySlot key;
    Slot<Admission> result;

    void prepare(std::size_t round) noexcept { build_key(key, round); }
    static void call(MintAdmissionForm& self) noexcept {
        self.result.build([&self]() noexcept {
            return Admission::mint_federation_admission<ResidueTestPolicy>(self.ctx, std::move(self.key.value()));
        });
    }
    [[nodiscard]] ::fixy::Option<std::uint64_t> released() const noexcept { return ::fixy::none; }
    void finish() noexcept {
        result.end();
        key.end();
    }
};

// The admittance of one handshake with a fixed wrong tag.
struct AdmittanceForm {
    static constexpr ::fixy::TextView name{"mint_federation_admittance"};
    IoCtx ctx{eff::testing::bg()};
    KeySlot key;
    Slot<Admission> admission;
    fed::FederationHandshake handshake{.org_id = fed::federation_org_id<ResidueTestOrg>,
                                       .peer_key_fingerprint = fed::PeerKeyFingerprint{42},
                                       .nonce = fed::Nonce{7},
                                       .mac = fed::HandshakeMac{1}};
    bool is_refused = false;

    void prepare(std::size_t round) noexcept {
        build_key(key, round);
        admission.build([this]() noexcept {
            return Admission::mint_federation_admission<ResidueTestPolicy>(ctx, std::move(key.value()));
        });
        is_refused = false;
    }
    static void call(AdmittanceForm& self) noexcept {
        auto [cipher, admitted] = self.admission.value().mint_federation_admittance(
            fp::mint_permission_root<fed::LocalCipherTag>(self.ctx), self.handshake);
        self.is_refused = std::move(admitted).match(
            [](auto token) noexcept {
                ::foundation::linear::drop(std::move(token));
                return false;
            },
            [](fed::AdmittanceError error) noexcept { return error == fed::AdmittanceError::BadMac; });
        ::foundation::linear::drop(std::move(cipher));
    }
    [[nodiscard]] ::fixy::Option<std::uint64_t> released() const noexcept {
        CRUCIBLE_FATAL_INVARIANT(is_refused);
        return ::fixy::none;
    }
    void finish() noexcept {
        admission.end();
        key.end();
    }
};

// The admission of a private key of Count bytes.
template <std::size_t Count>
struct AdmitPrivateKeyForm {
    static constexpr ::fixy::TextView name{"admit_private_key_pem"};
    using Admitted = decltype(::crucible::cntp::admit_private_key_pem<MtlsKeyAlgorithm::Ed25519>(
        std::declval<::fixy::View<std::byte const>>()));
    ::fixy::FixedArray<std::byte, Count> pem{};
    Slot<Admitted> result;

    void prepare(std::size_t round) noexcept { pem = bytes_of_round<Count>(round); }
    static void call(AdmitPrivateKeyForm& self) noexcept {
        self.result.build([&self]() noexcept {
            return ::crucible::cntp::admit_private_key_pem<MtlsKeyAlgorithm::Ed25519>(self.pem.view());
        });
    }
    [[nodiscard]] ::fixy::Option<std::uint64_t> released() const noexcept { return ::fixy::none; }
    void finish() noexcept { result.end(); }
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[forms-leave-a-key]: the two controls leave a key in a frame and in registers, which only assembly can hold there")

// The control of the dead stack: a frame that holds a copy of the key and
// ends with no clear.
struct LeaveOnStackForm {
    static constexpr ::fixy::TextView name{"the control of the stack"};
    SipKeyBytes key{};

    void prepare(std::size_t round) noexcept { key = bytes_of_round<SipKeyBytes::size()>(round); }
    [[gnu::noinline]] static void call(LeaveOnStackForm& self) noexcept {
        SipKeyBytes held = self.key;
        asm volatile("" : "+m"(held));
    }
    [[nodiscard]] ::fixy::Option<std::uint64_t> released() const noexcept { return ::fixy::none; }
    void finish() noexcept {}
};

// The control of the registers: the key stays in one register of each kind.
struct LeaveInRegistersForm {
    static constexpr ::fixy::TextView name{"the control of the registers"};
    SipKeyBytes key{};

    void prepare(std::size_t round) noexcept { key = bytes_of_round<SipKeyBytes::size()>(round); }
    [[gnu::noinline]] static void call(LeaveInRegistersForm& self) noexcept {
        asm volatile("mov %0, %%r10\n"
                     "movdqu %0, %%xmm7\n"
#if defined(__AVX512F__) && defined(__AVX512BW__)
                     "vmovdqu64 %0, %%xmm20\n"
                     "kmovq %0, %%k3\n"
#endif
                     :
                     : "m"(self.key)
                     : "r10", "xmm7"
#if defined(__AVX512F__) && defined(__AVX512BW__)
                       ,
                       "xmm20", "k3"
#endif
        );
    }
    [[nodiscard]] ::fixy::Option<std::uint64_t> released() const noexcept { return ::fixy::none; }
    void finish() noexcept {}
};

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The words of each place that differ between two keys.
struct Residue {
    std::size_t stack_words = 0;
    std::size_t general_words = 0;
    std::size_t vector_words = 0;
    std::size_t mask_words = 0;
};

// The words of one place in the first round, and the marks of the words that
// changed after it.
template <std::size_t N>
struct Watch {
    ::fixy::FixedArray<std::uint64_t, N> first{};
    ::fixy::FixedArray<bool, N> has_changed{};

    // Reads the words of a round.  A word equal to the released word counts
    // as the fill, because the form releases it.
    void read(::fixy::FixedArray<std::uint64_t, N> const& words, ::fixy::Option<std::uint64_t> released,
              std::uint64_t fill, bool is_first_round) noexcept {
        for (::fixy::Index<N> const at : words.indices()) {
            std::uint64_t const word = released == ::fixy::some(words.at(at)) ? fill : words.at(at);
            if (is_first_round) {
                first.set(at, word);
                has_changed.set(at, false);
            } else if (word != first.at(at)) {
                has_changed.set(at, true);
            }
        }
    }
    [[nodiscard]] std::size_t count_changed() const noexcept {
        std::size_t count = 0;
        for (bool const is_changed : has_changed)
            count += is_changed ? 1U : 0U;
        return count;
    }
};

// The stack, the frame and the watches are static, and one form lives through
// each round of its loop.  So each address that a form can spill is the same
// in each round.
[[gnu::noinline]] ct_call::IsolatedStack& stack_of_forms() noexcept {
    static ct_call::IsolatedStack stack{};
    return stack;
}
[[nodiscard]] ct_call::CallFrame& frame_of_forms() noexcept {
    static ct_call::CallFrame frame{};
    return frame;
}

template <class Form>
[[nodiscard]] Residue measure_residue() noexcept {
    Form form{};
    static Watch<ct_call::kStackWords> stack_watch{};
    static Watch<ct_call::kGeneralWords> general_watch{};
    static Watch<ct_call::kVectorWords> vector_watch{};
    static Watch<ct_call::kMaskWords> mask_watch{};
    ct_call::IsolatedStack& stack = stack_of_forms();
    ct_call::CallFrame& frame = frame_of_forms();
    for (std::size_t round = 0; round < kRounds; ++round) {
        form.prepare(round);
        stack.words.fill(kStackFill);
        frame = ct_call::frame_of<&Form::call>(form);
        ct_call::call_isolated(frame, stack);
        // The lowest word keeps the fill, so the form stayed inside its stack.
        CRUCIBLE_FATAL_INVARIANT(stack.words.at(::fixy::index<0>()) == kStackFill);
        ::fixy::Option<std::uint64_t> const released = form.released();
        stack_watch.read(stack.words, released, kStackFill, round == 0);
        general_watch.read(frame.general, released, 0, round == 0);
        vector_watch.read(frame.vectors, released, 0, round == 0);
        mask_watch.read(frame.masks, released, 0, round == 0);
        form.finish();
    }
    Residue const residue{.stack_words = stack_watch.count_changed(),
                          .general_words = general_watch.count_changed(),
                          .vector_words = vector_watch.count_changed(),
                          .mask_words = mask_watch.count_changed()};
    ::fixy::report(::fixy::Sink::Out,
                   "{}: {} words of the stack, {} general registers, {} vector words and {} mask registers change "
                   "with the key\n",
                   Form::name, residue.stack_words, residue.general_words, residue.vector_words, residue.mask_words);
    return residue;
}

template <class Form>
void check_form(Tally& tally) noexcept {
    using enum ::fixy::check::CheckOutcome;
    Residue const residue = measure_residue<Form>();
    tally.count(residue.stack_words == 0 ? held : failed, "no word of the dead stack depends on the key");
    tally.count(residue.general_words + residue.vector_words + residue.mask_words == 0 ? held : failed,
                "no call-used register depends on the key");
}

void check_controls(Tally& tally) noexcept {
    using enum ::fixy::check::CheckOutcome;
    tally.count(measure_residue<LeaveOnStackForm>().stack_words >= 2 ? held : failed,
                "the test sees a key in a dead frame");
    Residue const left = measure_residue<LeaveInRegistersForm>();
    tally.count(left.general_words == 1 ? held : failed, "the test sees a key in a general register");
#if defined(__AVX512F__) && defined(__AVX512BW__)
    tally.count(left.vector_words == 4 ? held : failed, "the test sees a key in a low and in a high vector register");
    tally.count(left.mask_words == 1 ? held : failed, "the test sees a key in a mask register");
#else
    tally.count(left.vector_words == 2 ? held : failed, "the test sees a key in a vector register");
#endif
}

}  // namespace

int main() {
    ::fixy::check::run_counted_checks(kTest, "ct_residue", [](Tally& tally) noexcept {
        check_controls(tally);
        check_form<SignForm<0>>(tally);
        check_form<SignForm<13>>(tally);
        check_form<SignForm<kMessageBytes>>(tally);
        check_form<VerifyForm<true>>(tally);
        check_form<VerifyForm<false>>(tally);
        check_form<SignHandshakeForm>(tally);
        check_form<MintAdmissionForm>(tally);
        check_form<AdmittanceForm>(tally);
        check_form<AdmitPrivateKeyForm<48>>(tally);
        check_form<AdmitPrivateKeyForm<2000>>(tally);
    });
    ::fixy::check::pass(kTest, "test_ct_residue_fixy: all PASSED\n");
    return 0;
}

#include "xd3d8_back/back_messages.h"

#include <cstring>

namespace xd3d8::detail {
namespace {

void post_warn(void* ctx, const char* function, uint32_t value, const char* message) {
    static_cast<BackMessages*>(ctx)->warn_once(function, value, message);
}

void post_info(void* ctx, const char* message) {
    static_cast<BackMessages*>(ctx)->info(message);
}

void copy_text(char (&out)[BackMessages::kTextBytes], const char* text) {
    if (!text) text = "";
    size_t n = std::strlen(text);
    if (n > BackMessages::kTextBytes - 1) n = BackMessages::kTextBytes - 1;
    std::memcpy(out, text, n);
    out[n] = '\0';
}

}  // namespace

BackMessages::BackMessages(size_t once_slots, size_t ring_slots)
    : ring_(ring_slots ? ring_slots : 1), once_(once_slots ? once_slots : 1) {
    overflow_.reserve(16);
}

BackMessages::~BackMessages() {
    // Whatever the front never took: free the retired states, which nothing else owns.
    drain([](const Message&) {});
    for (VertexShaderState* state : overflow_) delete state;
}

BackLog BackMessages::log() {
    return BackLog{&post_warn, &post_info, this};
}

BackMessages::Message* BackMessages::claim() {
    const uint64_t head = head_.load(std::memory_order_relaxed);
    const uint64_t tail = tail_.load(std::memory_order_acquire);   // the front's frees, before the slot is reused
    if (head - tail >= ring_.size()) return nullptr;
    return &ring_[head % ring_.size()];
}

void BackMessages::publish() {
    head_.store(head_.load(std::memory_order_relaxed) + 1, std::memory_order_release);
}

void BackMessages::flush_overflow() {
    size_t moved = 0;
    for (; moved < overflow_.size(); ++moved) {
        Message* m = claim();
        if (!m) break;
        *m = Message{};
        m->kind = Message::Kind::Retire;
        m->retired = overflow_[moved];
        publish();
    }
    overflow_.erase(overflow_.begin(), overflow_.begin() + std::ptrdiff_t(moved));
}

void BackMessages::warn_once(const char* function, uint32_t value, const char* message) {
    flush_overflow();
    // The once-set: a linear probe from the pair's hash; a full set cannot remember the pair, so the message is dropped.
    const size_t n = once_.size();
    size_t slot = (reinterpret_cast<uintptr_t>(function) * 31u + value * 2654435761u) % n;
    for (size_t probe = 0; probe < n; ++probe, slot = (slot + 1) % n) {
        OnceSlot& s = once_[slot];
        if (s.function == function && s.value == value) return;   // said before
        if (s.function == nullptr) break;
    }
    if (once_used_ == n || once_[slot].function != nullptr) {
        drops_.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    Message* m = claim();
    if (!m) {
        drops_.fetch_add(1, std::memory_order_relaxed);   // not remembered: a later occurrence may get through
        return;
    }
    once_[slot] = OnceSlot{function, value};
    ++once_used_;
    *m = Message{};
    m->kind = Message::Kind::Warn;
    m->function = function;
    m->value = value;
    copy_text(m->text, message);
    publish();
}

void BackMessages::info(const char* message) {
    flush_overflow();
    Message* m = claim();
    if (!m) {
        drops_.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    *m = Message{};
    m->kind = Message::Kind::Info;
    copy_text(m->text, message);
    publish();
}

void BackMessages::post_retire(std::unique_ptr<VertexShaderState> state) {
    if (!state) return;
    flush_overflow();
    Message* m = overflow_.empty() ? claim() : nullptr;   // keep the order: earlier waiting states go first
    if (!m) {
        overflow_.push_back(state.release());
        return;
    }
    *m = Message{};
    m->kind = Message::Kind::Retire;
    m->retired = state.release();
    publish();
}

}  // namespace xd3d8::detail

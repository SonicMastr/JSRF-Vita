// The libgxm recording shim: call recording, failure injection, notifications and the display queue (plan Task 25).
#include <algorithm>
#include <chrono>

#include "gxm_shim_internal.h"

namespace shim {
namespace {
thread_local int display_callback_depth = 0;

constexpr size_t kMaxBlobElements = 4096;
constexpr size_t kMaxTextBytes = 256;

uint32_t thread_tag(State& s) {
    const auto id = std::this_thread::get_id();
    auto it = s.thread_tags.find(id);
    if (it == s.thread_tags.end()) it = s.thread_tags.emplace(id, uint32_t(s.thread_tags.size() + 1)).first;
    return it->second;
}

}  // namespace

size_t complete_queue(std::deque<PendingNotification>& queue, uint32_t serial) {
    size_t last = queue.size();
    for (size_t i = 0; i < queue.size(); ++i) {
        if (queue[i].value == serial) {
            last = i;
            break;
        }
    }
    if (last == queue.size()) return 0;
    for (size_t i = 0; i <= last; ++i) *queue[i].address = queue[i].value;
    queue.erase(queue.begin(), queue.begin() + std::ptrdiff_t(last + 1));
    return last + 1;
}
std::recursive_mutex& mutex() {
    static std::recursive_mutex instance;
    return instance;
}

State& state() {
    static State instance;
    return instance;
}

void reset_state() { state() = State(); }

bool in_display_callback() { return display_callback_depth > 0; }

void violation(const std::string& text) { state().violations.push_back(text); }

void* new_handle(size_t bytes) {
    State& s = state();
    std::unique_ptr<uint8_t[]> storage(new uint8_t[bytes]());
    void* handle = storage.get();
    s.object_storage.emplace(handle, std::move(storage));
    return handle;
}

void free_handle(const void* handle) { state().object_storage.erase(handle); }

uint32_t intern_pointer(const void* pointer) {
    if (!pointer) return 0;
    State& s = state();
    if (s.interned.empty()) s.interned.push_back(nullptr);
    auto it = s.interned_ids.find(pointer);
    if (it != s.interned_ids.end()) return it->second;
    const uint32_t id = uint32_t(s.interned.size());
    s.interned.push_back(pointer);
    s.interned_ids.emplace(pointer, id);
    return id;
}

const void* interned_pointer(uint32_t id) {
    State& s = state();
    return id < s.interned.size() ? s.interned[id] : nullptr;
}

void CallRecorder::blob(size_t arg_index, const void* data, size_t element_size, size_t count) {
    if (!data || count == 0) return;
    count = std::min(count, kMaxBlobElements);
    GxmBlob blob;
    blob.arg = arg_index;
    blob.bytes.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + element_size * count);
    call_.blobs.push_back(std::move(blob));
}

void CallRecorder::text(size_t arg_index, const char* string) {
    if (!string) return;
    GxmBlob blob;
    blob.arg = arg_index;
    size_t length = 0;
    while (length < kMaxTextBytes && string[length]) ++length;
    blob.bytes.assign(string, string + length);
    blob.bytes.push_back(0);
    call_.blobs.push_back(std::move(blob));
}

bool CallRecorder::commit(int64_t* forced) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    call_.thread = thread_tag(s);
    call_.in_display_callback = in_display_callback();
    if (context_) {
        // "A context cannot be used by several threads" (libgxm overview), and no context call may come from the
        // display queue callback (Sony's gxm/init.h, sceGxmNotificationWait's note).
        auto it = s.contexts.find(context_);
        if (it != s.contexts.end()) {
            if (it->second.user_thread == 0) {
                it->second.user_thread = call_.thread;
            } else if (it->second.user_thread != call_.thread) {
                violation(call_.name + ": context used by thread " + std::to_string(call_.thread) +
                          " after thread " + std::to_string(it->second.user_thread));
            }
        }
        if (call_.in_display_callback) violation(call_.name + ": libgxm context call from the display queue callback");
    }
    bool injected = false;
    for (auto& failure : s.failures) {
        if (failure.name != call_.name) continue;
        if (failure.skip > 0) {
            --failure.skip;
            break;
        }
        if (failure.times == 0) continue;
        if (failure.times != UINT32_MAX) --failure.times;
        *forced = failure.result;
        injected = true;
        break;
    }
    call_.failed_by_injection = injected;
    s.calls.push_back(std::move(call_));
    return injected;
}

}  // namespace shim

using namespace shim;

const std::vector<GxmCall>& shim_calls() { return state().calls; }

std::vector<GxmCall> shim_calls_snapshot() {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return state().calls;
}

void shim_reset() {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    reset_state();
}

const GxmBlob* shim_blob(const GxmCall& call, size_t arg) {
    for (const GxmBlob& blob : call.blobs)
        if (blob.arg == arg) return &blob;
    return nullptr;
}

uint32_t shim_float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    return bits;
}

float shim_arg_float(const GxmCall& call, size_t arg) {
    const uint32_t bits = uint32_t(call.args.at(arg));
    float value;
    std::memcpy(&value, &bits, 4);
    return value;
}

size_t shim_find(const char* name, size_t from) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    const auto& calls = state().calls;
    for (size_t i = from; i < calls.size(); ++i)
        if (calls[i].name == name) return i;
    return SIZE_MAX;
}

size_t shim_count(const char* name) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    size_t count = 0;
    for (const GxmCall& call : state().calls) count += call.name == name;
    return count;
}

void shim_fail(const char* name, int64_t result, uint32_t skip, uint32_t times) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State::Failure failure;
    failure.name = name;
    failure.result = result;
    failure.skip = skip;
    failure.times = times;
    state().failures.push_back(failure);
}

std::vector<std::string> shim_violations() {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return state().violations;
}

size_t shim_complete_vertex(uint32_t serial) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return complete_queue(state().vertex_pending, serial);
}

size_t shim_complete_fragment(uint32_t serial) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return complete_queue(state().fragment_pending, serial);
}

size_t shim_complete_all() {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    size_t count = 0;
    for (auto* queue : {&s.vertex_pending, &s.fragment_pending}) {
        for (const PendingNotification& pending : *queue) *pending.address = pending.value;
        count += queue->size();
        queue->clear();
    }
    return count;
}

size_t shim_pending_vertex() {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return state().vertex_pending.size();
}

size_t shim_pending_fragment() {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return state().fragment_pending.size();
}

unsigned shim_waiting() {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return state().waiting;
}

unsigned shim_wait_calls() {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return state().wait_calls;
}

void shim_set_auto_complete_on_wait(bool enable) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    state().auto_complete = enable;
}

void shim_set_wait_timeout_ms(uint32_t milliseconds) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    state().wait_timeout_ms = milliseconds;
}

size_t shim_display_pending() {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return state().display_queue.size();
}

size_t shim_pump_display_queue(size_t max_entries) {
    size_t ran = 0;
    while (ran < max_entries) {
        DisplayEntry entry;
        SceGxmDisplayQueueCallback* callback = nullptr;
        {
            std::lock_guard<std::recursive_mutex> lock(mutex());
            State& s = state();
            if (s.display_queue.empty()) break;
            entry = std::move(s.display_queue.front());
            s.display_queue.pop_front();
            callback = s.init_params.displayQueueCallback;
        }
        // libgxm runs the callback on its own thread; here it runs on the pumping thread, flagged so that a libgxm
        // context or wait call inside it is caught. The lock is not held: the callback calls the shim.
        ++display_callback_depth;
        if (callback) callback(entry.data.data());
        --display_callback_depth;
        ++ran;
    }
    return ran;
}

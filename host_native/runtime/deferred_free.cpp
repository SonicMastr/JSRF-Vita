#include "deferred_free.h"

#include <xmem/thread_tag.h>

#include <vector>

#include "crt/malloc.h"

namespace native {
namespace {

bool g_deferring = false;
std::vector<xmem::GuestAddr> g_kept;

bool keep_while_deferring(xmem::GuestAddr pointer) {
    if (!g_deferring || xmem::thread_tag() == xmem::kDrawThreadTag) return false;
    g_kept.push_back(pointer);
    return true;
}

}  // namespace

void install_deferred_free() {
    g_kept.reserve(1024);   // a title tick frees far fewer; growth past it is a host allocation, not a failure
    game::crt::set_free_filter(&keep_while_deferring);
}

void uninstall_deferred_free() {
    game::crt::set_free_filter(nullptr);
    g_deferring = false;
    g_kept.clear();
}

void begin_deferring_frees() {
    g_deferring = true;
}

size_t flush_deferred_frees() {
    g_deferring = false;   // so the frees below reach the heap
    const size_t count = g_kept.size();
    for (const xmem::GuestAddr pointer : g_kept) game::crt::free(pointer);
    g_kept.clear();
    return count;
}

size_t deferred_free_count() {
    return g_kept.size();
}

}  // namespace native

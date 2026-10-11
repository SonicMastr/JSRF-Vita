#pragma once

namespace xplat {
#if defined(JSRF_ENABLE_RAZOR)
// Initialize on the renderer owner before spawning profiled workers; shut
// down after those workers have stopped. Return the platform load result.
int profile_initialize();
void profile_shutdown();
bool profile_push(const char* label);
void profile_pop();
void profile_frame();
// Push/pop are per-thread; a failed push must not pop someone else's marker.
class ProfileScope {
public:
    explicit ProfileScope(const char* label) : active_(profile_push(label)) {}
    ~ProfileScope() { if (active_) profile_pop(); }
    ProfileScope(const ProfileScope&) = delete;
    ProfileScope& operator=(const ProfileScope&) = delete;
private:
    bool active_;
};
#else
class ProfileScope {
public:
    explicit ProfileScope(const char*) {}
};
inline void profile_frame() {}
#endif
} // namespace xplat

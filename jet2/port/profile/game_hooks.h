// The per-class timers as the game's sources and the device layer see them (actor_times.h; game_patches.py puts the
// macros in the game's copy). Included in game units, so plain C declarations only. Off (no JET2_ACTOR_TIMES=1),
// each use is one test of jet2_actor_times.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

extern int jet2_actor_times;                    // set at the first present
void jet2_actor_enter(const void * actor);      // timed under the actor's class (its vtable)
void jet2_section_enter(const char * name);     // timed under the name, which must stay
void jet2_scope_leave(void);
void jet2_phase_enter(int phase, const char * name);
void jet2_phase_leave(void);
void jet2_actor_draw_begin(void);               // around the device layer's draw calls
void jet2_actor_draw_end(void);
void jet2_actor_times_presented(void);          // each present: the report, once a second

#ifdef __cplusplus
}
#endif

#define JET2_UPDATE 1   // jet2::profile::Phase
#define JET2_DRAW 2

// call, a virtual call on actor, timed under actor's class. The class is read before the call: it may delete actor.
#define JET2_ACTOR(actor, call) \
    do { if (jet2_actor_times) { jet2_actor_enter(actor); call; jet2_scope_leave(); } else { call; } } while (0)
#define JET2_SECTION(name, call) \
    do { if (jet2_actor_times) { jet2_section_enter(name); call; jet2_scope_leave(); } else { call; } } while (0)
#define JET2_BEGIN(name) do { if (jet2_actor_times) jet2_section_enter(name); } while (0)
#define JET2_END() do { if (jet2_actor_times) jet2_scope_leave(); } while (0)
#define JET2_PHASE_BEGIN(phase, name) do { if (jet2_actor_times) jet2_phase_enter(phase, name); } while (0)
#define JET2_PHASE_END() do { if (jet2_actor_times) jet2_phase_leave(); } while (0)

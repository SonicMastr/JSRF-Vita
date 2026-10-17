#pragma once

// Suppression is opt-in on every platform until the reconciled public path
// passes actual JSRF pixel/error qualification (M16).
#ifndef JSRF_GLES2_STATE_CACHE
#define JSRF_GLES2_STATE_CACHE 0
#endif
#if JSRF_GLES2_STATE_CACHE != 0 && JSRF_GLES2_STATE_CACHE != 1
#error JSRF_GLES2_STATE_CACHE must be 0 or 1
#endif

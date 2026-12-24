// What the stage's list job (stage_list.h, in a unit of the game) asks of the port (stage_list_glue.cpp): the thread
// it runs on, the clock, the switches and the log. Game units include no header of the port's C++, so this is C.
#pragma once

// What the job did, summed since the last line (every second with JET2_M35_COUNT=1 or JET2_M35_CHECK=1). The list is
// compared with the game's (differ_list) only where the game's walk runs: with JET2_M35_CHECK=1 or JET2_M35_LIST=0.
struct Jet2ListNumbers {
    unsigned lists;          // lists of the game that a job had made
    unsigned not_started;    // ... and that no job was started for
    unsigned other_stage;    // ... whose job was for other inputs than these:
    unsigned other_matrix;
    unsigned other_regions;
    unsigned other_volume;
    unsigned too_many;       // ... whose job ran out of room
    unsigned not_asked;      // jobs that no list asked for
    unsigned objects;        // sorted objects in the jobs' lists
    unsigned hidden_objects; // ... none of whose meshes can be seen
    unsigned meshes;         // meshes asked about
    unsigned hidden_meshes;
    unsigned job_us;         // the jobs' time
    unsigned job_us_most;
    unsigned wait_us;        // the game thread's wait for a job
    unsigned wait_us_most;
    unsigned differ_list;    // answers that differed from the game's own (check and count)
    unsigned differ_matrix;
    unsigned differ_mesh;
    unsigned differ_hidden;  // checking: an object said to draw nothing drew a part
    unsigned skipped;        // objects DrawSorted left out
    unsigned static_objects; // the static and transparent objects the jobs walked (those with a model)
    unsigned static_hidden;  // ... none of whose meshes can be seen
    unsigned static_meshes;
    unsigned static_hidden_meshes;
    unsigned static_skipped; // ... left out of DrawStatic and DrawTransparent
    unsigned static_other;   // static draws of other inputs than the job's
    unsigned static_late;    // ... that went on without it, as it had not made their next object in time
};

extern "C" {
// Runs run(argument) on the list's thread (core 2) with the calling thread's float control, or in place when there is
// no such thread (no fourth core). Only after jet2_list_wait() of the job before.
void jet2_list_post(void (*run)(void *), void * argument);
void jet2_list_wait(void);              // until the posted job is done
// A count the job hands to the game thread while it runs: what was written before the publish is seen after the read.
// (Here because the game's units call a library for atomics on their packed structures.)
void jet2_list_publish(unsigned * cell, unsigned value);
unsigned jet2_list_published(const unsigned * cell);
unsigned long long jet2_list_now_us(void);
int jet2_list_takes(void);              // JET2_M35_LIST (on unless 0): ListSorted takes the job's list
int jet2_list_draws(void);              // JET2_M35_DRAW (on unless 0): DrawSorted takes the job's matrices
int jet2_list_answers(void);            // JET2_M35_ANSWERS (on unless 0): the mesh functions take the job's tests
int jet2_list_skips(void);              // JET2_M35_SKIP (on unless 0): DrawSorted leaves out what draws nothing
int jet2_list_statics_on(void);         // JET2_M35_STATIC (on unless 0): DrawStatic and DrawTransparent too
int jet2_list_counting(void);           // JET2_M35_COUNT=1
int jet2_list_checking(void);           // JET2_M35_CHECK=1
void jet2_list_report(const Jet2ListNumbers * numbers);   // the log's line
}

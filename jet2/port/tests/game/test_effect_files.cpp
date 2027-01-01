// The game's loading and freeing of effect files, run on the PC with files that are always there. File 6 holds what
// every skater makes (the sparks of a grind, the dust of a jump); files 0 to 5 belong to the stages, 7 and up to
// enemies. The robot of the lessons is the one enemy whose file is a stage's (0), and a lesson lists it before its
// effects.
#include "effect_hold.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

typedef int BOOL;
typedef unsigned int UINT;
typedef uint32_t DWORD;
#define __ptr32   // the shadow tree's mark on a pointer kept in a 32-bit word
#define TRUE 1
#define FALSE 0
enum { MEM_RELEASE = 0x8000, eSFXFILE_SE_STG01_2 = 0x34, eACTID_EFFECTMANAGER = 0xE8 };

// What is loaded, and every read and every sound in the order of the calls.
struct EffectFileState { void* file; BOOL loaded; };
static EffectFileState g_effectFileStates[25];
static std::vector<std::string> reads;
static int stage_sounds;   // the effects' own sounds: loaded as often as released, or some are lost

static char paths[25][2] = {};
static const char* g_effectPaths[25];
static char path_text[40];
char* EffectFilePath(int id, int kind) {
    std::snprintf(path_text, sizeof path_text, "effect %d %s", id, kind == 0 ? "dat" : "bin");
    return path_text;
}
char* makeSoundEffectFilepath(int id) { std::snprintf(path_text, sizeof path_text, "sound %x", id); return path_text; }
void LoadEffects(int, void**) {}
void RetainEffectBin(int id, void**) { g_effectFileStates[id].loaded = TRUE; }
void ReleaseEffects(int id) { if (id >= 0) g_effectFileStates[id].loaded = FALSE; }
void AddWavInfo(int id, void*) { stage_sounds += id == eSFXFILE_SE_STG01_2; }
void ReleaseWavInfo(int id) { stage_sounds -= id == eSFXFILE_SE_STG01_2; }
void virtualFree(void*) {}
void VirtualFree(void*, int, int) {}
void FreeLoadedRecords(void*, UINT) {}

struct CEffectManager { int waitingForFile = 0; };
static CEffectManager effect_manager;
struct ActMan { void* GetAction(int) { return &effect_manager; } };
static ActMan act_man;
static ActMan* g_lpActMan = &act_man;
struct TextureSlots { void ReleaseTexture(DWORD) {} };
static TextureSlots g_textureSlots;
static int g_effectReadState_MAYBE;

// Enemy 0 has a file of its own (7), enemy 23, the robot of the lessons, the stages' file 0.
static int g_enemyEffectFiles[24] = {7};
static int g_EnemySoundFileMap[24];
struct Model {};
struct PeopleRecord {
    Model** models; UINT modelCount; UINT** modelData; UINT modelDataCount; DWORD* textureKeys; UINT textureCount;
    void** animations; UINT animationCount; void** extras_MAYBE; UINT extraCount_MAYBE; void* file; BOOL present;
};

struct FileManager {
    UINT effectState = 0, effectSubState_MAYBE = 0;
    DWORD effectId = 0, effectQueued[25] = {};
    void* effectFileBuf = nullptr;
    PeopleRecord enemyRecords[24] = {};
    BOOL BeginReadFromPath(char* path, void** buf) { reads.push_back(path); return TRUE; }
    BOOL CacheHeldFile() { return TRUE; }
    BOOL initEffect(UINT id);
    BOOL readEffect();
    void freeEffect(UINT id);
    void freeEnemy(UINT id);
};

#include "effect_files.inc"

static int failures;
static void check(bool holds, const char* what) {
    if (holds) return;
    ++failures;
    std::printf("effect files: not so: %s\n", what);
}

static const UINT ROBOT = 23, STAGE = 0, SKATERS = 6;
static bool loaded(UINT id) { return g_effectFileStates[id].loaded != FALSE; }

// The loader's steps for a mission's effects; a read that never ends is a failure.
static void load_effects(FileManager& files, UINT id) {
    files.initEffect(id);
    for (int step = 0; step < 40; ++step)
        if (files.readEffect()) return;
    check(false, "the effects are read to their end");
}
static void load_enemy(UINT id) {   // what readEnemy does with its effect file
    LoadEffects(g_enemyEffectFiles[id], nullptr);
    RetainEffectBin(g_enemyEffectFiles[id], nullptr);
}

int main() {
    for (const char*& path : g_effectPaths) path = "xx";
    {
        FileManager files;
        load_enemy(ROBOT);
        load_effects(files, STAGE);
        check(loaded(SKATERS), "a lesson that lists its robot first has the skaters' effects too");
        check(stage_sounds == 1, "and the effects' sounds, once");
        const std::vector<std::string> once = {"effect 6 dat", "effect 6 bin", "sound 34"};
        check(reads == once, "and the stage's file is not read twice");
        files.freeEnemy(ROBOT);
        check(loaded(STAGE) && loaded(SKATERS), "the robot leaves, and the next mission keeps its effects");
        files.freeEffect(STAGE);
        check(!loaded(STAGE) && !loaded(SKATERS) && stage_sounds == 0, "which go when that mission's go");
    }
    {
        FileManager files;
        load_effects(files, STAGE);
        load_enemy(ROBOT);
        load_effects(files, STAGE);
        check(stage_sounds == 1, "effects that are all there are not loaded again");
        files.freeEffect(STAGE);
        files.freeEnemy(ROBOT);
        check(!loaded(STAGE) && !loaded(SKATERS) && stage_sounds == 0, "and either may go first");
        load_enemy(ROBOT);
        files.freeEnemy(ROBOT);
        check(!loaded(STAGE), "a robot without a mission's effects takes the file with it");
    }
    {
        FileManager files;
        load_effects(files, STAGE);
        load_enemy(0);
        files.freeEnemy(0);
        check(!loaded(7) && loaded(STAGE), "an enemy's own file goes with the enemy");
        files.freeEffect(STAGE);
    }
    if (failures == 0) std::printf("effect files: a lesson's robot neither hides nor takes the skaters' effects\n");
    return failures != 0;
}

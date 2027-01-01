// jet2/port/game: the packed colours of the materials, kept (material_patches.py, M81).
//
// Every part a mesh draws asks CMGameGL::GetMaterialPart (0x00150D90) for its material's colours as D3DCOLORs, and a
// material hardly ever changes: packing its floats again cost 0.3 ms a frame in 99th Street, most of it waits for the
// slot's lines and for the words to come out of the NEON registers. The words are kept here by the slot's number, as
// the game's own function made them, until the slot is written. All writes of a slot are in MUSASHI/MGameGL.cpp:
// SetMaterialPart, StoreMaterial, FreeMaterial, FreeMaterials and FreeMaterialSlots. The game's thread only.
#pragma once

#include <stdint.h>
#include <string.h>

namespace jet2_materials {

struct Words {
    uint32_t word[5];   // as GetMaterialPart's 0x20 writes them: diffuse, specular, ambient, emissive, the power's bits
    uint32_t known;
    uint32_t unused[2];   // a cache line each
};
static_assert(sizeof(Words) == 32, "a cache line");
constexpr uint32_t kSlots = 0x1000;   // as many as the game makes (JSRF/Musashi.cpp, settings.materialCount)
alignas(32) inline Words kept[kSlots];

inline void keep(uint32_t slot, const void * words) {
    if (slot >= kSlots) return;
    memcpy(kept[slot].word, words, sizeof kept[slot].word);
    kept[slot].known = 1;
}
inline void forget(uint32_t slot) {
    if (slot < kSlots) kept[slot].known = 0;
}
inline void forget_all() {
    for (Words & words : kept) words.known = 0;
}

// What GetMaterialPart answers for `what` (1 diffuse, 2 specular, 4 ambient, 8 emissive, 0x10 the power, 0x20 all
// five), if the slot's words are known. False: nothing is written.
template <class Word> __attribute__((always_inline)) inline bool read(uint32_t slot, uint32_t what, Word * out) {
    static_assert(sizeof(Word) == 4, "a D3DCOLOR");
    if (slot >= kSlots || kept[slot].known == 0) return false;
    const Words & words = kept[slot];
    switch (what) {
    case 1: *out = words.word[0]; return true;
    case 2: *out = words.word[1]; return true;
    case 4: *out = words.word[2]; return true;
    case 8: *out = words.word[3]; return true;
    case 0x10: *out = words.word[4]; return true;
    case 0x20: for (int i = 0; i < 5; i++) out[i] = words.word[i]; return true;
    }
    return false;
}

}  // namespace jet2_materials

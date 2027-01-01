// The vertex shader constants the game thread holds back until a draw. The game says about 1500 constants a
// frame, many of them what the registers already hold, and some it takes back before anything is drawn; recording,
// replaying and storing each was work for the device thread. So a call only writes here, and before every draw the rows
// that differ from what the device layer holds are recorded, neighbours as one record. Game thread only.
//
// Rows are the device layer's 192 registers (Jet2 host/device.cpp: the call's register plus 96). Only draws read them,
// and every draw is preceded by a flush (engine.cpp, sync_point). What else writes them, and how each is kept in order:
//   SetVertexShader    a program whose declaration carries constants writes those rows: flush before, then unknown
//   jet2_SetBonePalette  a record of its own, written in place: passed()
//   a waiting entry    the device layer's code may set any of them: flush before, then forget()
#pragma once

#include <stdint.h>
#include <string.h>

namespace jet2::calls {

class HeldConstants {
public:
    static constexpr uint32_t kRows = 192;

    // `rows` registers of four floats from `row` on; the caller has cut them at the last register.
    void write(uint32_t row, const void* data, uint32_t rows) {
        memcpy(said_[row], data, size_t(rows) * kRowBytes);
        for_each_mask(row, rows, [&](uint32_t word, uint32_t mask) { dirty_[word] |= mask; });
    }
    bool pending() const {
        uint32_t any = 0;
        for (uint32_t word = 0; word < kWords; word++) any = in_core_register(any | dirty_[word]);
        return any != 0;
    }
    // Calls emit(row, words, rows) for each run of written rows whose bits differ from what the device layer holds, or
    // that are not known, lowest first. They are known after.
    template <typename Emit>
    void flush(Emit&& emit) {
        for (uint32_t word = 0; word < kWords; word++) {
            while (dirty_[word]) {
                const uint32_t row = word * 32 + static_cast<uint32_t>(__builtin_ctz(dirty_[word]));
                dirty_[word] &= dirty_[word] - 1;
                if (!differs(row)) continue;
                uint32_t end = row;
                do {
                    hold(end);
                    dirty_[end / 32] &= ~(1u << (end % 32));
                    end++;
                } while (end < kRows && (dirty_[end / 32] & 1u << (end % 32)) && differs(end));
                emit(row, held_[row], end - row);
            }
        }
    }
    // Rows that reach the device layer past flush(): what was pending for them is dropped, and what the device layer
    // holds there is not known.
    void passed(uint32_t row, uint32_t rows) {
        for_each_mask(row, rows, [&](uint32_t word, uint32_t mask) {
            dirty_[word] &= ~mask;
            known_[word] &= ~mask;
        });
    }
    // Nothing is known of what the device layer holds. After a flush: what is pending stays pending.
    void forget() { memset(known_, 0, sizeof known_); }

    // A vertex program's declaration carries constants for these rows (CreateVertexShader).
    void program_rows(uint32_t row, uint32_t rows) {
        if (row >= kRows) return;
        if (rows > kRows - row) rows = kRows - row;
        for_each_mask(row, rows, [&](uint32_t word, uint32_t mask) { program_[word] |= mask; });
    }
    bool any_program_rows() const {
        return program_[0] | program_[1] | program_[2] | program_[3] | program_[4] | program_[5];
    }
    // Such a program may have been selected, and the device layer has written its constants. After a flush.
    void program_selected() {
        for (uint32_t word = 0; word < kWords; word++) known_[word] &= ~program_[word];
    }

private:
    static constexpr uint32_t kWords = kRows / 32, kRowBytes = 16;

    // fn(word, mask) for each word of a bitmap that `rows` rows from `row` on touch.
    template <typename Fn>
    static void for_each_mask(uint32_t row, uint32_t rows, Fn&& fn) {
        while (rows) {
            const uint32_t bit = row % 32;
            const uint32_t here = rows < 32 - bit ? rows : 32 - bit;
            fn(row / 32, (here == 32 ? ~0u : (1u << here) - 1) << bit);
            row += here;
            rows -= here;
        }
    }
    // The value, which the compiler cannot make in a NEON register: it does where several words are combined, and the
    // core waits about twenty cycles for the result to come over (0.17 ms a frame in 99th Street).
    static uint32_t in_core_register(uint32_t value) {
        __asm__("" : "+r"(value));
        return value;
    }
    // Bit for bit, as the device layer's GxmSet compares what it stores.
    bool differs(uint32_t row) const {
        if (!(known_[row / 32] & 1u << (row % 32))) return true;
        const uint32_t* a = said_[row];
        const uint32_t* b = held_[row];
        uint32_t difference = 0;
        for (uint32_t i = 0; i < 4; i++) difference = in_core_register(difference | (a[i] ^ b[i]));
        return difference != 0;
    }
    void hold(uint32_t row) {
        memcpy(held_[row], said_[row], kRowBytes);
        known_[row / 32] |= 1u << (row % 32);
    }

    uint32_t said_[kRows][4] = {};   // what the game last wrote, where a row is dirty
    uint32_t held_[kRows][4] = {};   // what the device layer holds, where a row is known
    uint32_t dirty_[kWords] = {};
    uint32_t known_[kWords] = {};
    uint32_t program_[kWords] = {};
};

}  // namespace jet2::calls

#pragma once
#include <cstddef>
struct mallinfo {
    size_t arena, ordblks, smblks, hblks, hblkhd, usmblks, fsmblks, uordblks, fordblks, keepcost;
};
inline struct mallinfo mallinfo() { return {1024, 0, 0, 0, 0, 0, 0, 512, 512, 0}; }

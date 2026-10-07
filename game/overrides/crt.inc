// The crt area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/crt.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// The CRT's heap front end (game/src/crt/, spec M11 §4), cdecl. The game reaches malloc and free through the
// jump thunks 0x0004A8F0 and 0x0004A900, which stay.
// heap_alloc runs to its seventh byte: its first six are the task lookup 0x000128C0's too (rows/task.cpp).
JSRF_ROW(CDECL, 0x0017C900, crt::heap_alloc, "8B44240485C075", nullptr, kKernelCalls)
JSRF_ROW(CDECL, 0x0017C927, crt::nh_malloc, "837C2404E077", nullptr, kKernelCalls)
JSRF_ROW(CDECL, 0x0017C953, crt::malloc, "FF3504522600", nullptr, kKernelCalls)
JSRF_ROW(CDECL, 0x0017C965, crt::free, "6A0C6858421E", nullptr, kKernelCalls)
JSRF_ROW(CDECL, 0x0017E64C, crt::realloc, "6A106830431E", nullptr, kKernelCalls)
// _msize only reads (GetProcessHeap, then RtlSizeHeap, which takes no lock), so A/B can compare it.
JSRF_ROW(CDECL, 0x0017E807, crt::msize, "6A106840431E", nullptr, nullptr)
JSRF_ROW(CDECL, 0x00180D39, crt::calloc_crt, "568B7424080F", nullptr, kKernelCalls)
// _atol and the isspace it calls (spec M12-D11). They only read, so A/B compares them. Game code also reaches
// _atol through the JMP thunk 0x0017C743, which stays.
JSRF_ROW(CDECL, 0x0017C6EB, crt::atol, "568B742408EB", nullptr, nullptr)
JSRF_ROW(CDECL, 0x0017F0B7, crt::is_space, "8B4424043DFF", nullptr, nullptr)

# Gap-filling notes

Hand-maintained record of every rename made to fill XDK gaps (spec §12.1, deliverable 3).
Columns: address | old name | new name | evidence.

| Address | Old | New | Evidence |
|---|---|---|---|
| 0x00145585 | FUN_00145585 | xapi__FUN_00145585 | between QueryPerformanceCounter and CreateEventA; calls NtClose then XapiSetLastNTError; ~40 callers in game and CRT (_close path) and the XBE entry; CloseHandle-shaped |
| 0x001455A3 | FUN_001455a3 | xapi__FUN_001455A3 | same neighbors; calls NtCreateFile/RtlInitAnsiString, SetLastError, XapiSetLastNTError; CreateFile-style opener used by game and CRT |
| 0x0014572E | FUN_0014572e | xapi__FUN_0014572E | same neighbors; calls NtCreateFile, NtOpenFile, NtRead/WriteFile, NtQuery/SetInformationFile, MmAllocate/FreeSystemMemory, XapiSetLastNTError; only caller is FUN_00145a10 (file-copy-shaped) |
| 0x00145A2F | FUN_00145a2f | xapi__FUN_00145A2F | same neighbors; thin NtAllocateVirtualMemory wrapper that calls XapiSetLastNTError (VirtualAlloc-shaped) |
| 0x00145A5D | FUN_00145a5d | xapi__FUN_00145A5D | same neighbors; thin NtFreeVirtualMemory wrapper that calls XapiSetLastNTError (VirtualFree-shaped) |
| 0x00145A99 | FUN_00145a99 | xapi__FUN_00145A99 | same neighbors; thin NtProtectVirtualMemory wrapper that calls XapiSetLastNTError (VirtualProtect-shaped) |
| 0x00145B64 | FUN_00145b64 | xapi__FUN_00145B64 | between ResetEvent and GetLastError; NtWaitForSingleObjectEx plus XapiSetLastNTError; callers FUN_00145c7a and one CRT-region site |
| 0x00145BA8 | FUN_00145ba8 | xapi__FUN_00145BA8 | same neighbors; NtWaitForMultipleObjectsEx plus XapiSetLastNTError (WaitForMultipleObjects-shaped) |
| 0x00145C28 | FUN_00145c28 | xapi__FUN_00145C28 | same neighbors; KeDelayExecutionThread (Sleep-shaped); callers FUN_00145ca6 and two game functions |
| 0x00145CDE | FUN_00145cde | xapi__FUN_00145CDE | same neighbors; NtOpenFile, NtSetInformationFile, NtClose, XapiSetLastNTError (delete/rename-shaped) |
| 0x00145D84 | FUN_00145d84 | xapi__FUN_00145D84 | same neighbors; NtOpenFile, NtSetInformationFile, NtClose, XapiSetLastNTError (delete/rename-shaped) |
| 0x00145E12 | FUN_00145e12 | xapi__FUN_00145E12 | iteration 2: between xapi__FUN_00145D84 and xapi__FUN_00145E7E; 108 bytes, no calls; sole caller xapi__FUN_00145E7E (directory-find helper) |
| 0x00145E7E | FUN_00145e7e | xapi__FUN_00145E7E | same neighbors; NtOpenFile, NtQueryDirectoryFile, NtClose; helper FUN_00145e12 (FindFirstFile-shaped) |
| 0x00145F8B | FUN_00145f8b | xapi__FUN_00145F8B | same neighbors; NtReadFile plus NtWaitForSingleObject (ReadFile-shaped); callers game, CRT-region and FUN_00146cfe/FUN_00146d42 |
| 0x00146078 | FUN_00146078 | xapi__FUN_00146078 | same neighbors; NtWriteFile plus NtWaitForSingleObject (WriteFile-shaped); callers game and CRT _write path |
| 0x0014614E | FUN_0014614e | xapi__FUN_0014614E | same neighbors; NtQueryInformationFile/NtSetInformationFile (SetFilePointer-shaped); callers game and CRT _lseek/_close path |
| 0x00146248 | FUN_00146248 | xapi__FUN_00146248 | same neighbors; NtQueryInformationFile/NtSetInformationFile; sole caller game FUN_0002d570 |
| 0x00146310 | FUN_00146310 | xapi__FUN_00146310 | same neighbors; NtFlushBuffersFile plus XapiSetLastNTError (FlushFileBuffers-shaped) |
| 0x00146337 | FUN_00146337 | xapi__FUN_00146337 | same neighbors; NtQueryInformationFile plus XapiSetLastNTError; sole caller FUN_001463c6 (GetFileSize-shaped) |
| 0x00146375 | FUN_00146375 | xapi__FUN_00146375 | same neighbors; NtReadFile plus XapiSetLastNTError (synchronous read helper) |
| 0x0014646E | FUN_0014646e | xapi__FUN_0014646E | between XapiSetLastNTError and XapiSelectCachePartition; NtOpenFile, NtQueryVolumeInformationFile, __allmul (GetDiskFreeSpaceEx-shaped) |
| 0x001468AE | FUN_001468ae | xapi__FUN_001468AE | between XUnmountAlternateTitleA and XCalculateSignatureBegin; NtOpenFile, NtQueryVolumeInformationFile (volume query) |
| 0x00146949 | FUN_00146949 | xapi__FUN_00146949 | same neighbors; NtCreateFile (directory create-shaped); callers game and FUN_00146fa7 |
| 0x001469B5 | FUN_001469b5 | xapi__FUN_001469B5 | same neighbors; NtOpenFile, NtSetInformationFile; sole caller FUN_00146fa7 |
| 0x00146A43 | FUN_00146a43 | xapi__FUN_00146A43 | iteration 2: between xapi__FUN_001469B5 and xapi__FUN_00146B17; XcSHAInit/XcSHAUpdate; callers xapi__FUN_00146B17 and xapi__FUN_00146B52 (signature hashing) |
| 0x00146B17 | FUN_00146b17 | xapi__FUN_00146B17 | same neighbors; calls XcSHAUpdate and FUN_00146a43; sole caller FUN_00146be7 (signature update path) |
| 0x00146B52 | FUN_00146b52 | xapi__FUN_00146B52 | same neighbors; sole caller XCalculateSignatureBegin; allocates a 0x7C-byte state, picks XboxSignatureKey or an alternate key by certificate title ID, then hashes via FUN_00146a43 |
| 0x00146C6C | FUN_00146c6c | xapi__FUN_00146C6C | iteration 2: between XCalculateSignatureBegin and xapi__FUN_00146F4B; 64-bit arithmetic (__allmul, __aullrem, __aullshr) with FUN_00146c58; callers xapi__FUN_00146FA7 and xapi__FUN_0014720A (file-time conversion helper) |
| 0x00146ECD | FUN_00146ecd | xapi__FUN_00146ECD | iteration 2: same neighbors; calls xapi__FUN_00145585, xapi__FUN_001455A3, _wcscmp, FUN_00146cfe/FUN_00146d42; callers xapi__FUN_00146FA7 and xapi__FUN_0014720A |
| 0x00146F4B | FUN_00146f4b | xapi__FUN_00146F4B | between XCalculateSignatureBegin and OutputDebugStringA; KeQuerySystemTime, NtSetInformationFile; sole caller FUN_00146fa7 |
| 0x00146FA7 | FUN_00146fa7 | xapi__FUN_00146FA7 | same neighbors; 611 bytes, NtCreateFile, RtlNtStatusToDosError, calls the file helpers above (CreateFileA-shaped); callers game and CRT |
| 0x0014720A | FUN_0014720a | xapi__FUN_0014720A | same neighbors; RtlNtStatusToDosError, FUN_00146c6c, FUN_00146ecd, FUN_0014b3b1; sole caller game FUN_0012e240 |
| 0x001472D9 | FUN_001472d9 | xapi__FUN_001472D9 | same neighbors; ExQueryNonVolatileSetting plus RtlNtStatusToDosError; callers FUN_0014769e and FUN_0014b44b |
| 0x001472FB | FUN_001472fb | xapi__FUN_001472FB | same neighbors; 8 bytes, reads the HalBootSMCVideoMode kernel variable; sole caller game FUN_00156ab0 |
| 0x0014732C | FUN_0014732c | xapi__FUN_0014732C | same neighbors; calls ExQueryNonVolatileSetting; callers game FUN_00156ab0 and one other site |
| 0x00147378 | FUN_00147378 | xapi__FUN_00147378 | same neighbors; calls ExQueryNonVolatileSetting; callers DSOUND FUN_001a0053 and one other site |
| 0x001473BC | FUN_001473bc | xapi__FUN_001473BC | same neighbors; calls ExQueryNonVolatileSetting; sole caller XapiInitProcess |
| 0x00147413 | FUN_00147413 | xapi__FUN_00147413 | between OutputDebugStringA and XLaunchNewImageA; MmAllocateContiguousMemory, MmPersistContiguousMemory; sole caller FUN_001474ed |
| 0x001474ED | FUN_001474ed | xapi__FUN_001474ED | same neighbors; HalReturnToFirmware, RtlNtStatusToDosError; sole caller XLaunchNewImageA |
| 0x00147645 | FUN_00147645 | xapi__FUN_00147645 | iteration 2: between XLaunchNewImageA and xapi__FUN_0014769E; 33 bytes, no calls; sole caller xapi__FUN_0014769E (time-zone helper) |
| 0x00147666 | FUN_00147666 | xapi__FUN_00147666 | iteration 2: same neighbors; 56 bytes, no calls; sole caller xapi__FUN_0014769E (time-zone helper) |
| 0x0014769E | FUN_0014769e | xapi__FUN_0014769E | between XLaunchNewImageA and GetTimeZoneInformation; sole caller GetTimeZoneInformation; uses FUN_001472d9, FUN_00147645, FUN_00147666 |
| 0x00147748 | FUN_00147748 | xapi__FUN_00147748 | same neighbors; 8 bytes, reads the KeTickCount kernel variable (GetTickCount-shaped); callers game FUN_00170c50 and FUN_00171e00 |
| 0x00147750 | FUN_00147750 | xapi__FUN_00147750 | same neighbors; RtlTimeToTimeFields; sole caller FUN_00147830 |
| 0x001477BB | FUN_001477bb | xapi__FUN_001477BB | same neighbors; RtlTimeFieldsToTime, XapiSetLastNTError; sole caller FUN_00147830 |
| 0x00147830 | FUN_00147830 | xapi__FUN_00147830 | same neighbors; RtlTimeToTimeFields/RtlTimeFieldsToTime; sole caller GetTimeZoneInformation |
| 0x00147B96 | FUN_00147b96 | xapi__FUN_00147B96 | iteration 2: between GetTimeZoneInformation and xapi__FUN_00147BEC; calls GetTimeZoneInformation and __allmul; sole caller xapi__FUN_00147BEC |
| 0x00147BEC | FUN_00147bec | xapi__FUN_00147BEC | between GetTimeZoneInformation and XapiCallThreadNotifyRoutines; KeQuerySystemTime, RtlTimeToTimeFields, FUN_00147b96 (GetLocalTime-shaped); sole caller game FUN_00073440 |
| 0x00147CA3 | (no function; undefined bytes) | UnhandledExceptionFilter | function created by Ghidra as a side effect of creating the function at 0x00147EBB (it is a call target of that function's SEH handler); the name was assigned by Ghidra, not by us (an existing label). 29 bytes. XAPI's unhandled-exception filter, called from 0x00147F3C inside the SEH filter at 0x00147F39 (the handler is the separate code at 0x00147F42, `MOV ESP,[EBP-0x18]`): returns EXCEPTION_CONTINUE_SEARCH unless a top-level filter was stored at [0x0027DCDC] (`mov eax,[0x27dcdc]` at its entry), so a crash on a game thread reaches the host crash filter. Only xref: 0x00147F3C |
| 0x00147DAC | FUN_00147dac | xapi__FUN_00147DAC | between SetThreadPriorityBoost and RaiseException; NtSuspendThread plus XapiSetLastNTError (SuspendThread-shaped) |
| 0x00147DD2 | FUN_00147dd2 | xapi__FUN_00147DD2 | same neighbors; NtResumeThread plus XapiSetLastNTError (ResumeThread-shaped) |
| 0x00147EBB | (no function; undefined bytes) | xapi__FUN_00147EBB | function created here (152 bytes in functions.csv, the range 0x147EBB-0x147F52; Ghidra's own flow body is 140 bytes because the 12 bytes of SEH filter/handler code at 0x147F39-0x147F44 are reached only through the scope table 0x001E0B88, not by flow; 0x147F45-0x147F52 is reached by normal flow, `jmp 0x147f45` at 0x00147F37); Ghidra auto-named it XapiThreadStartup, renamed to follow spec 12.1. XAPI's thread startup: CreateThread (0x00147F53) passes it as PsCreateSystemThreadEx's SystemRoutine (push 0x147ebb at 0x00147F65). Builds an SEH frame (scope table 0x001E0B88), reads fs:[0x28] at 0x00147ECB, sets up TLS from the XBE template, calls the notify routines and StartRoutine, ends with PsTerminateSystemThread. Runs natively (spec M2 4.3) |
| 0x00147FA7 | FUN_00147fa7 | xapi__FUN_00147FA7 | between CreateThread and the entry; 13 bytes, `mov eax,fs:[0x28]; mov eax,[eax+0x12c]; ret` (field read through the KPCR, thread-id helper); callers FUN_0017e3f8 and FUN_0017e58f (CRT block). Controller ruling |
| 0x00147FB4 | (no function; undefined bytes) | xapi__FUN_00147FB4 | function created here (111 bytes, 0x147FB4-0x148022); it is the thread start routine the entry passes to CreateThread (push 0x147fb4 at 0x148056); reads fs:[0x20], fs:[0x28], fs:[0x4]. Stays redirect=no. Controller ruling |
| 0x00148023 | entry | xapi__FUN_00148023 | XBE entry point; computes TLS index from the TLS directory and calls CreateThread (spec §4). Stays redirect=no (the entry runs natively) |
| 0x00148164 | FUN_00148164 | xapi__FUN_00148164 | iteration 2: between xapi__FUN_00148023 and xapi__FUN_001489AD; 88 bytes SEH helper function (FUN_0017d1f8, __SEH_epilog); callers all XAPI: XLaunchNewImageA, XapiMapLetterToDirectory, xapi__FUN_00146FA7, xapi__FUN_00147413, xapi__FUN_0014A933 |
| 0x00148261 | FUN_00148261 | xapi__FUN_00148261 | iteration 2: same heap block; NtAllocateVirtualMemory/NtFreeVirtualMemory; callers xapi__FUN_0014910E and FUN_001483a2 |
| 0x001483A2 | FUN_001483a2 | xapi__FUN_001483A2 | iteration 2: same heap block; callers xapi__FUN_00148E69 and xapi__FUN_0014910E; calls FUN_00148261 |
| 0x00148435 | FUN_00148435 | xapi__FUN_00148435 | iteration 2: same heap block; NtAllocateVirtualMemory; callers xapi__FUN_00148A3C and xapi__FUN_00148F87 |
| 0x001485C0 | FUN_001485c0 | xapi__FUN_001485C0 | iteration 2: same heap block; NtFreeVirtualMemory; sole caller xapi__FUN_001489AD |
| 0x001485F2 | FUN_001485f2 | xapi__FUN_001485F2 | iteration 2: same heap block; RtlCompareMemoryUlong (677 bytes, free-block scan); callers xapi__FUN_00148A3C, xapi__FUN_00148F87, xapi__FUN_00149F5E |
| 0x001489AD | FUN_001489ad | xapi__FUN_001489AD | between entry and XapiFormatObjectAttributes; statically linked Rtl-style heap (the XBE imports no Rtl heap functions from the kernel); calls NtFreeVirtualMemory; caller FUN_0014a805 |
| 0x00148A3C | FUN_00148a3c | xapi__FUN_00148A3C | between entry and XapiFormatObjectAttributes; statically linked Rtl-style heap (the XBE imports no Rtl heap functions from the kernel); free-list coalescing with RtlCompareMemoryUlong; sole caller FUN_0014a12e |
| 0x00148E3A | FUN_00148e3a | xapi__FUN_00148E3A | heap exception (controller ruling, outside the sandwich rule): decompiled as RtlSizeHeap (reads the block header at -0x10/-0x0B/-0x0A/-0x18, returns -1 if the in-use bit is clear); 47 bytes; sole caller is CRT FUN_0017e807 (_msize-shaped) which would otherwise call it natively on blocks from the redirected allocator |
| 0x00148E69 | FUN_00148e69 | xapi__FUN_00148E69 | between entry and XapiFormatObjectAttributes; statically linked Rtl-style heap (the XBE imports no Rtl heap functions from the kernel); commits pages with NtAllocateVirtualMemory; callers FUN_00148f87 and FUN_001493b8 |
| 0x00148F87 | FUN_00148f87 | xapi__FUN_00148F87 | between entry and XapiFormatObjectAttributes; statically linked Rtl-style heap (the XBE imports no Rtl heap functions from the kernel); NtAllocateVirtualMemory/NtFreeVirtualMemory; sole caller FUN_001497dc |
| 0x0014910E | FUN_0014910e | xapi__FUN_0014910E | between entry and XapiFormatObjectAttributes; statically linked Rtl-style heap (the XBE imports no Rtl heap functions from the kernel); NtFreeVirtualMemory; sole caller FUN_00149f5e |
| 0x001493B8 | FUN_001493b8 | xapi__FUN_001493B8 | between entry and XapiFormatObjectAttributes; statically linked Rtl-style heap (the XBE imports no Rtl heap functions from the kernel); heap creation (NtQueryVirtualMemory, RtlInitializeCriticalSection); sole caller XapiInitProcess |
| 0x001497DC | FUN_001497dc | xapi__FUN_001497DC | between entry and XapiFormatObjectAttributes; statically linked Rtl-style heap (the XBE imports no Rtl heap functions from the kernel); allocator (RtlAllocateHeap-shaped: RtlEnterCriticalSection, size-class free lists, NtAllocateVirtualMemory, RtlRaiseException); callers game allocators and CRT malloc path |
| 0x00149F4B | FUN_00149f4b | xapi__FUN_00149F4B | between entry and XapiFormatObjectAttributes; statically linked Rtl-style heap (the XBE imports no Rtl heap functions from the kernel); RtlLeaveCriticalSection epilogue helper; sole caller FUN_001497dc |
| 0x00149F5E | FUN_00149f5e | xapi__FUN_00149F5E | between entry and XapiFormatObjectAttributes; statically linked Rtl-style heap (the XBE imports no Rtl heap functions from the kernel); free path (RtlEnterCriticalSection, NtFreeVirtualMemory); callers FUN_0014a12e, FUN_0014a821, FUN_0014a85b |
| 0x0014A11B | FUN_0014a11b | xapi__FUN_0014A11B | iteration 2: between xapi__FUN_00149F5E and XapiFormatObjectAttributes (heap block); RtlLeaveCriticalSection wrapper; sole caller xapi__FUN_00149F5E |
| 0x0014A12E | FUN_0014a12e | xapi__FUN_0014A12E | iteration 2: same heap block; 1672 bytes, calls xapi__FUN_001497DC, xapi__FUN_00148A3C, xapi__FUN_00149F5E and NtFreeVirtualMemory (reallocate/free-shaped); sole caller is CRT FUN_0017e64c |
| 0x0014A7EF | FUN_0014a7ef | xapi__FUN_0014A7EF | iteration 2: same heap block; RtlLeaveCriticalSection wrapper; sole caller FUN_0014a12e |
| 0x0014A805 | FUN_0014a805 | xapi__FUN_0014A805 | heap exception (controller ruling): decompiled as HeapDestroy (calls xapi__FUN_001489AD, SetLastError(6) on failure, returns the success flag); 28 bytes; sole caller game FUN_001436d0. A native destroy of a redirected heap would corrupt state |
| 0x0014A838 | FUN_0014a838 | xapi__FUN_0014A838 | heap exception (controller ruling): decompiled as GetProcessHeap (`mov eax,[0x27DCD4]; ret`, 6 bytes, so still above the 5-byte patch minimum and redirect=yes); 22 callers (game allocators, CRT FUN_0017c900/FUN_0017c965/FUN_0017e64c/FUN_0017e807/FUN_00180d39). The M2 xapi replacement must fill the process-heap global 0x0027DCD4 because native code may read it directly |
| 0x0014A8A1 | FUN_0014a8a1 | xapi__FUN_0014A8A1 | iteration 2: between XapiFormatObjectAttributes and xapi__FUN_0014A8D0; 46 bytes, no calls; callers xapi__FUN_00145B64, xapi__FUN_00145BA8, xapi__FUN_00145C28 (timeout conversion helper for the wait/sleep wrappers) |
| 0x0014A8D0 | FUN_0014a8d0 | xapi__FUN_0014A8D0 | between XapiFormatObjectAttributes and XapiMapLetterToDirectory; NtOpenFile, NtQueryVolumeInformationFile, NtClose; callers XMountUtilityDrive and XapiInitProcess |
| 0x0014A933 | FUN_0014a933 | xapi__FUN_0014A933 | same neighbors; NtCreateFile, NtWriteFile, NtQueryInformationFile, XGetSectionSize; sole caller XapiMapLetterToDirectory |
| 0x0014AD4E | FUN_0014ad4e | xapi__FUN_0014AD4E | between XapiMapLetterToDirectory and XapiBootToDash; calls XapiMapLetterToDirectory; sole caller XapiInitProcess |
| 0x0014AF17 | FUN_0014af17 | xapi__FUN_0014AF17 | between XapiInitProcess and XAutoPowerDownResetTimer; NtOpenFile, NtWriteFile, NtDeviceIoControlFile, NtFsControlFile, KeQuerySystemTime; sole caller XMountUtilityDrive |
| 0x0014B234 | FUN_0014b234 | xapi__FUN_0014B234 | same neighbors; recursive directory walk (NtOpenFile, NtQueryDirectoryFile, NtSetInformationFile); callers itself and FUN_0014b3b1 |
| 0x0014B3B1 | FUN_0014b3b1 | xapi__FUN_0014B3B1 | same neighbors; NtOpenFile, NtClose, calls FUN_0014b234; sole caller FUN_0014720a |
| 0x0017D242 | FUN_0017d242 | crt__FUN_0017D242 | between __SEH_epilog and __aullshr in the CRT block; sprintf-shaped (stack FILE, FUN_0017f494 formatter, __flsbuf NUL terminator); sole caller XMountUtilityDrive |
| 0x0017D418 | FUN_0017d418 | crt__FUN_0017D418 | iteration 2: between _wcscmp and __stricmp in the CRT block; wide sprintf-shaped (FUN_0017fd0c formatter, __flsbuf); callers XapiMapLetterToDirectory and xapi__FUN_00146FA7 |
| 0x0017E38F | FUN_0017e38f | crt__FUN_0017E38F | between ___DestructExceptionObject and ?_inconsistency@@YAXXZ; KeBugCheck terminate path; callers ?_inconsistency@@YAXXZ, FUN_0017e129, FUN_0018071a |
| 0x0017E3F8 | FUN_0017e3f8 | crt__FUN_0017E3F8 | between ?_inconsistency@@YAXXZ and __CallSettingFrame@12; KeBugCheck, reads fs:[0x24/0x28/0x4]; 14 callers all in the CRT block |
| 0x0017E47A | FUN_0017e47a | crt__FUN_0017E47A | same neighbors; KeBugCheck, __SEH_epilog, FUN_0017c965, FUN_0017f2a3 (CRT lock init-shaped) |
| 0x0017E74B | FUN_0017e74b | crt__FUN_0017E74B | between __CallSettingFrame@12 and FID_conflict:__set_errno_from_matherr; KeBugCheck, CRT lock helpers; sole caller FUN_0017e7f5 |
| 0x0017F215 | FUN_0017f215 | crt__FUN_0017F215 | between __callnewh and __flsbuf; 18-byte RtlLeaveCriticalSection wrapper (_unlock-shaped); callers all CRT |
| 0x0017F2A3 | FUN_0017f2a3 | crt__FUN_0017F2A3 | same neighbors; RtlEnterCriticalSection wrapper (_lock-shaped); callers all CRT (_lock_file, _flsall, malloc) |
| 0x00181036 | FUN_00181036 | crt__FUN_00181036 | between __controlfp and __lseek; 16-byte RtlInitializeCriticalSection wrapper; caller FUN_00181046 |
| 0x00182161 | FUN_00182161 | crt__FUN_00182161 | between __get_osfhandle and __flush; RtlEnterCriticalSection and CRT lock helpers; callers __close, __lseek, __write, FUN_001828c1 |
| 0x001821D4 | FUN_001821d4 | crt__FUN_001821D4 | same neighbors; RtlLeaveCriticalSection wrapper; callers FUN_001811ee, FUN_00181489, FUN_0018295f, FUN_00182a73 |
| 0x0018D660 | FUN_0018d660 | d3d__FUN_0018D660 | in the D3D section between D3DDevice_GetBackBuffer (0x0018D620) and D3DDevice_CopyRects (0x0018D7C0); RET 4 (one argument); decompiled: reads the CRTC scanline register [[D3D_g_pDevice+0x438]+0x600808] & 0x7FF and writes {InVBlank@0, ScanLine@4}, so it is D3DDevice_GetRasterStatus-shaped but the real name is not certain; three callers 0x00154BC7, 0x00154BE5, 0x00154BF7 inside the game's raster-status poll 0x00154BB0 (M3a surface notes, section 1.7 and the per-function table). Replaced in M3a |
| 0x0019E4BC | FUN_0019e4bc | dsound__FUN_0019E4BC | at the start of the DSOUND section, before IDirectSound_AddRef (0x0019E4C6); body `XOR EAX,EAX; RET 0xC` (0x0019E4BC); one call site 0x001684C5 pushes pds, [wrapper+0x10] and 3, so it is IDirectSound_SetMixBinHeadroom-shaped (a stub) but the real name is not certain. Runs natively (redirect=no override, M3a plan ruling P3) |
| 0x0019E4C1 | FUN_0019e4c1 | dsound__FUN_0019E4C1 | same neighbors; body `XOR EAX,EAX; RET 4` (0x0019E4C1); one stack argument (the IDirectSound pointer); called at 0x001684D3 (right after DirectSoundCreate) and 0x00168516 (before GetCaps); a no-op stub, real name unknown. Runs natively (redirect=no override, M3a plan ruling P3) |
| 0x0019E523 | FUN_0019e523 | dsound__FUN_0019E523 | between IDirectSoundBuffer_Release (0x0019E50D) and IDirectSound_GetCaps (0x0019F024); no arguments (`RET`); checks the KPCR Irql byte (FS:[0x24]), takes the critical section 0x001BA050 through kernel imports 0x001C4064/0x001C4060 and installs 8 function pointers at 0x001BA080..0x001BA09C: DSOUND internal init, called once at 0x001684B7; real name unknown. Replaced in M3a |

## Left as game

| Address | Old | New | Evidence |
|---|---|---|---|
| 0x0014B6C4 | FUN_0014b6c4 | (left as game) | Looks like the XDK section-by-name lookup (walks the XBE section table comparing names, SetLastError(0x490) on a miss) and sits next to XGetSectionSize, but it lies between _rtinit (CRT) and XGetSectionSize (XAPILIB), so it is not in the same-library sandwich list and the brief's rename rule does not apply. Same for its neighbors FUN_0014b6c0, FUN_0014b72b, FUN_0014b74c. These four are internal to the redirected XapiInitProcess/XapiMapLetterToDirectory and unreachable once those are redirected |

## Iteration limit

The renames changed the lists; the one allowed second pass renamed 18 more functions. Six new candidates appeared after that pass and are left untouched (iteration budget used): FUN_00146c58, FUN_00146cfe, FUN_00146d42, FUN_00148381, FUN_00148897, FUN_00148991. These are probably XAPI internals, labelled game - do not pick for decompilation.

## Header-page references outside XDK (M2 notes)

The XBE header page (0x10000) is the M2-D3 hybrid at runtime (the XBE header at its original offsets, plus "MZ", `e_lfanew` and a copy of the NT headers; M2 spec §3.2), so a native read of an XBE header field returns the real XBE data. (In M1 the page held the host's PE header; this list was written then.) `xapi__FUN_00146B52` is now an XDK function (it is reached only through XCalculateSignatureBegin, an XDK function), so its reads left the header_refs list. XDK code is not listed in header_refs.csv, but it is not all replaced: XCalculateSignatureBegin is an unregistered `redirect=yes` XAPILIB function and runs natively, reading the header page like any other native code (see the M2 policy note above). Its reads are of real XBE header fields (0x10118, the certificate), which the hybrid page keeps. `FUN_0014b6c4` is still listed in xdk_coverage.md.

| Site | Function | Target | What it reads |
|---|---|---|---|
| 0x00146B54 | xapi__FUN_00146B52 | 0x00010118 | READ of the XBE header field holding the certificate address (loaded into ESI) |
| 0x00146B78 | xapi__FUN_00146B52 | 0x00010180 | READ of certificate+8, the title ID (`cmp [esi+8],ebx`; Ghidra folded the pointer into 0x10180) |
| 0x00146B82 | xapi__FUN_00146B52 | 0x000101D4 | READ of certificate+0x5C, the first alternate title ID (loop over the 16-entry alternate-title-ID table) |
| 0x00146B82 | xapi__FUN_00146B52 | 0x000101D8 | READ of the next alternate title ID in the same loop (pointer advances by 4 per iteration) |
| 0x0014B6DC | FUN_0014b6c4 | 0x0001011C | READ of the header's NumberOfSections |
| 0x0014B6E2 | FUN_0014b6c4 | 0x00010120 | READ of the header's PointerToSectionTable |
| 0x0014B6EF | FUN_0014b6c4 | 0x0001035C | READ of the section-name pointer (offset +0x14) of a section header (0x10348 + 0x14), inside the section-table scan loop |


## Redirect change after creating 0x00147EBB (M2 task 6)

Creating the function at 0x00147EBB flipped `XapiCallThreadNotifyRoutines` (0x00147C6B) from redirect=yes to redirect=no. It has three callers: 0x00147E50 (in ExitThread, XDK) and 0x00147F22 and 0x00147F32 (both in the thread startup). The last two sat in undefined bytes, which the redirect rule counts as non-XDK code, hence yes. They are now inside the XDK function `xapi__FUN_00147EBB`, so no non-XDK code references 0x00147C6B any more and the plain rule gives no. No behavior change: under the M2 policy XAPILIB functions run natively whether they are redirect=yes (decision Native, no registry entry) or redirect=no (Untouched). The same re-export added `UnhandledExceptionFilter` (0x00147CA3, redirect=yes, also native), see the table above.

## Native-root rule

`xapi__FUN_00148023` (the XBE entry) and `xapi__FUN_00147FB4` (the thread start routine it passes to CreateThread) run natively (spec 6.2.7) and stay redirect=no. Every XDK function they reference (call or data reference), other than each other, must therefore be redirect=yes so the host replaces it (spec 7.3). Naming these two functions made the callees' only non-XDK callers disappear, so the plain rule flipped two of them to no; `redirect_overrides.csv` forces them back.

References found with Ghidra (callees and operands of both functions):

| Root | Referenced XDK function | redirect | How |
|---|---|---|---|
| 0x00148023 | xapi__FUN_00145585 (0x00145585) | yes | by the plain rule (game and CRT callers) |
| 0x00148023 | CreateThread (0x00147F53) | yes | by the plain rule |
| 0x00148023 | xapi__FUN_00147FB4 | no | the other root (data reference, `push 0x147fb4`); stays no |
| 0x00148023 | XapiBootToDash (0x0014ADA3) | yes | OVERRIDE |
| 0x00147FB4 | XapiInitProcess (0x0014AE08) | yes | OVERRIDE |
| 0x00147FB4 | XapiBootToDash (0x0014ADA3) | yes | OVERRIDE |
| 0x00147FB4 | _cinit (0x0014B4B5), _rtinit (0x0014B50D) | no | CRT is always redirect=no; the original CRT runs |
| 0x00147FB4 | FUN_0006f9e0 | n/a | game function (the game entry), not XDK |

Overrides added to `redirect_overrides.csv`: 0x0014ADA3 (XapiBootToDash) and 0x0014AE08 (XapiInitProcess), both `yes`. 0x00148023 and 0x00147FB4 are deliberately not overridden.

**M2 policy (spec M2-D2, §3.3, §3.4).** Since M2, `redirect=yes` means "may be redirected", not "is redirected". The host patches a `redirect=yes` function only when the replacement registry has it, or when it is in the XPP section or in D3D8, DSOUND or XGRAPHC (then it traps). Every other `redirect=yes` XAPILIB function, including the two overrides above, runs natively. The native-root rule still holds as stated; no override changes are needed.

## redirect changes against the pre-gap-fill export (43f15b7)

40 rows gained redirect=yes (all newly prefixed rows with game callers or heap/exception roots); 3 existing rows are now redirect=no. In all three the only callers are XDK functions, so they are reachable only from redirected XAPI code:

| Function | Callers (verified in Ghidra) | Why no |
|---|---|---|
| GetTimeZoneInformation (0x00147A3A) | xapi__FUN_00147B96 only | FUN_00147B96's sole caller is xapi__FUN_00147BEC (GetLocalTime-shaped, redirect=yes) |
| XapiMapLetterToDirectory (0x0014AA1A) | XMountMUA (XPP section, XDK) and xapi__FUN_0014AD4E | FUN_0014AD4E's sole caller is XapiInitProcess (now redirect=yes) |
| XGetSectionSize (0x0014B76A) | XapiMapLetterToDirectory and xapi__FUN_0014A933 | both XDK; FUN_0014A933's sole caller is XapiMapLetterToDirectory |

XapiBootToDash and XapiInitProcess also lost yes in the first fix attempt (their game-labelled callers became XDK); the native-root overrides restore them. Separately, xapi__FUN_001489AD (heap destroy worker) is redirect=no because its sole caller is now xapi__FUN_0014A805 (HeapDestroy, redirect=yes); it was not yes in 43f15b7.

## D3D8 functions that run natively before Direct3D_CreateDevice (M2 task 12)

The game calls some D3D8 functions before `Direct3D_CreateDevice` (0x0018E460). Under the M2 policy a `redirect=yes` D3D8 function with no replacement traps, so each function that is hardware-free runs natively instead, through a `redirect=no` row in `redirect_overrides.csv` (spec M2 §1 criterion 1 and §8 amendments). Hardware-free means, checked in Ghidra for the function and every callee: no access to the GPU range (0xFD000000+), no push-buffer writes, no state that exists only after CreateDevice, no call to an XDK function that would trap (kernel imports are allowed). M3 replaces all of them. M2 allowed at most 8 overrides; M3a plan ruling P3 extends that, see the next section.

| Function | Address | Ghidra evidence | Kernel imports it uses |
|---|---|---|---|
| FUN_00199820 | 0x00199820 | `MOV EAX,1; RET 4`, no memory access. Called at 0x00155409 (`push 0; call; mov [0x2650DC],eax`) | none |
| D3D_GetAdapterModeCount | 0x00199830 | Counts matching rows of the static display-mode table at 0x0019A728 (12-byte rows, via FUN_001935DF 0x001935DF) against the AV capabilities word. Only memory reads, plus the `AvSendTVEncoderOption` import below. Called at 0x001569A8 by FUN_001569a0 | `AvSendTVEncoderOption(0, 6, 0, &0x0019DEC0)` (ordinal 2, slot 0x001C4100), from CMiniport_GetDisplayCapabilities (0x001935C0), which caches the result in 0x0019DEC0 |
| D3D_EnumAdapterModes | 0x001998D0 | Same table scan as D3D_GetAdapterModeCount, then fills the caller's D3DDISPLAYMODE (width, height, refresh 50 or 60, Flags via FUN_00193580 at 0x00193580, which is only bit tests on the row flags, and Format from `Mode & 3` through the jump table at 0x00199A14). The adapter argument is ignored; returns D3DERR_INVALIDCALL (0x8876086C) when `Mode >> 2` is past the end of the matching rows. Called at 0x001569DD by FUN_001569a0. Callees FUN_001935DF, CMiniport_GetDisplayCapabilities and FUN_00193580 are already redirect=no. | the same `AvSendTVEncoderOption` option 6 |
| D3D_CheckDeviceFormat | 0x00199A60 | `RET 0x18` (six arguments). Rejects adapter != 0 (0x8876086C) and device type != 1 (0x8876086B), then tests format bits in the static byte table at 0x0019A058; returns 0 or D3DERR_NOTAVAILABLE (0x8876086A). Reads only its arguments and that table. Called at 0x00156A5D by FUN_00156a30. | none |
| FUN_00199AE0 | 0x00199AE0 | `RET 0x14` (five arguments, shaped like CheckDepthStencilMatch; the name stays unknown). Rejects adapter != 0 (0x8876086C) and device type != 1 (0x8876086B), then tests the byte table at 0x0019A058 (the one D3D_CheckDeviceFormat uses); returns 0 or 0x8876086A. No callees. Called at 0x00156A70 by FUN_00156a30. | none |
| D3D_GetDeviceCaps | 0x00199A30 | `RET 0xC` (Adapter, DeviceType, D3DCAPS8*). Rejects adapter != 0 (0x8876086C) and device type != 1 (0x8876086B), then calls D3DDevice_GetDeviceCaps (0x0018CB40, already redirect=no: `REP MOVSD`, 0x35 dwords from 0x0022E480 to the caller's buffer) and returns 0. The source is a static D3DCAPS8 template in .data, filled in the XBE file (DeviceType 1, non-zero caps), not device state. Called at 0x00156AD2 by FUN_00156ab0 with the buffer at 0x00265000. | none |

## Native D3D8, XGRAPHC and DSOUND functions added for M3a (M3a task 1)

Spec M3a-D4 and M3a-D7 and M3a plan ruling P3 extend the M2 rule above: every function the game calls that is NATIVE-SAFE (touches only its arguments, a resource header, static tables, game-heap allocation, plain `Mm*` memory or the D3D shadow arrays; never `D3D_g_pDevice`, the static CDevice at 0x0019B200, GPU registers or fences) runs natively through a `redirect=no` row, each citing its Ghidra evidence in `redirect_overrides.csv`. The eight-override cap of M2 no longer applies; this milestone adds twelve rows, eighteen in all. The per-function survey is `docs/superpowers/notes/2026-10-02-m3a-surface.md` (part 2, section 1).

| Function | Address | Library | Why native |
|---|---|---|---|
| D3D_SetPushBufferSize | 0x0018E440 | D3D8 | writes only the two globals [0x0019E32C] and [0x0019E328]; never executed at boot |
| D3DResource_GetType | 0x00192790 | D3D8 | pure switch on Common&0x70000 and Format bits |
| D3DResource_AddRef | 0x00192950 | D3D8 | Common++ and, for a surface whose own count is 0, a recursive call on the Parent (+0x14); xd3d8 resources use the same Common encoding, so native AddRef and a replaced Release agree |
| D3D_AllocContiguousMemory | 0x00199B40 | D3D8 | only MmAllocateContiguousMemoryEx(Size, 0, 0x7FFFFFF, Alignment, 0x404), which xkrnl implements |
| MmFreeContiguousMemory (D3D stub) | 0x00199B60 | D3D8 | a single `JMP [0x001C404C]` to the kernel import |
| XGSetSurfaceHeader | 0x001BBCA5 | XGRAPHC | fills a D3DSurface header; its only callee FUN_001bbafb (XGRAPHC) is pure |
| XGSetVertexBufferHeader | 0x001BBCE8 | XGRAPHC | three stores into a D3DVertexBuffer header |
| XGSetIndexBufferHeader | 0x001BBD00 | XGRAPHC | three stores into a D3DIndexBuffer header |
| XGCompressRect | 0x001BBE7C | XGRAPHC | DXT compression; callees are CRT or allocator code (0x0017C3E8, 0x0017C61D, 0x0018566A, 0x001865EE, 0x0017D716 thunk) plus FUN_001bbd18 (XGRAPHC, pure) |
| IDirectSoundBuffer_Unlock | 0x0019E4F2 | DSOUND | `XOR EAX,EAX; RET 0x14`, a no-op in the XDK |
| dsound__FUN_0019E4BC | 0x0019E4BC | DSOUND | `XOR EAX,EAX; RET 0xC` |
| dsound__FUN_0019E4C1 | 0x0019E4C1 | DSOUND | `XOR EAX,EAX; RET 4` |

## XGCompressRect's DXT internals (M11 task 1)

Spec M11-D5's `library_overrides.csv` names seven functions in the CRT ranges as XGRAPHC: the DXT compressor's internals, which only `XGCompressRect` (0x001BBE7C, itself `redirect=no` above) reaches. Their callers are still labelled game, so the redirect rule would make them `redirect=yes`, and an XGRAPHC `redirect=yes` function traps. Each runs natively through a `redirect=no` row instead (spec M3a-D7), 25 overrides in all: x87 code that calls nothing but the CRT's `floor` (0x0017C61D) and `_ftol` (0x0017C3E8), with no `fs:` access.

| Address | Library | Why native |
|---|---|---|
| 0x00182C97 | XGRAPHC | x87 only; calls nothing but `floor` and `_ftol`; no `fs:` |
| 0x00182FE5 | XGRAPHC | x87 only; calls nothing but `floor` and `_ftol`; no `fs:` |
| 0x001830C1 | XGRAPHC | x87 only; calls nothing but `floor` and `_ftol`; no `fs:` |
| 0x001831D0 | XGRAPHC | x87 only; calls nothing but `floor` and `_ftol`; no `fs:` |
| 0x0018321E | XGRAPHC | x87 only; calls nothing but `floor` and `_ftol`; no `fs:` |
| 0x001836C6 | XGRAPHC | x87 only; calls nothing but `floor` and `_ftol`; no `fs:` |
| 0x00183E10 | XGRAPHC | x87 only; calls nothing but `floor` and `_ftol`; no `fs:` |

The shader create/delete functions (0x0018FF90, 0x00190380, 0x00199B70, 0x00199BC0) and D3DDevice_CreateIndexBuffer (0x00199720) are also NATIVE-SAFE but are not overridden: `xd3d8` replaces them so one library owns every shader handle and every resource's memory (survey recommendation).

Calling conventions: all 142 replaced functions (92 D3D8 and 50 DSOUND, the rest of the surface the game calls) now carry their convention in `xdk.csv`: `stdcall`, except D3DDevice_SetRenderState_Simple (0x0018E930), which is `fastcall` (ECX = NV2A method, EDX = value, no stack arguments). Three extra `xdk.csv` rows changed from `unknown` to `stdcall`: D3D_CreateStandAloneSurface (0x0018E800), Get2DSurfaceDesc (0x00192F50) and Lock3DSurface (0x001932E0). They are the jump targets of the replaced tail-JMP thunks D3DDevice_CreateImageSurface (0x0018CC50), Get2DSurfaceDesc (0x0018E5D0) and D3DVolumeTexture_LockBox (0x0018E660), and Ghidra shares the convention between a thunk and its target.

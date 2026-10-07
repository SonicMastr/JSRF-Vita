# M14: where the libraries treat guest addresses as host pointers

An inventory made read-only on 2026-10-07 (line numbers are those of `main` at the M13 merge, bc7d779). Spec M14 (`docs/superpowers/specs/2026-10-07-m14-native-runtime-design.md`) changes every site it lists.

## Summary
1. Size: xkrnl 8594 lines, xd3d8 5349, xdsound 1881, xapi 661; xmem 86; the four test folders 12356.
2. None of the four libraries links xmem; only game/ does. xd3d8 has its own identity converter libs/xd3d8/src/guest_ptr.h:13-25 (aborts >= 2 GB).
3. xkrnl structures use real C++ pointer fields (T*, PVOID, HANDLE, ULONG_PTR, SIZE_T); static_asserts only where pointers are 32-bit (xbox_types.h:10-14, 321-364). On x64 wrong layout; on ARM32 layout holds but values would be host values.
4. xd3d8 and xapi already keep their Xbox structures as 32-bit DWORD addresses. xdsound DSBUFFERDESC has real pointers, size assert only on x86 (dsound_types.h:45-53).
5. Worst x64 problem: ~35 out-parameters typed as native pointers (HANDLE*, PVOID*, SIZE_T*, void**, T**, BYTE**) write 8 bytes into 4-byte guest slots.
6. Entry points: 89 kernel (87 off x86), 70/87 with pointer params + 5 returning a pointer; xd3d8 92 (43 + 3 shader-handle); xdsound 50 (48); xapi 12 (11).
7. Guest code called via call_guest at 7 places (entry, thread routines, DPCs, user APCs, ReadFileEx completion, vblank callback, SetLastError), each with a direct-call fallback. call_guest_regs not used in libs.
8. Host bookkeeping keyed by host pointers (arena maps, handle table, thread lookup, timer/DPC queues, texture cache, mixer voices). LowPool already offset-based; xd3d8 shadows/default-state tables already base-relative.
9. Host C++ objects live inside guest memory (pool): ThreadContext, FileObject, LinkObject, shader records, DirectSound, Buffer. KTIMER/KDPC also in host memory (xd3d8 vblank, xdsound mix clock) -> one type serves both.
10. Tests build guest structures on host stack/globals/std::vector; kernel-made memory from the test kernel's own 96 MB arena; nothing sets a base.

## 1. Xbox structures with pointer fields
### xkrnl xbox_types.h (ULONG_PTR/SIZE_T = uintptr_t :27-28, HANDLE/PVOID = void* :34-35)
- :66-67 LIST_ENTRY.Flink/Blink; :74 STRING.Buffer; :81 OBJECT_ATTRIBUTES.RootDirectory (HANDLE), :82 ObjectName
- :90 IO_STATUS_BLOCK.Information (ULONG_PTR); :95-99 routine pointer types (guest code)
- :110 DISPATCHER_HEADER.WaitListHead; :140-144 KDPC.DpcListEntry, DeferredRoutine, DeferredContext, SystemArgument1/2
- :150-151 KTIMER.TimerListEntry, Dpc; :160 RTL_CRITICAL_SECTION.OwningThread (host KTHREAD pointer written)
- :182-189 XBE_SECTION_HEADER addresses already ULONG and asserted everywhere
- :205-210 OBJECT_TYPE 6 PVOID fields (never read); :218 OBJECT_HEADER.Type
- :226-229 MEMORY_BASIC_INFORMATION.BaseAddress, AllocationBase, RegionSize; :263-264 FILE_RENAME_INFORMATION.RootDirectory, FileName
- kpcr.h :11-17 KPCR StackBase/StackLimit/Self/SelfPcr/Prcb/CurrentThread, :23 KTHREAD TlsData; thread_context.h:41-46 TLS first dword; exports.cpp:26,:78 LaunchDataPage
### xd3d8 d3d_types.h: Data/Parent/pBits/pMemory/present-params are DWORDs already (:81-162); :174 D3DVBLANKCALLBACK host fn type. shadows.h:11-12 slots hold addresses.
### xdsound dsound_types.h:45-46 DSBUFFERDESC.lpwfxFormat, lpMixBins (pointers); size assert x86 only (:51-53).
### xapi xinput_types.h:56 hEvent, :69 DeviceType (uint32, asserted everywhere).

## 2. Host pointers written to guest memory / returned
xkrnl: ob.cpp:47 (header->Type), :69 (*out handle, 8B on x64; via NtCreateEvent ke_dispatcher.cpp:323, PsCreateSystemThreadEx ps_thread.cpp:174, open_object io_file.cpp:92, NtOpenSymbolicLinkObject io_namespace.cpp:201), :150 (*ReturnedObject = body); ke_dispatcher.cpp:98-99 WaitListHead self-links (from :322, thread_context.cpp:137, rtl_critical_section.cpp:42, ke_timer_dpc.cpp:289); ke_dispatcher.cpp:312, io_file.cpp:104, io_namespace.cpp:193 *Handle = nullptr; thread_context.cpp:24-26 addr32, :42-49 put32 KPCR/KTHREAD fields, :56 TLS; ps_thread.cpp:180 *ThreadId; rtl_critical_section.cpp:46,54,65,74 OwningThread; rtl.cpp:115 DestinationString->Buffer; ke_timer_dpc.cpp:19-20, 90, 173-174, 273-274, 290-291; mm.cpp:104-105, 122 (allocate_mm; MmAllocateContiguousMemory[Ex] :276,:280; MmAllocateSystemMemory :308), 187-188, 214, 233-234, 251-252, 256, 290 (MmGetPhysicalAddress); ex_pool.cpp:9; data_exports.cpp:42-50 -> kernel.cpp:318-320; io_file.cpp:122-123, 232-233 (iosb.Information); guest-call args ke_dispatcher.cpp:74, ke_timer_dpc.cpp:211-212, ps_thread.cpp:54,57, io_apc.cpp:26; kernel.cpp:324-325 committed_virtual_memory truncation; x86 stack_switch.cpp:414, 441-453, 486-487; stack_ranges.cpp:27.
xd3d8: device.cpp:83,109 (*ppDevice), 147,154,158; resources.cpp:93,206,223 & surfaces.cpp:44 (->Data), 94/160/166/179/193/207/224/247 (T**), 231, 245, 314 (*ppbData BYTE**); state.cpp:231, 251, 264; shaders.cpp:194-196, 232-234 (handles); vblank.cpp:81-84 D3DVBLANKDATA on the host stack.
xdsound: dsound.cpp:83, 133, 194; buffer_api.cpp:159-173 (Lock pointers).
xapi: input.cpp:190-197 (XInputOpen returns a pool pointer).

## 3. Guest addresses dereferenced directly (counts)
xkrnl ~118: mm.cpp ~22 (in_guest_range vs 0x80000000 at :153,195,222,241,324), ke_timer_dpc.cpp ~12, io_file.cpp ~11, rtl.cpp 9, ke_dispatcher.cpp 8 (:368 HANDLE array stride), rtl_critical_section.cpp 8, ps_thread.cpp 7 (:313,333,338 threads.find by guest PVOID), io_raw 6, io_info 6, io_namespace 5, ob 4, io_apc 4, xc_sha1 4, ex_settings 3, ex_pool 2, xe_section 2, av 2, ke_time 2, io_directory 2, x86/rtl_seh 2.
xd3d8 ~66: resources ~14, state 13, shaders 11, device 8, targets 6, draws 6, surfaces 5, draw_recorder 4, texture_cache 1, present 1, vblank 1; guest_ptr.h:24 identity helper.
xdsound ~23: dsound 13, buffer_api 7 (:138 b->data = pvBufferData), mixer 2, buffer 1.
xapi ~11: input 8 (:58 device_type compare), time 2, xpp 1.

## 4. Entry points
xkrnl implementations.cpp:9-114: 89 rows (RtlRaiseException 302, RtlUnwind 312 x86 only). 70/87 pointer params; +5 return a pointer (ExAllocatePool[WithTag], MmAllocateContiguousMemory[Ex], MmAllocateSystemMemory); ~15 take HANDLE values; NtWaitForMultipleObjectsEx takes a HANDLE array. 10 data exports (pool).
xd3d8 replacements.cpp:19-121: 92 rows (91 stdcall + 1 fastcall), 43 with pointers; shader handles are addresses.
xdsound replacements.cpp:16-72: 50 stdcall, 48 take the object pointer.
xapi: input 9 (all pointers), xpp 2, time 1.

## 5. Calls into guest code (call_guest / direct)
kernel.cpp:178/:180 entry; ps_thread.cpp:55/:61 SystemRoutine, :58/:63 StartRoutine; ke_timer_dpc.cpp:213/:215 DPC (guest 0x0014B439, xd3d8 VblankSource::on_dpc, xdsound on_tick); ke_dispatcher.cpp:75/:77 user APC; io_apc.cpp:27/:30 ReadFileEx completion; x86/rtl_seh.cpp:22-28 ntdll; xd3d8 vblank.cpp:82/:84; xapi xpp.cpp:24/:27 SetLastError (0x00146429). call_guest treats guest_code_begin <= fn < guest_code_end as guest (stack_switch.cpp:493-495). stack_switch_none.cpp:45-53 aborts on call_guest off x86.

## 6. Host-only state
GuestArena (arena.h:107-112) uintptr_t maps; ArenaReservation (own 96 MB); LowPool offsets; ObjectManager handles_ vector<void*>, handles = (slot+1)*4; ThreadManager by_object_ map<const void* kthread>; ThreadContext placement-new'd in the pool (thread_context.cpp:112-114) with host pointers; Dispatcher waiters_; TimerQueue timers_ vector<KTIMER*>, dpcs_ deque<KDPC*>; RunToken BlockedWait; DataExports map<ordinal, void*>; FileObject/LinkObject (std::string etc.) in pool bodies; xd3d8 Device (token void*, D3DSurface*), StateBlock, TextureCache keyed by host header pointer, RenderTargets keyed by DWORD, shader handle sets of DWORD, shader records in the pool, Shadows base-relative, VblankSource KTIMER/KDPC in host memory; DrawRequest host pointers; xdsound DirectSound/Buffer pool objects (data uint8_t*), mix_engine g_buffers, g_timer/g_dpc host globals, Mixer index_ keyed by host pointer; xapi InputHandle in the pool, device type constants uint32, Services.set_last_error guest fn pointer.

## 7. Existing xmem-like helpers
xd3d8/src/guest_ptr.h (guest_address/guest_ptr, identity); xd3d8 Shadows/default_state base-relative; xkrnl LowPool offsets.

## 8. Tests
tests/xkrnl/kernel_fixture.h:23-36 kernel with its own arena; XString/XPath on the host stack (:73-100). xd3d8 d3d_fixture.h:58-93 (globals/tables in std::vector). xdsound descriptors on the stack with host &wfx. xapi test_xinput structures on the stack; :189 asserts handle < 0x80000000 (breaks under a base). No test sets an xmem base.

## 9. Most change
1 xbox_types.h + functions.h (all 87 export signatures; host vs guest KTIMER/KDPC). 2 mm.cpp + arena. 3 ke_timer_dpc, ke_dispatcher, rtl_critical_section. 4 thread_context, ps_thread, ob. 5 io_*. 6 xd3d8 resources/device/state/shaders/surfaces/targets/draws/guest_ptr.h; vblank D3DVBLANKDATA into guest memory. 7 xdsound dsound/buffer_api/dsound_types. 8 xapi input (+xpp, time). 9 x86/stack_switch.cpp, x86/rtl_seh.cpp and call_guest's contract need a native replacement.

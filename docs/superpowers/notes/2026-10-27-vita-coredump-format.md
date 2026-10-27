# The devkit's core dumps (2026-10-27)

What was learned while making a crash readable without the Neighborhood GUI (the user: "you are definitely able to read
core dumps yourself, you just need to actually use host0").

- The dump is always produced in Development Mode here: `psp2ctrl settings` (a hidden command of the shipped psp2ctrl,
  with `get-setting key`, `set-setting string|integer key value`, `settings-xml file`) shows
  `registry:/CONFIG/COREDUMP/force_dump_on_devmode` = 1 and `dump_level` = 1. `dest_hostpath` is empty, so the file goes to
  the memory card as `ux0:data/psp2core-<epoch>-<pid>-<program>.psp2dmp`, with `.tmp` while it is being written (the SDK's
  Developer Tools guide, "Core Dump"). Our harness rebooted the kit seconds after a death, which is why no JSRF dump was
  ever kept. `go-prof-m22.ps1` now waits for a dump that started after the run (`Wait-CoreDump`: the host folder
  `m22.out/crash/device-dumps`, or a new `psp2core-*` on the card, which it fetches and removes) before `reboot.ps1`.
- `set-setting` answers "The target is in an invalid power state" on this pair (psp2ctrl 3.60, SDK 3.650) whether the kit
  is on or off, so the host path (Neighborhood: Settings, Debug Settings, Core Dump, Host Path) is set in the GUI.
  `psp2ctrl off` drops the kit's USB link until its power button is pressed: never use it.
- The file is a gzip stream of an ET_CORE ELF32 ARM image. `psp2ctrl coredump file` refuses both the gzip and the ELF
  ("Invalid coredump file"); Visual Studio's debugger loads the `.psp2dmp`. `tools/vita/coredump.py` reads it directly:
  - PT_NOTE notes named COREFILE_INFO, SYSTEM_INFO, PROCESS_INFO (the program path as a string, the pid at offset 8),
    THREAD_INFO, THREAD_REG_INFO, STACK_INFO, MODULE_INFO, LIBRARY_INFO, the kernel objects, META_DATA_INFO.
  - A note's body is an 8-byte header (the note's kind, its version) and records that begin with their own size:
    THREAD_INFO records are 0xC8 bytes (size, thread id, then the name as a C string), THREAD_REG_INFO records 0x178
    (size, thread id, r0-r15, cpsr, then the VFP state; the `7f80dead`/`7ff8dead` pattern is an unwritten register).
  - PT_LOAD segments hold the process memory (947 segments, 323 MB in the sample); the MODULE_INFO segment table is
    not decoded, so code addresses are resolved through `--symbols` (`arm-vita-eabi-nm -C -S` of the arm's ELF) and
    `--base` (the load address minus the ELF's link address), and "unmapped" names an address no segment holds.

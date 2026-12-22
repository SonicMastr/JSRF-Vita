// Where each of the port's threads runs: the CPU mask and priority by role (survey section 2.3, four cores).
#pragma once

namespace jet2 {

enum class Role {
    Game,
    Render,
    DisplayQueue,
    Mixer,
    VBlank,
    AdxVsync0,
    AdxVsync1,
    AdxSafe,
    AdxIdle,
    Watchdog,
    FileStream,
    IoWorker,
    Worker,
    Graffiti,
    LogWriter,
    Unknown,
    Count
};

}  // namespace jet2

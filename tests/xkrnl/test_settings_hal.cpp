#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <cstring>
#include <thread>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

TEST_CASE("ExQueryNonVolatileSetting answers the console settings a retail NTSC-U Xbox would (spec M2 §4.6)") {
    KernelFixture f;
    ULONG type = 0, value = 0, size = 0;
    REQUIRE(ExQueryNonVolatileSetting(0x07 /* XC_LANGUAGE */, g(&type), g(&value), sizeof value, g(&size)) == STATUS_SUCCESS);
    CHECK(type == 4);   // REG_DWORD
    CHECK(size == 4);
    CHECK(value == 1);  // English
    REQUIRE(ExQueryNonVolatileSetting(0x08 /* XC_VIDEO_FLAGS */, g(&type), g(&value), sizeof value, g(&size)) == STATUS_SUCCESS);
    CHECK(value == 0x00080000);   // 480p allowed, widescreen off
    REQUIRE(ExQueryNonVolatileSetting(0x103 /* XC_FACTORY_AV_REGION */, g(&type), g(&value), sizeof value, g(&size)) ==
            STATUS_SUCCESS);
    CHECK(value == 0x00400100);   // NTSC-M
    REQUIRE(ExQueryNonVolatileSetting(0x0A /* XC_PARENTAL_CONTROL_GAMES */, g(&type), g(&value), sizeof value, g(&size)) ==
            STATUS_SUCCESS);
    CHECK(value == 0);            // no parental control
    uint16_t small = 0;
    CHECK(ExQueryNonVolatileSetting(0x07, g(&type), g(&small), sizeof small, g(&size)) == STATUS_BUFFER_TOO_SMALL);
    CHECK(size == 4);
    CHECK(ExQueryNonVolatileSetting(0x55, g(&type), g(&value), sizeof value, g(&size)) == STATUS_OBJECT_NAME_NOT_FOUND);
}

TEST_CASE("ExQueryNonVolatileSetting accepts a null ResultLength, as XapiInitProcess passes it") {
    // The XAPI wrapper at 0x001473BC pushes 0 for ResultLength (Ghidra, default.xbe).
    KernelFixture f;
    ULONG type = 0, value = 99;
    REQUIRE(ExQueryNonVolatileSetting(0x0A, g(&type), g(&value), sizeof value, nullptr) == STATUS_SUCCESS);
    CHECK(value == 0);
}

TEST_CASE("HalInitiateShutdown raises the process-exit signal (spec M2 §3.1)") {
    KernelFixture f;
    CHECK(HalIsResetOrShutdownPending() == FALSE);
    HalInitiateShutdown();
    CHECK(f.kernel->wait_for_exit() == ExitReason::Shutdown);
}

TEST_CASE("HalReturnToFirmware raises the exit signal and never returns") {
    KernelFixture f;
    // The calling thread blocks for good, so it runs on a detached thread that dies with the test process. It must
    // be a plain std::thread: ~Kernel waits for guest threads, so a PsCreateSystemThread thread parked here would
    // hang the fixture's teardown.
    std::thread([] { HalReturnToFirmware(2 /* HalQuickRebootRoutine */); }).detach();
    CHECK(f.kernel->wait_for_exit() == ExitReason::ReturnToFirmware);
}

TEST_CASE("hardware data exports have retail values") {
    KernelFixture f;
    uint32_t smc_video_mode = 0;
    std::memcpy(&smc_video_mode, f.kernel->data_export(356), 4);
    CHECK(smc_video_mode == 1);   // HDTV AV pack
    XBOX_HARDWARE_INFO info{};
    std::memcpy(&info, f.kernel->data_export(322), sizeof info);
    CHECK(info.GpuRevision == 0xA2);
    CHECK(info.McpRevision == 0xD3);
    uint8_t zero_key[16] = {};
    CHECK(std::memcmp(f.kernel->data_export(323), zero_key, 16) == 0);   // XboxHDKey
    uint32_t launch_data_page = 1;
    std::memcpy(&launch_data_page, f.kernel->data_export(164), 4);
    CHECK(launch_data_page == 0);   // not launched by another title
}

TEST_CASE("HalRegisterShutdownNotification stores and removes registrations") {
    KernelFixture f;
    detail::KernelState& k = detail::state();
    // HAL_SHUTDOWN_REGISTRATION: routine, priority, list entry; the kernel keeps their guest addresses.
    const PVOID registration = test_support::GuestBlock::addr(f.block.bytes(16));
    const PVOID other = test_support::GuestBlock::addr(f.block.bytes(16));
    CHECK(k.shutdown_registrations.empty());

    HalRegisterShutdownNotification(registration, TRUE);
    REQUIRE(k.shutdown_registrations.size() == 1);
    CHECK(k.shutdown_registrations[0] == registration);

    HalRegisterShutdownNotification(other, TRUE);
    REQUIRE(k.shutdown_registrations.size() == 2);
    CHECK(k.shutdown_registrations[1] == other);

    HalRegisterShutdownNotification(registration, FALSE);
    REQUIRE(k.shutdown_registrations.size() == 1);
    CHECK(k.shutdown_registrations[0] == other);   // only the named registration went

    HalRegisterShutdownNotification(registration, FALSE);   // an unknown pointer changes nothing
    CHECK(k.shutdown_registrations.size() == 1);
    HalRegisterShutdownNotification(other, FALSE);
    CHECK(k.shutdown_registrations.empty());
}

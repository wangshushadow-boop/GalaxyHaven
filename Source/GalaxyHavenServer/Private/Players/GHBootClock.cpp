#include "Players/GHBootClock.h"
#include "Misc/Guid.h"
#if PLATFORM_LINUX
#include <cstdio>
#include <time.h>
#elif PLATFORM_WINDOWS
#include "HAL/PlatformProcess.h"
#include "Windows/WindowsHWrapper.h"
#endif

namespace GH::Time
{
    static FGuid ReadBootId()
    {
#if PLATFORM_LINUX
        // procfs 文件标称长度为零，按实际内容读取内核的启动 UUID。
        auto* File = std::fopen("/proc/sys/kernel/random/boot_id", "r");
        if (!File) return {};
        char Text[37]{};
        const auto Count = std::fread(Text, 1, 36, File);
        std::fclose(File);
        FGuid Id;
        if (Count != 36 || !FGuid::ParseExact(UTF8_TO_TCHAR(Text), EGuidFormats::DigitsWithHyphens, Id)) return {};
        return Id;
#elif PLATFORM_WINDOWS
        // SystemBootEnvironmentInformation 的首字段为本次启动的 GUID。接口不可用时不推测启动时间。
        const auto Module = ::GetModuleHandleW(L"ntdll.dll");
        if (!Module) return {};
        using FQuery = long (WINAPI*)(int, void*, unsigned long, unsigned long*);
        const auto Query = reinterpret_cast<FQuery>(FPlatformProcess::GetDllExport(Module, TEXT("NtQuerySystemInformation")));
        struct { FGuid BootId; uint32 FirmwareType; uint64 Flags; } Info{};
        unsigned long Length = 0;
        if (!Query || Query(90, &Info, sizeof(Info), &Length) != 0 || Length != sizeof(Info)) return {};
        return Info.BootId;
#else
        return {};
#endif
    }

    FBootClock ReadBootClock()
    {
        static const FGuid Boot = ReadBootId();
#if PLATFORM_LINUX
        timespec Tick{};
        if (::clock_gettime(CLOCK_BOOTTIME, &Tick) != 0) return {Boot, -1};
        return {Boot, int64(Tick.tv_sec) * 1000 + Tick.tv_nsec / 1000000};
#elif PLATFORM_WINDOWS
        return {Boot, int64(::GetTickCount64())};
#else
        return {Boot, -1};
#endif
    }
}

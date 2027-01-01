#pragma once

#include "Home/GHHome.h"

struct FGHCharacterRecord;

namespace GH::Home
{
    // 单星完整快照共用预算，包含地形改动、碎岩、建筑分包和设施。
    inline constexpr int32 MaxWorldBytes = 64 * 1024 * 1024;
    constexpr bool ValidWorldSize(int64 Size) { return Size > 0 && Size <= MaxWorldBytes; }

    // 产权随银河和星位持久保存。引用稳定角色名，不把本次登录槽位写入档案。
    struct FDeed
    {
        FString Id, Owner, Guest, TemplateId, Gate;
        EGHHomeAccess Access = EGHHomeAccess::None;
        int64 Until = 0;
        int64 Revision = 0;

        bool bFrozen = false; // 整机中断后无法确认租期，只能等到期或主动退租。
        bool bSealed = false;
        bool bSealPending = false; // 到期写入失败时继续拒绝访问，等待重试。

        void Seal();
        bool Expired(int64 Now) const { return bSealed || bSealPending || (Until && Until <= Now); }
        bool Allows(const FString& Name, EGHHomeRight Right, int64 Now) const;
    };

    struct FRegistry
    {
        TArray<FString> Names;
        TArray<FDeed> Sites;
        const FDeed* Find(const FString& Id) const
        {
            return Sites.FindByPredicate([&](const auto& Site){ return Site.Id == Id; });
        }
        void Advance(int64 Now);
        GALAXYHAVENGAMEPLAY_API bool CanEnter(int32 Slot, const FString& Id) const;
    private:
        int64 LastCheck = -1;
    };

    // 签约把初始世界、产权与扣款一次提交。其后只有改动世界才需要再次写入快照。
    GALAXYHAVENGAMEPLAY_API bool CaptureWorld(UWorld& World, TArray<uint8>& Out);
    struct FCommit
    {
        const FDeed& Site;
        const TArray<uint8>* World = nullptr;
        bool bAcquire = false;
    };

    DECLARE_DELEGATE_RetVal_OneParam(bool, FSeal, const FDeed&);
    DECLARE_DELEGATE_RetVal_TwoParams(bool, FLoadRegistry, uint32, FRegistry&);
    DECLARE_DELEGATE_RetVal_ThreeParams(bool, FLoadWorld, uint32, const FDeed&, TArray<uint8>&);
    DECLARE_DELEGATE_RetVal_FourParams(bool, FSave, uint32, int32, FGHCharacterRecord&, const FCommit&);
    extern GALAXYHAVENGAMEPLAY_API FSeal Seal;
    extern GALAXYHAVENGAMEPLAY_API FLoadRegistry LoadRegistry;
    extern GALAXYHAVENGAMEPLAY_API FLoadWorld LoadWorld;
    extern GALAXYHAVENGAMEPLAY_API FSave Save;
}

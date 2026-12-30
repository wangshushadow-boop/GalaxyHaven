#pragma once

#include "Home/GHHome.h"

struct FGHCharacterRecord;

namespace GH::Home
{
    // 产权随银河和星位持久保存。引用稳定角色名，不把本次登录槽位写入档案。
    struct FDeed
    {
        FString Id, Owner, Guest, TemplateId;
        EGHHomeAccess Access = EGHHomeAccess::None;
        int64 Until = 0;
        int64 Revision = 0;

        bool Expired(int64 Now) const { return Until != 0 && Until <= Now; }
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
        bool CanEnter(int32 Slot, const FString& Id) const;
    };

    // 签约把初始世界、产权与扣款一次提交。其后只有改动世界才需要再次写入快照。
    struct FCommit
    {
        const FDeed& Site;
        const TArray<uint8>* World = nullptr;
        bool bAcquire = false;
    };

    DECLARE_DELEGATE_RetVal_TwoParams(bool, FLoadRegistry, uint32, FRegistry&);
    DECLARE_DELEGATE_RetVal_ThreeParams(bool, FLoadWorld, uint32, const FDeed&, TArray<uint8>&);
    DECLARE_DELEGATE_RetVal_FourParams(bool, FSave, uint32, int32, FGHCharacterRecord&, const FCommit&);
    extern GALAXYHAVENGAMEPLAY_API FLoadRegistry LoadRegistry;
    extern GALAXYHAVENGAMEPLAY_API FLoadWorld LoadWorld;
    extern GALAXYHAVENGAMEPLAY_API FSave Save;
}

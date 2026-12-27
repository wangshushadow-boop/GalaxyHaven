#pragma once

#include "Planet/GHPlanetCharacter.h"
#include "UnrealClient.h"

namespace GH::PoseTests
{
    // 角色可见时另一端的自动化不一定已启动。用现有换装复制完成往返，再从空手开始。
    struct FReadyPair
    {
        bool bSent = false;
        bool bReady = false;
        bool Ready(AGHPlanetCharacter& Local, const AGHPlanetCharacter& Peer, bool bLeader)
        {
            if (bReady) return true;
            if (!bSent)
            {
                if (!bLeader && Peer.HeldItem() != EGHHeldItem::Drill) return false;
                Local.Hands().EquipEntry(GH::Pack::EEntry::Tunnel);
                bSent = Local.HeldItem() == EGHHeldItem::Drill;
                return false;
            }
            if (Peer.HeldItem() != (bLeader ? EGHHeldItem::Drill : EGHHeldItem::Empty)) return false;
            Local.Hands().EquipEntry(GH::Pack::EEntry::Empty);
            bReady = Local.HeldItem() == EGHHeldItem::Empty;
            return bReady;
        }
    };

    inline void CaptureFrame(const TCHAR* Action, bool bShowUI = false)
    {
        FString Prefix;
        if (FParse::Value(FCommandLine::Get(),TEXT("GHPoseFrames="),Prefix) && !FScreenshotRequest::IsScreenshotRequested())
            FScreenshotRequest::RequestScreenshot(Prefix + TEXT("-") + Action + TEXT(".png"),bShowUI,false);
    }
}

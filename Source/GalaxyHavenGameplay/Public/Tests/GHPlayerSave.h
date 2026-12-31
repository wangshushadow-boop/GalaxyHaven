#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Facility/GHFieldStation.h"
#include "Misc/CommandLine.h"
#include "Planet/GHGroundTransfer.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHCharacterRecord.h"

namespace GH::PlayerTests
{
    inline bool HasIsolatedSave()
    {
        FString Save;
        FGuid Id;
        return FParse::Value(FCommandLine::Get(), TEXT("GHSaveTest="), Save) &&
            FGuid::ParseExact(Save, EGuidFormats::Digits, Id) &&
            FGHCharacterRecord::Read.IsBound() && FGHCharacterRecord::Write.IsBound();
    }

    inline bool ReachStation(AGHPlanetCharacter& Pawn, const AGHFieldStation& Station)
    {
        if (Station.InReach(Pawn)) return true;
        auto Anchor = Station.GetActorTransform();
        // 服务站左侧是工人的作业位，让玩家从另一侧进入。
        Anchor.AddToTranslation(Station.GetActorRightVector() * (Station.Site() == EGHStationSite::Service ? 140. : -140.));
        Planet::TransferToGround(Pawn, Anchor, true);
        return false;
    }
}
#endif

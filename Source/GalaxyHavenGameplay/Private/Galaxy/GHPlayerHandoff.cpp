#include "Galaxy/GHPlayerHandoff.h"
#include "Galaxy/GHGalaxyHost.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHPlanetLanding.h"
#include "Engine/World.h"
#include "Players/GHCharacterRecord.h"

FGHPlayerHandoff::FArrival FGHPlayerHandoff::CommitLanding;
FGHPlayerHandoff::FLand FGHPlayerHandoff::Land;

bool FGHPlayerHandoff::CanCommit() const
{
    return PC.Landing && PC.Landing->CanCommit();
}

bool FGHPlayerHandoff::Leave()
{
    if (SlotId == INDEX_NONE || !PC.GetWorld() || !PC.GetWorld()->GetAuthGameMode<AGHInventoryGameMode>()) return true;
    auto* Host = FGHGalaxyHost::For(*PC.GetWorld());
    auto* Slot = Host ? Host->Players.Find(SlotId) : nullptr;
    if (!Slot || Slot->Online.Get(true) != &PC) return true;
    FWorldDelegates::OnWorldPostActorTick.RemoveAll(&PC);
    const bool bSaved = PC.SaveCharacter(true);
    SlotId = INDEX_NONE;
    PC.Landing->Stop();
    // 准备中断时原星快照仍有效，只有提交过的会话才需写回。
    if (PC.Session->IsBound())
    {
        auto& Data = Slot->Offline.Emplace();
        PC.Session->ReleasePlayer(Data.Session);
        PC.Inventory->ReleasePlayer(Data.Inventory);
    }
    Slot->Online.Reset();
    // 写入失败的内存候选不能用于下次登录。重读上次完整提交，避免重复扣货或发奖。
    if (!bSaved)
    {
        FGHCharacterRecord::FinalSaveFailed.ExecuteIfBound();
        *Slot = {};
    }
    // 最后离开的可能是尚未绑定会话的乘客，其 Current 仍指向出发星。
    if (const auto* State = PC.GetWorld()->GetGameState<AGHGalaxyGameState>())
    {
        const auto& Planet = State->GetChart().Generation.PlanetId;
        if (Host->FailedHomes.Contains(Planet)) Host->Retire(Planet);
    }
    return bSaved;
}

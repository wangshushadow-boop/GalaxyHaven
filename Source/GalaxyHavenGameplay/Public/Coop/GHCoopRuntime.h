#pragma once

#include "Coop/GHCoopComponent.h"

struct FGHGalaxyHost;
struct FGHPlayerSlot;
class AGHInventoryPlayerController;

namespace GH::Coop
{
    // 所有入口先结算到期。战斗合并本次击败后再写贡献，定时器和玩家操作还要补写待提交贡献。
    GALAXYHAVENGAMEPLAY_API FGHCoopState* ReadCurrent(FGHGalaxyHost& Host, EGHCoopTopic Topic, FContext& C);
    GALAXYHAVENGAMEPLAY_API FGHCoopState* Synchronize(FGHGalaxyHost& Host, EGHCoopTopic Topic, FContext& C);
    GALAXYHAVENGAMEPLAY_API bool FlushRescue(FGHGalaxyHost& Host, FGHCoopState& Live, int64 Now);
    GALAXYHAVENGAMEPLAY_API bool Commit(FGHGalaxyHost& Host, EGHCoopTopic Topic, FGHCoopState& Live, FGHCoopState& Next,
        int32 Id, const FContext& C, const FEffect& Effect = {}, FGHCharacterRecord* Record = nullptr);
    GALAXYHAVENGAMEPLAY_API const FGHPlayerSlot* Identify(const FGHGalaxyHost& Host, const AGHInventoryPlayerController& PC, FContext& C);
    GALAXYHAVENGAMEPLAY_API FString Apply(EGHCoopTopic Topic, FGHCoopState& State, const FContext& C, FEffect& Effect);
    GALAXYHAVENGAMEPLAY_API FGHCoopState SnapshotFor(EGHCoopTopic Topic, const FGHCoopState& Live, const FContext& C);
}

#pragma once

#include "Coop/GHCoopComponent.h"

struct FGHGalaxyHost;

namespace GH::Coop
{
    // 所有入口先结算到期。战斗合并本次击败后再写贡献，定时器和玩家操作还要补写待提交贡献。
    FGHCoopState* ReadCurrent(FGHGalaxyHost& Host, EGHCoopTopic Topic, FContext& C);
    FGHCoopState* Synchronize(FGHGalaxyHost& Host, EGHCoopTopic Topic, FContext& C);
    bool FlushRescue(FGHGalaxyHost& Host, FGHCoopState& Live, int64 Now);
    bool Commit(FGHGalaxyHost& Host, EGHCoopTopic Topic, FGHCoopState& Live, FGHCoopState& Next,
        int32 Id, const FContext& C, const FEffect& Effect = {}, FGHCharacterRecord* Record = nullptr);
}

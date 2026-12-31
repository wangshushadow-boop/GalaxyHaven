#pragma once

#include "Coop/GHCoopComponent.h"

struct FGHGalaxyHost;

namespace GH::Coop
{
    // 命中时只读当前事件。定时器和玩家操作在读取后还需结算到期状态和待提交贡献。
    FGHCoopState* Load(FGHGalaxyHost& Host, EGHCoopTopic Topic, FContext& C);
    FGHCoopState* Synchronize(FGHGalaxyHost& Host, EGHCoopTopic Topic, FContext& C);
    bool FlushRescue(FGHGalaxyHost& Host, FGHCoopState& Live, int64 Now);
    bool Commit(FGHGalaxyHost& Host, EGHCoopTopic Topic, FGHCoopState& Live, FGHCoopState& Next,
        int32 Id, const FContext& C, const FEffect& Effect = {}, FGHCharacterRecord* Record = nullptr);
}

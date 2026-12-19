#pragma once

#include "CoreMinimal.h"

namespace GH::Rewards
{
    constexpr uint64 MakeDrawId(int32 Encounter, int32 PlayerId)
    {
        return (uint64(uint32(Encounter)) << 32) | uint32(PlayerId);
    }

    // 调用方保证 DrawId 在会话内唯一。不同用途使用不同编号。
    TOptional<uint32> Ticket(uint64 Seed, uint64 DrawId, uint32 Purpose, uint32 Weight);
}

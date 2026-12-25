#pragma once

#include "CoreMinimal.h"

namespace GH::Building
{
    // 一条外接边。编号只在本设计内有效，端口 1 是瞄准的基准，位置相对其顶面中心。
    struct FAssemblySocket
    {
        int32 Member = 0;
        int32 Port = 0;
        int32 Endpoint = 0; // 对应成员的接点序号，0 是主接点。
        FIntVector TopCm = FIntVector::ZeroValue;

        bool operator==(const FAssemblySocket&) const = default;
    };
}

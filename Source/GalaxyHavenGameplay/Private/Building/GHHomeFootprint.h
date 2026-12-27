#pragma once

#include "CoreMinimal.h"

class UWorld;

namespace GH::Building
{
    // 仅在候选地表碰撞就绪后调用。空地中心相对星心，单位米。
    bool CheckHomeFootprint(const UWorld& World, FVector SiteM);
}

#pragma once

#include "CoreMinimal.h"

namespace GH::Home
{
    // 只归档物件和支撑。工单及箱内物资归主人角色，无须访客上线时加载主人的存档。
    bool SerializeFixtures(UWorld& World, FArchive& Archive);
    void FixtureChanged(UWorld& World);
}

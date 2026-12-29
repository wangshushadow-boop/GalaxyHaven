#pragma once

#include "CollisionQueryParams.h"
#include "Interaction/GHSite.h"

class AGHPlanetCharacter;
class AGHGalaxyGameState;
class AGHHomeScene;

namespace GH::Interaction
{
    // 工具决定射程、投影与吸附。选位共用首击、区域就绪和角色视线复核。
    struct FSiteRay
    {
        FSiteRay(const AGHPlanetCharacter& Pawn, FVector Eye, FVector Aim, FHitResult& Hit, bool bComplex = true);
        bool Cast(double Length);
        ESiteResult Check(const FSiteArea& Area, double Margin = 1., bool bDistant = false);
        ESiteResult CheckBody() const;

        const AGHPlanetCharacter& Pawn;
        const AGHGalaxyGameState* State;
        AGHHomeScene* Scene;
        const FVector Eye;
        FVector Aim, Limit;
        FHitResult& Hit;
        FCollisionQueryParams Query;
        double Length = 0.;
        bool bSightReady = false;
    };
}

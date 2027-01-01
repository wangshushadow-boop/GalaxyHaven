#pragma once

#include "Planet/GHTerrainToolComponent.h"

class FGHTerrainAuthority
{
public:
    static FGHTerrainReply Decide(UGHTerrainToolComponent& Tool, const FGHActionEpoch& Epoch, const FGHTerrainRequest& Request);
    static void Handle(UGHTerrainToolComponent& Tool, const FGHActionEpoch& Epoch, const FGHTerrainRequest& Request, int32 Operation);
    static bool EditTerrain(UGHTerrainToolComponent& Tool, GH::Planet::FTerrainBrush Brush,
        FVector Eye, FVector Aim, const FVector* ExpectedHit, FText& Feedback);
private:
    static bool DrillObject(UGHTerrainToolComponent& Tool, const FGHActionEpoch& Epoch, const FHitResult& Hit,
        const FGHTerrainRequest& Request, const GH::Planet::FTerrainBrush& Brush, FText& Feedback);
};

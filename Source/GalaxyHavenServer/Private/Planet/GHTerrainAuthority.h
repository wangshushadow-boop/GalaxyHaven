#pragma once

#include "Planet/GHTerrainToolComponent.h"

struct FGHSiteEdit;

class FGHTerrainAuthority
{
public:
    static FGHTerrainReply Decide(const FGHActorAuthority& Author, const FGHTerrainRequest& Request);
    static bool EditTerrain(const FGHActorAuthority& Author, GH::Planet::FTerrainBrush Brush,
        FVector Eye, FVector Aim, const FVector* ExpectedHit, FText& Feedback);
private:
    static bool DrillObject(UGHTerrainToolComponent& Tool, const FGHSiteEdit& Edit, const FHitResult& Hit,
        const FGHTerrainRequest& Request, const GH::Planet::FTerrainBrush& Brush, FText& Feedback);
};

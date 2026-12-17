#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "Planet/GHHomeTerrain.h"
#include "Building/GHHomeBuilding.h"
#include "GHPlanetCharacter.generated.h"

namespace GH::Planet
{
    enum class EBrushResult { Ready, Miss, TooFar, Overlap, Blocked };
}

// 角色移动使用 UE 厘米坐标。地表碰撞来自当前家园，重力方向只取决于球心。
UCLASS()
class GALAXYHAVENGAMEPLAY_API AGHPlanetCharacter : public ACharacter
{
    GENERATED_BODY()

public:
    AGHPlanetCharacter();
    static AGHPlanetCharacter* Land(APlayerController& Player, FVector Origin, double RadiusCm);
    void SetSprinting(bool bSprint);
    GH::Planet::EBrushResult TraceBrush(GH::Planet::ETool Tool, FVector Eye, FVector Aim, FHitResult& Hit) const;
    TArray<FIntVector> EditTerrain(GH::Planet::ETool Tool, FVector Eye, FVector Aim);
    GH::Building::EPlacement Build(FVector Eye, FVector Aim, GH::Building::EPart Part, int32 Turns,
        GH::Building::FPiece& Plan, bool bCommit);
    GH::Building::EPlacement Dismantle(FVector Eye, FVector Aim, GH::Building::FPiece& Plan, bool bCommit);
    virtual void Tick(float DeltaSeconds) override;

private:
    GH::Planet::EBrushResult TraceSite(FVector Eye, FVector Aim, FHitResult& Hit) const;
    FVector Center = FVector::ZeroVector;
};

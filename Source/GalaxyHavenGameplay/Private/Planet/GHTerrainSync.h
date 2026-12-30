#pragma once

#include "CoreMinimal.h"
#include "Inventory/GHMaterials.h"
#include "GHTerrainSync.generated.h"

class UGHPlanetInstance;

namespace GH::Planet
{
    // 代次只跟随块集合变化。刚体可在两次世界编辑之间移入或移出同一范围。
    struct FCoverage
    {
        uint32 Generation = 0;
        TSet<FIntVector> Keys;
        TSet<int32> Groups;
        TArray<uint32> Rocks;

        bool SameActors(const FCoverage& Other) const;
        bool RocksReady(const UWorld& World) const;
    };
}

USTRUCT()
struct FGHTerrainSample
{
    GENERATED_BODY()

    UPROPERTY() FIntVector Point = FIntVector::ZeroValue;
    UPROPERTY() float Density = 0;
    UPROPERTY() uint8 FillMaterial = GH::Inventory::ResourceCount;

    bool Valid() const
    {
        using namespace GH::Inventory;
        return FMath::IsFinite(Density) && FVector(Point).GetAbsMax() <= 1.e6 + 32. &&
            (FillMaterial == ResourceCount || (Density < 0 && (FillMaterial == Soil || FillMaterial == Stone)));
    }
};

// 范围差量、树号和样本共用分页预算，空块也要发送进入和释放记录。
USTRUCT()
struct FGHTerrainPage
{
    GENERATED_BODY()

    UPROPERTY() int32 Base = INDEX_NONE;
    UPROPERTY() int32 Revision = INDEX_NONE;
    UPROPERTY() int32 Building = 0;
    UPROPERTY() uint32 Generation = 0;
    UPROPERTY() int32 Offset = 0;
    UPROPERTY() int32 Total = 0;
    UPROPERTY() TArray<FIntVector> Added;
    UPROPERTY() TArray<FIntVector> Released;
    UPROPERTY() TArray<FIntVector> Replaced;
    UPROPERTY() TArray<FGHTerrainSample> Samples;
    UPROPERTY() TArray<int32> RemovedTrees;
    UPROPERTY() bool bActors = false;
    UPROPERTY() TArray<int32> Groups;
    UPROPERTY() TArray<uint32> Rocks;

    void Collect(const UGHPlanetInstance& Home, const GH::Planet::FCoverage& Previous,
        const GH::Planet::FCoverage& Target);
    int32 Num() const;
    FGHTerrainPage Slice(int32 Start) const;
};

namespace GH::Planet
{
    struct FTerrainUpdate;

    struct FTerrainInbox
    {
        int32 Base = INDEX_NONE;
        int32 Revision = INDEX_NONE;
        int32 Building = INDEX_NONE;
        int32 Total = 0;
        int32 Received = 0;
        FCoverage Target;
        TSharedPtr<FTerrainUpdate> Prepared;
        TArray<FIntVector> Added, Released, Replaced;
        TMap<FIntVector, float> Values;
        TMap<FIntVector, Inventory::EResource> Fills;
        TArray<int32> RemovedTrees;
        bool bActors = false;

        bool Append(const FGHTerrainPage& Page, int32 Current);
        bool Prepare(const UGHPlanetInstance& Home, const FCoverage& Previous);
    };
}

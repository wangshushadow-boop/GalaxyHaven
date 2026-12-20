#pragma once

#include "Engine/DataTable.h"
#include "Building/GHWallSurface.h"
#include "GHJourneyRows.generated.h"

struct FGHJourneyCatalog;
struct FGHWallCatalog;

// 可调数值列保留原文本，由业务层检查常量范围或该列允许的 F10 键。
USTRUCT()
struct FGHShopRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() int32 SortOrder = 0;
    UPROPERTY() FString Enabled;
    UPROPERTY() FString Kind;
    UPROPERTY() FString Station;
    UPROPERTY() FString Label;
    UPROPERTY() FString Item;
    UPROPERTY() FString Quantity;
    UPROPERTY() FString UnitPrice;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

USTRUCT()
struct FGHRecipeRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() int32 SortOrder = 0;
    UPROPERTY() FString Enabled;
    UPROPERTY() FString Kind;
    UPROPERTY() FString Station;
    UPROPERTY() FString Label;
    UPROPERTY() FString Product;
    UPROPERTY() FString Quantity;
    UPROPERTY() FString DurationMs;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

USTRUCT()
struct FGHFacilityRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() int32 SortOrder = 0;
    UPROPERTY() FString Enabled;
    UPROPERTY() FString Station;
    UPROPERTY() FString Label;
    UPROPERTY() FString Behavior;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

USTRUCT()
struct FGHWallMaterialRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() EGHWallSurface Surface = EGHWallSurface::Count;
    UPROPERTY() int32 MassKg = 0;
    UPROPERTY() int32 CapacityKN = 0;
    UPROPERTY() int32 MaxHP = 0;
    UPROPERTY() int32 BlastReduction = 0;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

USTRUCT()
struct FGHWallRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() FString Enabled;
    UPROPERTY() FString Behavior;
    UPROPERTY() FString Label;
    UPROPERTY() EGHWallSurface Surface = EGHWallSurface::Stone;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

// 三张明细表使用同一行结构，OwnerId 仅可引用各自的主表。
USTRUCT()
struct FGHMaterialCostRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() int32 OwnerId = 0;
    UPROPERTY() FString Material;
    UPROPERTY() FString Quantity;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

namespace GH::Journey
{
    struct FCatalogRows
    {
        TArray<FGHShopRow> Shops;
        TArray<FGHRecipeRow> Recipes;
        TArray<FGHMaterialCostRow> RecipeInputs;
        TArray<FGHFacilityRow> Facilities;
        TArray<FGHMaterialCostRow> FacilityCosts;
        FString Read();
    };

    FString BuildCatalog(const FCatalogRows& Rows, FGHJourneyCatalog& Out);
}

namespace GH::Building
{
    struct FWallRows
    {
        TArray<FGHWallRow> Walls;
        TArray<FGHWallMaterialRow> Materials;
        TArray<FGHMaterialCostRow> Costs;
        FString Read();
    };

    FString BuildWallCatalog(const FWallRows& Rows, FGHWallCatalog& Out, const UWorld* World = nullptr);
}

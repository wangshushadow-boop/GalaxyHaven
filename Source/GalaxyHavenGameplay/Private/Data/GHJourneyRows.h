#pragma once

#include "Engine/DataTable.h"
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
};

USTRUCT()
struct FGHWallRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = 0;
    UPROPERTY() FString Enabled;
    UPROPERTY() FString Behavior;
    UPROPERTY() FString Label;
};

// 三张明细表使用同一行结构，OwnerId 仅可引用各自的主表。
USTRUCT()
struct FGHMaterialCostRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() int32 OwnerId = 0;
    UPROPERTY() FString Material;
    UPROPERTY() FString Quantity;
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
        TArray<FGHMaterialCostRow> Costs;
        FString Read();
    };

    FString BuildWallCatalog(const FWallRows& Rows, FGHWallCatalog& Out, const UWorld* World = nullptr);
}

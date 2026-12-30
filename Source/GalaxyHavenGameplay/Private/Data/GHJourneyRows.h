#pragma once

#include "Engine/DataTable.h"
#include "GHJourneyRows.generated.h"

struct FGHOffers;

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
    UPROPERTY() FString PlanetId;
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
    UPROPERTY() int32 RequiredQuest = 0;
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
struct FGHMaterialCostRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() int32 OwnerId = 0;
    UPROPERTY() FString Material;
    UPROPERTY() FString Quantity;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

namespace GH::Offers
{
    struct FCatalogRows
    {
        TArray<FGHShopRow> Shops;
        TArray<FGHRecipeRow> Recipes;
        TArray<FGHMaterialCostRow> RecipeInputs;
        TArray<FGHFacilityRow> Facilities;
        TArray<FGHMaterialCostRow> FacilityCosts;
        FString ShopError, RecipeError, FacilityError;
        FString Read();
    };

    FString BuildCatalog(const FCatalogRows& Rows, FGHOffers& Out);
}

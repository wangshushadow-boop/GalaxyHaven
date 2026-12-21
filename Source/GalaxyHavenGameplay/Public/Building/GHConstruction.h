#pragma once

#include "Building/GHBuildRequest.h"
#include "Inventory/GHMaterials.h"

struct FGHWallCatalog;

namespace GH::Building
{
    namespace Construction
    {
        inline constexpr int32 MaxSide = 8;
        inline constexpr int32 MaxPieces = 128;

        // 拖动产生的序列和预制组合都必须能由所选构件展开。
        inline bool AcceptsRecipe(EGHBuildRecipe Recipe, EPart Kind)
        {
            switch (Recipe)
            {
            case EGHBuildRecipe::Line:
                return Kind == EPart::Foundation || Kind == EPart::Deck || Kind == EPart::Wall ||
                    Kind == EPart::Post || Kind == EPart::Beam;
            case EGHBuildRecipe::Rectangle:
                return Kind == EPart::Deck || Kind == EPart::Roof || Kind == EPart::Foundation;
            case EGHBuildRecipe::Pair:
            case EGHBuildRecipe::Perimeter: return Kind == EPart::Wall;
            case EGHBuildRecipe::Braced: return Kind == EPart::Post;
            case EGHBuildRecipe::Frame: return Kind == EPart::Beam || Kind == EPart::Post;
            case EGHBuildRecipe::Stairwell: return Kind == EPart::StairDeck;
            default: return false;
            }
        }
    }

    struct GALAXYHAVENGAMEPLAY_API FConstructionCost
    {
        Inventory::FAmounts Changes{}; // 直接给背包的负增量
        int32 Version = 0; // 仅引用加固墙配方时携带动态目录版本。
        int32 Required(int32 Item) const { return -Changes[Item]; }
        // 返回已匹配的方案编号。未知方案、歧义旧材质或超量时返回零，不改变清单。
        bool AddModule(FGHPartSpec Spec);
        bool HasCharge() const
        {
            for (int32 Amount : Changes) if (Amount) return true;
            return false;
        }
        int32 AddWall(const FGHWallCatalog& Catalog, const FPiece& Wall);
    };

    // 预览、复算各自生成，只在本地使用。旧件按下标退役，新件按父子顺序追加。
    struct FConstructionPlan
    {
        TArray<FPiece> Built; // 登记原址时保留完整成员顺序。
        FConstructionCost Cost;
        TArray<FPiece> Added;
        TArray<FPiece> Kept;
        TArray<int32> Retired;
        TMap<int32, int32> Remounted; // 已有依附件的旧 ID 到新 ID，位置与几何不变。
        int32 Problem = 0;
        int32 ReplacedDeck = 0;
        int32 Deferred = 0; // 本次未确认的设计成员数，不计入报价。
    };
}

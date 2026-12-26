#pragma once

#include "Building/GHBuildRequest.h"
#include "Inventory/GHStock.h"

namespace GH::Building
{
    namespace Construction
    {
        inline constexpr int32 MaxSide = 64;
        inline constexpr int32 MaxPieces = 2048;
    }

    // 扣费只取标准成品，主动拆除只按剩余实体返还原料。两种清单统一由库存快照提交。
    struct GALAXYHAVENGAMEPLAY_API FConstructionCost
    {
        Stock::FCounts Changes{};
        Stock::FReturns Returns{};
        int32 Required(int32 Item) const { return -Changes[Item]; }
        bool AddModule(FGHPartSpec Spec);
        bool AddPiece(const FPiece& Part) { return AddModule(Part.Spec); }
        bool Refund(const FPiece& Part);
        bool HasCharge() const { return Changes != Stock::FCounts{} || Returns != Stock::FReturns{}; }
    };

    struct FConstructionPlan
    {
        Module::FSnapGuide Snap;
        TArray<FPiece> Built;
        FConstructionCost Cost;
        TArray<FPiece> Added;
        TArray<FPiece> Updated;
        TArray<FPiece> Skipped;
        TArray<FPiece> Kept;
        TArray<int32> Retired;
        int32 Problem = 0;
        int32 Shortage = 0;
        int32 SkippedCount = 0;
        int32 ReusedCount = 0;
        uint32 ReuseDigest = 0; // 组合中复用的设计序号和现场编号，随本次放置一同复核。
        bool bRisk = false;

        // 允许部分放置时，整笔结果可能为 Ready。保留红框的各类原因以及首个占用详情。
        TArray<EPlacement, TInlineAllocator<4>> SkipReasons;
        FText OccupiedHint;
        void RecordSkip(EPlacement Reason, int32 Count = 1)
        {
            SkippedCount += Count;
            SkipReasons.AddUnique(Reason);
        }
    };
}

namespace GH::Stock
{
    // 所有成员选料成功才更新剩余库存、报价和毛坯规格。
    GALAXYHAVENGAMEPLAY_API bool ReserveGroup(TArray<int32>& Counts, TArray<Building::FPiece>& Members, Building::FConstructionCost& Cost);
}

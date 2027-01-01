#pragma once

#include "Building/GHBuildRequest.h"
#include "Inventory/GHStock.h"
#include "Math/Interval.h"

enum class EGHHomeRight : uint8;

namespace GH::Building
{
    // 建造与拆改使用不同的家园权限。客户端仅作提示，专服按实际操作复核。
    GALAXYHAVENGAMEPLAY_API EGHHomeRight BuildRight(EGHBuildAction Action);
    GALAXYHAVENGAMEPLAY_API EPlacement CheckBuildAccess(const AActor& Actor, EGHBuildAction Action);

    namespace Construction
    {
        inline constexpr int32 MaxSide = 64;
        inline constexpr int32 MaxPieces = 2048;

        inline EPlacement PaymentStatus(Inventory::EChange Result)
        {
            using Inventory::EChange;
            switch (Result)
            {
            case EChange::Success: return EPlacement::Ready;
            case EChange::Insufficient:
            case EChange::NoCapacity:
            case EChange::NoSlot: return EPlacement::Shortage;
            case EChange::Stale:
            case EChange::Exhausted: return EPlacement::Stale;
            default: return EPlacement::Invalid;
            }
        }
    }

    // 扣费只取标准成品，主动拆除只按剩余实体返还原料。两种清单统一由库存快照提交。
    struct GALAXYHAVENGAMEPLAY_API FConstructionCost : Stock::FDelta
    {
        int32 Required(int32 Item) const { return -Changes[Item]; }
        bool AddModule(FGHPartSpec Spec);
        bool AddPiece(const FPiece& Part) { return AddModule(Part.Spec); }
        bool Refund(const FPiece& Part);
    };

    // 仅用于预览。Point 与 Normal 在世界空间，Local 与 Half 在整件局部空间。
    struct FGripFrame
    {
        FVector Point, Normal;
        FQuat Rotation;
        FVector Local, Half;
        FGHSeatBias Bias{};
        // 沿待放件各轴记录宿主接点相对面心的位置与半长。零半长表示该轴没有平行边。
        FVector Seat = FVector::ZeroVector;
        FVector SupportHalf = FVector::ZeroVector;
        // 手调时用于轻吸附，不参与承重判定。
        TOptional<FVector> Anchor{};
        static constexpr double SnapCm = Module::PitchCm*.2;

        void SetSupport(const FPiece& Host);
        GALAXYHAVENGAMEPLAY_API FVector Slide(FVector Start, FVector WorldDelta) const;
    };

    // 预览反馈保留取整前的世界终点和约束方向。专服仍然只根据两条射线复算。
    struct GALAXYHAVENGAMEPLAY_API FDragFrame
    {
        FVector End = FVector::ZeroVector;
        FVector Axis = FVector::ZeroVector;
        bool bLine = false;

        static FDragFrame AtPress(const FGHBuildRequest& Start);
        void Advance(FGHDragRay& Ray, FVector Eye, FVector Shift) const;
    };

    struct FConstructionPlan
    {
        TOptional<FGripFrame> Grip;
        TOptional<FDragFrame> Drag;
        TOptional<FVector> Snap; // 仅显示最终接点，无需保存或传输候选格。
        TArray<FPiece> BlueprintDraft; // 改建比对和展开失败反馈。普通展开成功后直接移交 Added。
        FConstructionCost Cost;
        TArray<FPiece> Added;
        TArray<FPiece> Updated;
        TArray<FPiece> Skipped;
        TArray<FPiece> Kept;
        TArray<int32> Retired;
        TArray<int32> LostConnections; // 截短后与所有保留片都失去连接的现场槽位。
        int32 Problem = 0;
        int32 Shortage = 0;
        int32 SkippedCount = 0;
        int32 ReusedCount = 0;
        uint32 ReuseDigest = 0; // 组合中复用的设计序号和现场编号，随本次放置一同复核。
        bool bRisk = false;

        void SetGrip(const FGripFrame& Match, const FGHBuildRequest& Request)
        {
            Grip = Match;
            if (Request.TargetId || Request.Grip.bManual) Snap = Match.Point;
        }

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
    GALAXYHAVENGAMEPLAY_API EGHShape Choose(TConstArrayView<int32> Counts, uint8 Material,
        double RequiredCm, EGHShape Lock = EGHShape{});

    // 每段记录沿两点连线量出的起止位置，平接处不额外消耗长度。
    struct FSegment
    {
        EGHShape Shape;
        double StartCm;
        double EndCm;
    };

    GALAXYHAVENGAMEPLAY_API bool PlanSpan(TConstArrayView<int32> Counts, uint8 Material, double LengthCm,
        TArray<FSegment>& Result, EGHShape Lock = EGHShape{});

    // 总长取两端的实测距离，接缝只记录内部位置。编辑余量不限制自动选材留下的零头。
    inline constexpr double SeamMarginCm = .01;
    GALAXYHAVENGAMEPLAY_API TInterval<double> SegmentRange(const FGHBuildRequest& Request, double SpanCm, int32 Index);
    GALAXYHAVENGAMEPLAY_API TInterval<double> SeamRange(const FGHBuildRequest& Request, double SpanCm, int32 Index);
    GALAXYHAVENGAMEPLAY_API void MoveSeam(double& SeamCm, TInterval<double> Range, double TargetCm, bool bSnap);

    // 蓝图摘要只读库存和构件。
    GALAXYHAVENGAMEPLAY_API bool QuoteGroup(TConstArrayView<int32> Counts, TConstArrayView<Building::FPiece> Members,
        Building::FConstructionCost& Cost);
}

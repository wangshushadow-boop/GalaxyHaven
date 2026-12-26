#pragma once

#include "Building/GHConstruction.h"
#include "Building/GHBuildGesture.h"
#include "Building/GHBlueprintPreview.h"
#include "Building/GHBuildingSection.h"

namespace GH::Building
{
    // 组合沿用命中面和转向。这里只持有本地意图，构件清单每次从共享预览取得。
    struct FConstructionTool
    {
        TOptional<FGHBuildRequest> Anchor, Frozen;
        double LengthCm = 0.;
        double MaxCm = 400.;
        double OtherMaxCm = 0.;
        int32 TrimId = 0, TrimRevision = INDEX_NONE;
        void MeasureTrim(const FPiece& Target, int32 Revision);
        void SwitchEnd();
        bool bCutStart = false;
        bool bRisk = false;
        int32 Segment = 0;
        double SpanCm = 0.;
        TArray<double> Seams;
        TArray<uint8> Materials;
        void ResetIntent()
        {
            Anchor.Reset();
            Frozen.Reset();
            LengthCm = SpanCm = 0.;
            MaxCm = 400.;
            OtherMaxCm = 0.;
            TrimId = 0;
            TrimRevision = INDEX_NONE;
            bCutStart = bRisk = false;
            Segment = 0;
            Seams.Reset();
            Materials.Reset();
        }

        bool bSection = true;
        // 锁定命中射线，不缓存可提交的结果。每次仍由共享规则复算支撑、碰撞和报价。
        struct FFocus
        {
            FVector Eye, Aim, Point;
            int32 TargetId;
        };
        TOptional<FFocus> Focus;
        FBuildingSection Section;
        FBlueprintPreview Outlines;
        FText PreviewHint;
    };
}

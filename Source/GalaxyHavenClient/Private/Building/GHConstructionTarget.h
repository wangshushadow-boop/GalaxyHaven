#pragma once
#include "Building/GHBuildFocus.h"

#include "Building/GHConstructionTool.h"

class FGHCamera;
class AGHPlanetCharacter;
class UMaterialInterface;
class UGHPlayerSettings;

namespace GH::Building
{
    class FBuildingView;

    // 一次取点只借用当前角色、相机与显示设置。界面切换后不保存任何视图指针。
    struct FConstructionTarget
    {
        FConstructionTool& Tool;
        FBuildFocus& Focus;
        AGHPlanetCharacter& Pawn;
        const FGHCamera& Camera;
        const UGHPlayerSettings& Settings;
        FBuildingView& Buildings;
        UMaterialInterface* Material;
        FText& BrushHint;
        bool bPassivePreview;
        bool bRotating;
        bool bShell;

        void Aim(EGHBuildAction Action, FVector Eye, FVector Direction, FVector2D Position, bool bDrag,
            bool bShot, FGHBuildRequest* Start);
        void PreviewStock(const FGHBuildRequest& Input, FGHBuildRequest* Start = nullptr);
        bool PickSpan(FVector Eye, FVector Direction);

    private:
        void Clear();
        void AimPart(EGHBuildAction Action, FVector Eye, FVector Direction, FGHBuildRequest* Start);
        int32 DrawStock(const FGHBuildRequest& Intent, const FGHBuildRequest& Actual,
            const FConstructionPlan& Plan, const TArray<FPiece>& Parts, bool bReady);
        void DescribeStock(const FGHBuildRequest& Actual, const FConstructionPlan& Plan, int32 Lost, double Length);
        void AimBlock(FVector Eye, FVector Direction, bool bShot, FGHBuildRequest* Start);
        void AimWinch(FVector Eye, FVector Direction);
        void AimJoint(FVector Eye, FVector Direction);
        void AimBlast(FVector Eye, FVector Direction);
    };
}

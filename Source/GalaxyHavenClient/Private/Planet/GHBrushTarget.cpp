#include "UI/Surface/SGHPlanetView.h"
#include "UI/GHUIStyle.h"
#include "Planet/GHPlanetCharacter.h"
#include "Debug/GHDebug.h"
#include "Materials/MaterialInstanceDynamic.h"

void SGHPlanetView::ClearBrush()
{
    BrushHit.Reset();
    bCanBrush = false;
    UpdateBrushMaterial();
}

void SGHPlanetView::UpdateBrushMaterial()
{
    using namespace GH::Planet;
    if (!GroundMaterial.IsValid()) return;
    auto* Material = GroundMaterial.Get();
    if (!BrushHit || !BrushHit->bTerrain)
    {
        Material->SetScalarParameterValue(TEXT("BrushRadius"),0.f);
        return;
    }

    // 同一材质实例覆盖所有地形块。按世界坐标逐像素判断，不会越过山脊或遮挡物。
    const auto& Target = *BrushHit;
    const FVector P = Target.ImpactPoint;
    const FVector Q = Target.Brush.Tool == ETool::Tunnel ? P + Target.Aim * (100. * Target.Brush.LengthM) : P;
    Material->SetVectorParameterValue(TEXT("StartCm"), FLinearColor(P.X,P.Y,P.Z));
    Material->SetVectorParameterValue(TEXT("EndCm"), FLinearColor(Q.X,Q.Y,Q.Z));
    Material->SetVectorParameterValue(TEXT("BrushTint"),
        !bCanBrush ? GH::UIStyle::Alert : Target.Brush.Tool == ETool::Fill ? GH::UIStyle::Cyan : GH::UIStyle::Gold);
    Material->SetScalarParameterValue(TEXT("BrushRadius"), float(Target.Brush.RadiusCm()));
}

void SGHPlanetView::SubmitBrush()
{
    if (!Walker.IsValid() || !BrushHit || !bCanBrush || Walker->GetTraversal() != EGHTraversal::None) return;
    const auto Mode = GH::Planet::TerrainTool(Walker->HeldItem());
    const auto& Target = *BrushHit;
    using GH::Planet::ETool;
    if (!Mode || uint8(*Mode) != Target.Tool) return;
    if (*Mode == ETool::Dig)
    {
        if (!bDrillHeld || Target.MovingTarget.IsStale()) return;
        // 每次按下只伐一棵。树干消失后，不能把持续按住的钻机转向后方地面。
        NextDrill = Target.TreeId != INDEX_NONE ? TNumericLimits<double>::Max() : FPlatformTime::Seconds() + FMath::Max(.02,
            GH::Debug::Read(Walker->GetWorld(),EGHParam::TerrainInterval) / 1000.);
    }
    // 整笔提交按下时显示的预览。松开鼠标时不能替换成更新的现场版本。
    if (!Walker->TerrainTool().SubmitTerrain(Target)) return;
    LastClick = Target.ImpactPoint;
    ClickUntil = FPlatformTime::Seconds() + .18;
    Walker->Hands().StartUse(Target.ImpactPoint);
}

#include "UI/Surface/SGHPlanetView.h"
#include "UI/GHUIStyle.h"
#include "Planet/GHPlanetCharacter.h"
#include "Materials/MaterialInstanceDynamic.h"

void SGHPlanetView::ClearBrush()
{
    BrushInput.Clear();
    UpdateBrushMaterial();
}

void SGHPlanetView::UpdateBrushMaterial()
{
    using namespace GH::Planet;
    if (!GroundMaterial.IsValid()) return;
    auto* Material = GroundMaterial.Get();
    const auto& BrushHit = BrushInput.Target();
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
        !BrushInput.Ready() ? GH::UIStyle::Alert : Target.Brush.Tool == ETool::Fill ? GH::UIStyle::Cyan : GH::UIStyle::Gold);
    Material->SetScalarParameterValue(TEXT("BrushRadius"), float(Target.Brush.RadiusCm()));
}

void SGHPlanetView::SubmitBrush()
{
    if (!Walker.IsValid() || !BrushInput.CanSubmit(*Walker.Get())) return;
    const auto& Target = *BrushInput.Target();
    if (!Walker->TerrainTool()->SubmitTerrain(Target)) return;
    BrushInput.Submitted(*Walker->GetWorld());
    Walker->Hands().StartUse(Target.ImpactPoint);
}

#include "UI/Surface/SGHPlanetView.h"
#include "Building/GHConstructionTarget.h"
#include "UI/Building/GHBuildText.h"
#include "GameFramework/PlayerController.h"
#include "UI/Inventory/SGHHotbar.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetCharacter.h"
#include "Camera/GHCameraProjection.h"

#define LOCTEXT_NAMESPACE "GHPlanet"

bool SGHPlanetView::HasTerrainTool() const
{
    return Camera.OnSurface() && !Modes.Building() && Walker.IsValid() && Walker->TerrainTool() &&
        GH::Planet::TerrainTool(Walker->HeldItem()).IsSet();
}

bool SGHPlanetView::AimRay(FVector2D Position, FVector& Eye, FVector& Aim) const
{
    const auto Projection = Camera.Projection();
    if (!Projection.Ray(Position, Eye, Aim)) return false;
    if (!EntryDrag().Pulling() && (Modes.Building() || BlueprintControlsInput()))
    {
        // 施工射线统一从真实视点出发。范围由命中点和放置结果判定。
        Eye = Projection.Eye;
        return Walker.IsValid();
    }
    return true;
}

void SGHPlanetView::ApplyTool(FVector2D Position)
{
    const bool bShot = UsingBlockGun();
    if (!Modes.Building() && !bShot)
    {
        // 同一光标处沿用玩家已看到的材料和建筑版本。
        if (!BrushInput.Target() || !BrushInput.Target()->Pointer.Equals(Position, .25)) AimBrush(Position);
        return SubmitBrush();
    }
    // 试射重新取点。绞盘、接头和爆破只允许提交刚才显示的命中。
    if (bShot) AimBrush(Position);
    if (Walker.IsValid() && Construction.CanApplyAt(Position) &&
        GH::Building::FPlacementSequence::InCoverage(*Walker.Get(), *Construction.Shown()))
    {
        const int32 Operation = Walker->Construction()->SubmitBuild(*Construction.Shown());
        if (bShot) BlockGun.Fired(Operation);
    }
    ClearBuildPreview();
    UpdateBrushMaterial();
}

void SGHPlanetView::AimBrush(FVector2D Position, FGHBuildRequest* Start, bool bPassive)
{
    using namespace GH::Planet;
    BrushInput.Clear();
    BrushHint = FText::GetEmpty();
    const bool bShot = UsingBlockGun();
    ON_SCOPE_EXIT { UpdateBrushMaterial(); };
    if (!Player.IsValid() || !Walker.IsValid() || (PointerInput.IsDragging() && !Construction.Draft().Stroke && !HasTerrainTool())) return ClearBuildPreview();
    // 拖出的泥土只改变当前射线的用途，不能改掉背包下面的工具选择。
    const bool bSoil = Modes.BagOpen() && EntryDrag().Pressed() && GH::Pack::Draggable(EntryDrag().Item);
    const bool bBuildTarget = Modes.Building() && !bSoil;
    if ((bBuildTarget || bShot) && (!Camera.Active() || !Walker->Construction())) return ClearBuildPreview();
    if (bBuildTarget && Construction.Draft().Frozen) return BuildTarget(bPassive).PreviewStock(*Construction.Draft().Frozen);
    const auto Active = bSoil ? TOptional<ETool>(ETool::Fill) : TerrainTool(Walker->HeldItem());
    if (!bBuildTarget && !bShot && !Active) return ClearBuildPreview();
    // 从世界开始的拖选可跨过工具栏。悬停按钮时不在按钮后取新目标。
    if (!IsMouseLook() && !EntryDrag().Pulling() && !Construction.Draft().Stroke && !IsWorldPoint(Position))
    {
        if (bBuildTarget && Modes.Placing() && Construction.LastPoint && !Start)
            Position = *Construction.LastPoint;
        else return ClearBuildPreview();
    }
    if (bBuildTarget && Modes.Placing() && !EntryDrag().Pulling() && !Construction.Draft().Stroke)
        Construction.LastPoint = Position;
    if (!Camera.NearView() && bShot)
    {
        BrushHint = LOCTEXT("ReturnToShot","拉近镜头后射击");
        return ClearBuildPreview();
    }
    FVector Eye, Aim;
    const bool bPlacement = bBuildTarget && !EntryDrag().Pulling();
    if (const auto& Stroke = Construction.Draft().Stroke; bPlacement && Stroke)
    {
        Eye = Stroke->Eye;
        Aim = Stroke->Aim;
        SampleDrag(Construction.Gesture,Position);
    }
    else if (!(bPlacement ? PlacementRay(Position,Eye,Aim) : AimRay(Position,Eye,Aim)))
    {
        if (bBuildTarget) BrushHint = GH::Building::BuildText::Label(TEXT("请瞄准可见表面  ·  滚轮缩放"),
            TEXT("Aim at a visible surface  ·  Wheel to zoom"));
        return ClearBuildPreview();
    }
    if (!bShot && !bBuildTarget)
        return BrushInput.Preview(*Walker.Get(), Eye, Aim, Position, *Active, BrushHint);
    BuildTarget(bPassive).Aim(Modes.Action(), Eye, Aim, Position, bShot, Start);
}

#undef LOCTEXT_NAMESPACE

#include "Planet/SGHPlanetView.h"
#include "Building/GHBlockMaterial.h"
#include "Debug/GHDebug.h"
#include "Camera/CameraActor.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHPlanetCharacter.h"

#define LOCTEXT_NAMESPACE "GHBlockTool"

FReply SGHPlanetView::ToggleBlockMode()
{
    return ActionMode == EGHBuildAction::Block ? SelectPart(Part) : SelectAction(EGHBuildAction::Block);
}

FReply SGHPlanetView::SelectBlockTool(GH::Building::Block::ETool Mode)
{
    BlockTool = Mode;
    return SelectAction(EGHBuildAction::Block);
}

FReply SGHPlanetView::SwitchBlockMaterial()
{
    using namespace GH::Building::Block;
    BlockMaterial = BlockMaterial == Copper ? Wood : BlockMaterial + 1;
    return SelectAction(EGHBuildAction::Block);
}

bool SGHPlanetView::IsBlockDrag() const
{
    using GH::Building::Block::ETool;
    return ActionMode == EGHBuildAction::Block &&
        (BlockTool == ETool::Line || BlockTool == ETool::Fill || BlockTool == ETool::Erase);
}

void SGHPlanetView::AimBlock(FVector Eye, FVector Aim, FVector2D Position, FGHBuildRequest* Start)
{
    using namespace GH::Building;
    using Block::ETool;
    const ETool Mode = IsShooting() ? (bShell ? ETool::Shell : ETool::Shoot) : BlockTool;
    PreviewPoint = Position;
    FPiece Plan;
    FGHBuildRequest Request;
    const auto Result = Walker->PreviewBlock(StrokeStart ? StrokeStart->Eye : Eye, StrokeStart ? StrokeStart->Aim : Aim,
        Aim, Mode, BlockMaterial, Plan, Request);
    if (Start && Request.StartCell != INDEX_NONE) *Start = Request;
    BuildPreview.Reset();

    // 固定按下时的施工位置，拖动期间不接受新地基、其他起点或过期库存。
    if (StrokeStart && Request.TargetId && (StrokeStart->TargetId != Request.TargetId ||
        StrokeStart->StartCell != Request.StartCell || StrokeStart->Revision != Request.Revision ||
        StrokeStart->TerrainRevision != Request.TerrainRevision || StrokeStart->InventoryRevision != Request.InventoryRevision))
    {
        BrushHint = PlacementMessage(EPlacement::Stale);
        return Buildings.HidePreview();
    }

    if (Result != EPlacement::Ready)
    {
        if (Result == EPlacement::Miss)
        {
            BrushHint = Mode == ETool::Place || Mode == ETool::Line || Mode == ETool::Fill ?
                LOCTEXT("AimBase","瞄准地基顶面或积木外侧") : LOCTEXT("AimSolid","瞄准一格已建好的积木");
        }
        else if (Result == EPlacement::NeedFloor)
            BrushHint = LOCTEXT("TopFace","请对准地基顶面，或已有积木的外侧");
        else BrushHint = PlacementMessage(Result);
        if (Plan.Cells.IsEmpty()) return Buildings.HidePreview();
        return Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, EOutline::Blocked);
    }

    BuildPreview = Request;
    PreviewPoint = Position;
    if (Mode == ETool::Shell)
        BrushHint = FText::Format(LOCTEXT("Shell","炮击 {0} 格  ·  半径 {1} cm  ·  基础伤害 {2} 点"),
            Plan.Cells.Num()/2, int32(GH::Debug::Read(Walker->GetWorld(), EGHParam::ShellRadiusCm)),
            int32(GH::Debug::Read(Walker->GetWorld(), EGHParam::ShellDamage)));
    else if (Mode == ETool::Shoot)
        BrushHint = LOCTEXT("SingleShot","左键单发试射，击穿后可瞄准后方");
    else if (Mode == ETool::Repair)
        BrushHint = LOCTEXT("Repair","修复受损积木，消耗一份原材");
    else if (Mode == ETool::Erase)
        BrushHint = FText::Format(LOCTEXT("Erase","拆除 {0} 格  ·  不返还材料"), Plan.Cells.Num()/2);
    else
        BrushHint = FText::Format(LOCTEXT("Cost","{0} {1}  ·  {2}"),
            FText::FromString(GH::Inventory::Resources[Block::Resource(BlockMaterial)].Name), Plan.Cells.Num()/2,
            Mode == ETool::Line ? LOCTEXT("Line","沿轴拖动，松开铺设") :
            Mode == ETool::Fill ? LOCTEXT("Fill","拖到对角，松开填充") :
            Mode == ETool::Replace ? LOCTEXT("Replace","替换材质，旧料不返还") : LOCTEXT("Place","左键放置"));
    Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, RemovesCells() ? EOutline::Cut : EOutline::Ready);
}

#undef LOCTEXT_NAMESPACE

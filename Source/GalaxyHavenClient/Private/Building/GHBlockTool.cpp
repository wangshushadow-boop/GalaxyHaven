#include "Planet/SGHPlanetView.h"
#include "Building/GHBlockMaterial.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Debug/GHDebug.h"
#include "Camera/CameraActor.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHPlanetCharacter.h"

#define LOCTEXT_NAMESPACE "GHBlockTool"

FReply SGHPlanetView::ToggleBlockMode()
{
    if (ActionMode != EGHBuildAction::Block) return SelectAction(EGHBuildAction::Block);
    if (Part == GH::Building::EPart::Module) return SelectAction(EGHBuildAction::Place);
    return SelectPart(Part);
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
    if (bPinnedBlockMaterial) return UseEntry(GH::Pack::EntryForBlock(BlockMaterial));
    return SelectAction(EGHBuildAction::Block);
}

bool SGHPlanetView::IsBlockDrag() const
{
    using GH::Building::Block::ETool;
    return ActionMode == EGHBuildAction::Block &&
        (BlockTool == ETool::Place || BlockTool == ETool::Line || BlockTool == ETool::Fill || BlockTool == ETool::Erase);
}

void SGHPlanetView::AimBlock(FVector Eye, FVector Aim, FVector2D Position, FGHBuildRequest* Start)
{
    using namespace GH::Building;
    using Block::ETool;
    const bool bRepeat = StrokeStart && BlockTool == ETool::Place && FBuildGesture::Moved(PressPoint, Position,
        GH::Debug::Read(Player->GetWorld(), EGHParam::BuildPixels), Preferences->Get(GH::Options::EId::Scale));
    const ETool Mode = IsShooting() ? (bShell ? ETool::Shell : ETool::Shoot) : bRepeat ? ETool::Line : BlockTool;
    PreviewPoint = Position;
    // 优先保留已命中的积木格。只有单格原料在射线上找不到格子时才贴面放置同材方块。
    // 已按下则沿用起点的路径，拖动不能切换施工类型或把库存不足变成另一笔申请。
    const bool bHeldCube = StrokeStart && StrokeStart->Action == EGHBuildAction::Place;
    FPiece Plan;
    FGHBuildRequest Request;
    auto Result = bHeldCube ? EPlacement::Ready :
        Walker->PreviewBlock(StrokeStart ? StrokeStart->Eye : Eye, StrokeStart ? StrokeStart->Aim : Aim,
            Mode == ETool::Place && StrokeStart ? StrokeStart->Aim : Aim, Mode,
            StrokeStart ? StrokeStart->BlockMaterial : BlockMaterial, Plan, Request);
    const bool bMaterial = PressedEntry ? Block::IsSolidMaterial(GH::Pack::MaterialForEntry(*PressedEntry)) : bPinnedBlockMaterial;
    if (bHeldCube || (bMaterial && Mode == ETool::Place && !StrokeStart && !Request.TargetId &&
        (Result == EPlacement::Miss || Result == EPlacement::NeedFloor)))
    {
        FGHPartSpec Cube;
        Cube.Shape = EGHShape::Cube;
        Cube.Material = bHeldCube ? StrokeStart->Spec.Material : BlockMaterial;
        // 不能继承上个地基工具的抬高量、旋角和手选接点。
        TGuardValue<FPlacementInput> InputGuard(ActivePlacement(),FPlacementInput{});
        TGuardValue<EPart> PartGuard(Part,EPart::Module);
        TGuardValue<FGHPartSpec> SpecGuard(PartSpec,Cube);
        TGuardValue<EGHBuildAction> ActionGuard(ActionMode,EGHBuildAction::Place);
        TGuardValue<EGHBuildRecipe> RecipeGuard(Construction.Mode,EGHBuildRecipe::Single);
        if (bRepeat) return AimBatch(Eye,Aim,Start);
        AimBuilding(StrokeStart ? StrokeStart->Eye : Eye,StrokeStart ? StrokeStart->Aim : Aim,Position);
        if (Start && BuildPreview) *Start = *BuildPreview;
        if (StrokeStart && BuildPreview && !FPlacementSequence::SamePlacement(*StrokeStart,*BuildPreview))
            ClearBuildPreview();
        return;
    }
    // 仅通用单放工具自动匹配。拖放、快捷栏与中键取样均保留指定材料，即使库存不足。
    if (Mode == ETool::Place && !StrokeStart && !PressedEntry && !bPinnedBlockMaterial && Preferences->On(GH::Options::EId::Match) &&
        Request.TargetId && Request.StartCell != INDEX_NONE)
    {
        const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
        const auto* Hit = State ? State->GetHomePieces().FindByPredicate([&](const FPiece& Piece) {
            return Piece.Id==Request.TargetId && Piece.Kind==EPart::Block;
        }) : nullptr;
        if (Hit)
        {
            const auto Cell = Block::Coord(Request.StartCell);
            const FVector LocalHit = Hit->Floor.InverseTransformPosition(Request.Hit);
            double Best = DBL_MAX;
            uint8 Match = BlockMaterial;
            for (const auto& Direction : {FIntVector(1,0,0), FIntVector(0,1,0), FIntVector(0,0,1)})
                for (int32 Sign : {-1,1})
                {
                    const auto Neighbor = Cell + Direction*Sign;
                    if (!Block::Contains(Neighbor)) continue;
                    const uint8 Material = Block::Find(Hit->Cells,Block::Index(Neighbor));
                    const double Distance = FVector::DistSquared(LocalHit,Block::Center(Neighbor));
                    if (Material && Distance<Best) { Best=Distance; Match=Material; }
                }
            if (Match != BlockMaterial)
            {
                FPiece Matched;
                FGHBuildRequest Alternate;
                if (Walker->PreviewBlock(Eye,Aim,Aim,Mode,Match,Matched,Alternate)==EPlacement::Ready)
                {
                    Result = EPlacement::Ready;
                    Plan = MoveTemp(Matched);
                    Request = Alternate;
                }
            }
        }
    }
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

    EOutline Style = RemovesCells() ? EOutline::Cut : EOutline::Ready;
    int32 HP = 0, Maximum = 0;
    if ((Mode == ETool::Repair || Block::IsShot(Mode)) &&
        (Result == EPlacement::Ready || Result == EPlacement::Shortage))
    {
        const bool bKnown = Walker->InspectBlock(Request, HP, Maximum);
        if (Mode == ETool::Repair && !bKnown)
        {
            BrushHint = LOCTEXT("CheckingBlock", "正在核对积木耐久");
            return Buildings.HidePreview();
        }
        // 炮击范围可能同时包含不同伤势，只给单格预览着色。重伤取当前试射枪能否一击击穿。
        if (bKnown && Mode != ETool::Shell)
        {
            const int32 Damage = int32(GH::Debug::Read(Walker->GetWorld(), EGHParam::ShotDamage));
            const bool bLethal = Block::RemainingHP(Block::MatAt(Plan.Cells, 0), HP, Damage, Walker->GetWorld()) == 0;
            Style = HP == Maximum ? EOutline::IntactBlock :
                bLethal ? EOutline::FragileBlock : EOutline::DamagedBlock;
        }
        if (Mode == ETool::Repair && (HP == Maximum || Result == EPlacement::Shortage))
        {
            BrushHint = FText::Format(LOCTEXT("RepairBlocked","耐久 {0}/{1}  ·  {2}"),
                HP, Maximum, PlacementMessage(HP == Maximum ? EPlacement::Undamaged : Result));
            return Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, Style);
        }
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
            Plan.Cells.Num()/Block::Stride, int32(GH::Debug::Read(Walker->GetWorld(), EGHParam::ShellRadiusCm)),
            int32(GH::Debug::Read(Walker->GetWorld(), EGHParam::ShellDamage)));
    else if (Mode == ETool::Shoot)
        BrushHint = LOCTEXT("SingleShot","左键单发试射，击穿后可瞄准后方");
    else if (Mode == ETool::Repair)
        BrushHint = FText::Format(LOCTEXT("Repair","左键修复，消耗 1 份{0}"),
            FText::FromString(GH::Inventory::MaterialName(Block::Resource(Block::MatAt(Plan.Cells, 0)))));
    else if (Mode == ETool::Erase)
        BrushHint = FText::Format(LOCTEXT("Erase","拆除 {0} 格  ·  不返还材料"), Plan.Cells.Num()/Block::Stride);
    else
        BrushHint = FText::Format(LOCTEXT("Cost","{0} {1}  ·  {2}"),
            FText::FromString(GH::Inventory::MaterialName(Block::Resource(Request.BlockMaterial))), Plan.Cells.Num()/Block::Stride,
            Mode == ETool::Line ? LOCTEXT("Line","沿轴拖动，松开铺设") :
            Mode == ETool::Fill ? LOCTEXT("Fill","拖到对角，松开填充") :
            Mode == ETool::Replace ? LOCTEXT("Replace","替换材质，旧料不返还") : LOCTEXT("Place","左键放置"));
    if (Maximum)
        BrushHint = FText::Format(LOCTEXT("BlockHealth","目标耐久 {0}/{1}  ·  {2}"), HP, Maximum, BrushHint);
    Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, Style);
}

#undef LOCTEXT_NAMESPACE

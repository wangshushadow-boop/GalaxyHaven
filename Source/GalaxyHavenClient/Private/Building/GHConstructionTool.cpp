#include "Building/GHConstructionTool.h"
#include "Building/GHBuildText.h"
#include "Planet/SGHPlanetView.h"
#include "Camera/CameraActor.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHPlanetCharacter.h"

FReply SGHPlanetView::SelectConstruction(EGHBuildRecipe Mode, GH::Building::EPart Kind)
{
    using namespace GH::Building;
    auto Reply = SelectPart(Kind);
    Construction.Turns = 0;
    Construction.Mode = Mode;
    return Reply;
}

void SGHPlanetView::UpdateSection()
{
    if (Construction.bSection && bBuilding && !bBagOpen && !bCampOpen && Walker.IsValid() &&
        Camera.IsValid() && HasKeyboardFocus() && ActionMode == EGHBuildAction::Place)
    {
        if (const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>())
            return Construction.Section.Update(*State, Construction.FocusId, Construction.FocusLevel,
                Camera->GetActorLocation());
    }
    Construction.Section.Restore();
}

FReply SGHPlanetView::SampleConstruction()
{
    using namespace GH::Building;
    if (!Walker.IsValid() || StrokeStart || bPulling || PointerState.IsPressed()) return FReply::Handled();
    FVector Eye, Aim;
    FHitResult Hit;
    auto* World = Walker->GetWorld();
    const auto* State = World->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->IsBuildingReady() || !AimRay(AimPoint(), Eye, Aim) ||
        !World->LineTraceSingleByChannel(Hit, Eye, Eye + 3000. * Aim, ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(BuildSample),true,Walker.Get()))) return FReply::Handled();
    const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
    if (!Box || !State->GetHomePieces().IsValidIndex(Box->PieceIndex)) return FReply::Handled();
    const auto& Piece = State->GetHomePieces()[Box->PieceIndex];
    if (!Piece.Fixed() || !Piece.Owns(Box)) return FReply::Handled();
    if (Piece.Kind == EPart::Block)
    {
        const auto P = Piece.Floor.InverseTransformPosition(Hit.ImpactPoint - Hit.ImpactNormal * .5) / Block::Size;
        const FIntVector Cell(FMath::FloorToInt(P.Y), FMath::FloorToInt(P.Z), FMath::FloorToInt(-P.X));
        if (!Block::Contains(Cell)) return FReply::Handled();
        const uint8 Material = Block::Find(Piece.Cells, Block::Index(Cell));
        if (!Block::IsSolidMaterial(Material)) return FReply::Handled();
        return UseEntry(GH::Pack::EntryForBlock(Material), false, FGHPartSpec{});
    }
    if (Piece.Kind == EPart::Module)
    {
        auto Reply = UseEntry(GH::Pack::EntryForModule(Piece.Spec.Material), false, Piece.Spec);
        Placement.Turns = Piece.Rotation / 6;
        BrushHint = ActiveTool();
        return Reply;
    }
    if (Piece.Kind == EPart::Wall && Piece.bDoorFrame) return SelectAction(EGHBuildAction::DoorFrame);
    if (Piece.Kind == EPart::Wall && Piece.bStone)
    {
        WallDefinitionId = Piece.WallDefinitionId;
        return SelectAction(EGHBuildAction::Reinforce);
    }
    // 沿用类型与相对朝向。落点、宿主、伤痕和身份均由新预览独立生成。
    auto Reply = SelectPart(Piece.Kind);
    if (FreePlacement(Part)) Placement.Turns = Piece.Rotation;
    else if (Part == EPart::Stairs) Placement.Turns = int32(Piece.bLeftStairs);
    else if (Part == EPart::Wall)
    {
        // 同一宿主预览保持所见边；切换到别的地基由新命中点决定边，不叠加旧边的转角。
        Placement.FloorId = Piece.FloorId;
        Placement.HostId = Piece.HostId;
        Placement.Level = Piece.Level;
        Placement.PreferredSlot = Piece.Slot;
    }
    else Placement.Rotation = Piece.Rotation;
    return Reply;
}

void SGHPlanetView::AimBatch(FVector Eye, FVector Aim, FGHBuildRequest* Start)
{
    using namespace GH::Building;
    Buildings.HidePreview();
    BuildPreview.Reset();
    const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !Camera.IsValid()) return ClearBuildPreview();
    const auto& Anchor = StrokeStart;
    TArray<FPiece> Plan;
    FGHBuildRequest Request;
    FText Detail;
    const bool bRepeat = Anchor && !Construction.HasRecipe();
    const auto Recipe = bRepeat ? FBuildGesture::Drag(Part) : Construction.Mode;
    const int32 Turns = bRepeat ? (Anchor->Recipe == EGHBuildRecipe::Single ? FBuildGesture::Turns(*Anchor) : Anchor->Turns) : Construction.Turns;
    const auto Result = Walker->PreviewBatch(Anchor ? Anchor->Eye : Eye, Anchor ? Anchor->Aim : Aim,
        Aim, Recipe, Part, Turns, AutoLevel, Plan, Request, &Detail,
        Part == EPart::Foundation ? Placement.LiftSteps : 0, Part == EPart::Module ? PartSpec : FGHPartSpec{});
    if (Anchor && !FBuildGesture::SameOrigin(*Anchor, Request))
    {
        BrushHint = PlacementMessage(Request.Recipe != EGHBuildRecipe::Single ? EPlacement::Stale : Result);
        return ClearBuildPreview();
    }
    if (Start && Request.Recipe != EGHBuildRecipe::Single && Request.Aim.IsNormalized() && !Request.ExpectedFloor.IsZero())
        *Start = Request;
    // 输入抖动或拖出又回到首格都只放按下的那件，不能偷换吸附位置。
    if (bRepeat && Request.EndOffset == FIntPoint::ZeroValue &&
        (Result == EPlacement::Ready || Result == EPlacement::NoChange))
    {
        AimBuilding(Anchor->Eye, Anchor->Aim, PressPoint);
        if (BuildPreview && !FPlacementSequence::SamePlacement(*Anchor, *BuildPreview))
            ClearBuildPreview();
        return;
    }
    const int32 LastId = State->GetHomePieces().IsEmpty() ? 0 : State->GetHomePieces().Last().Id;
    const bool bReady = Result == EPlacement::Ready;
    int32 Added = 0;
    for (const FPiece& Piece : Plan)
    {
        const bool bKeep = Piece.Id > 0 && Piece.Id <= LastId;
        if (!bKeep) ++Added;
        const auto Color = bKeep ? FLinearColor(.35f,.65f,1.f) :
            !bReady ? FLinearColor(1.f,.15f,.05f) : FLinearColor(.15f,1.f,.57f);
        Construction.Outlines.Add(Piece, Color);
        if (Piece.Kind == EPart::Stairs) Construction.Outlines.MarkStairs(Piece);
    }
    Construction.Outlines.Show(*Camera.Get());
    if (!Plan.IsEmpty() && !bPulling)
    {
        Construction.FocusId = Plan[0].FloorId;
        Construction.FocusLevel = Plan[0].Level;
    }
    if (Part == EPart::Module && Added)
    {
        const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
        const auto Price = GH::Pack::ModulePrice(PartSpec, Added, Bag ? &Bag->GetSnapshot().Layout : nullptr);
        Detail = bReady ? Price : FText::Format(INVTEXT("{0}  ·  {1}"), PlacementMessage(Result),Price);
    }
    if (bReady)
    {
        BuildPreview = Request;
        const auto Direction = Construction.Mode == EGHBuildRecipe::Stairwell ?
            BuildText::Label(TEXT("白色入口，金色出口"),TEXT("White entrance, gold exit")) :
            Construction.Mode == EGHBuildRecipe::Braced ? BuildText::Label(TEXT("角柱与边中柱  ·  滚轮换边"),TEXT("Corners and midpoints  ·  Wheel to turn")) :
            BuildText::Label(TEXT("松开确认"),TEXT("Release to place"));
        BrushHint = FText::Format(BuildText::Label(TEXT("{0} × {1}    新增 {2}    保留 {3}    {4}  ·  {5}"),
            TEXT("{0} × {1}    New {2}    Kept {3}    {4}  ·  {5}")),
            FMath::Abs(Request.EndOffset.X)+1, FMath::Abs(Request.EndOffset.Y)+1, Added, Plan.Num()-Added,
            Detail.IsEmpty() ? BuildText::Label(TEXT("基础构件免费"),TEXT("Free structural parts")) : Detail, Direction);
    }
    else if (Result == EPlacement::NoChange && !StrokeStart)
        BrushHint = BuildText::Label(TEXT("已建造  ·  从这里向外拖动"),TEXT("Already built  ·  Drag out from here"));
    else
    {
        BrushHint = Detail.IsEmpty() || BuildText::English() ? BuildText::Reason(Result) : Detail;
    }
}

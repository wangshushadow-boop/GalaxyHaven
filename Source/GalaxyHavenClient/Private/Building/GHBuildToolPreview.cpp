#include "Planet/SGHPlanetView.h"
#include "Building/GHWinch.h"
#include "Camera/CameraActor.h"
#include "Debug/GHDebug.h"
#include "Debug/Inspect/GHDebugPlacement.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Materials/MaterialInterface.h"
#include "Planet/GHPlanetCharacter.h"

#define LOCTEXT_NAMESPACE "GHPlanet"

void SGHPlanetView::ClearBuildPreview()
{
    BuildPreview.Reset();
    Buildings.HidePreview();
}

void SGHPlanetView::AimBuilding(FVector Eye, FVector Aim, FVector2D Position)
{
    // 已断接头和被占用的接点仍可查看。只有本次命中可提交时才记录请求和点击位置。
    BuildPreview.Reset();
    switch (ActionMode)
    {
    case EGHBuildAction::Winch: AimWinch(Eye, Aim); break;
    case EGHBuildAction::StrikeJoint: AimJoint(Eye, Aim); break;
    case EGHBuildAction::Reinforce:
    case EGHBuildAction::DoorFrame: AimReplacement(Eye, Aim); break;
    case EGHBuildAction::Blast: AimBlast(Eye, Aim); break;
    default: AimPart(Eye, Aim); break;
    }
    if (BuildPreview) PreviewPoint = Position;
}

void SGHPlanetView::AimWinch(FVector Eye, FVector Aim)
{
    using namespace GH::Building;
    FGHBuildRequest Request;
    const auto& Winch = Walker->GetWinch();
    FVector A, B;
    const int32 Points = Walker->GetWinchPoints(A, B);
    if (Points != int32(Winch.A.Id != 0) + int32(Winch.B.Id != 0))
    {
        BrushHint = LOCTEXT("AwaitWinch","等待绞盘锚点同步");
        return Buildings.HidePreview();
    }
    if (Points == 2)
    {
        BrushHint = FText::Format(Winch.bReeling
            ? LOCTEXT("Reeling","收绳中  ·  间距 {0} 厘米  ·  R 暂停  ·  X 解除")
            : LOCTEXT("ReelPaused","已暂停  ·  间距 {0} 厘米  ·  R 收绳  ·  X 解除"),
            FMath::RoundToInt(FVector::Distance(A,B)));
        return Buildings.HidePreview();
    }
    const auto Result = Walker->PreviewWinch(Eye, Aim, Request);
    if (Result != EPlacement::Ready && Result != EPlacement::Miss)
    {
        BrushHint = PlacementMessage(Result);
        return Buildings.HidePreview();
    }
    BrushHint = Points ? LOCTEXT("WinchB","左键选择另一构件或残件上的 B 点  ·  X 取消")
                       : LOCTEXT("WinchA","瞄准建筑或残件，左键选择绞盘 A 点");
    if (Result != EPlacement::Ready) return Buildings.HidePreview();
    BuildPreview = Request;
    Buildings.ShowWinchPoint(*Camera.Get(), TerrainMaterial.Get(), Request.Hit, Points ? &A : nullptr);
}

void SGHPlanetView::AimJoint(FVector Eye, FVector Aim)
{
    using namespace GH::Building;
    FPiece Plan;
    FGHBuildRequest Request;
    const auto Result = Walker->PreviewJoint(Eye, Aim, JointIndex, Plan, Request);
    if (Result != EPlacement::Ready && Result != EPlacement::BrokenJoint)
    {
        BrushHint = Result == EPlacement::Miss ? LOCTEXT("AimPost","瞄准立柱，查看柱脚接头") : PlacementMessage(Result);
        return Buildings.HidePreview();
    }
    const bool bReady = Result == EPlacement::Ready;
    // 已断接头仍可查看，切换前不能再次提交。
    if (bReady) BuildPreview = Request;
    BrushHint = FText::Format(LOCTEXT("JointStatus","接头 {0}  ·  耐久 {1}/{2}  ·  {3}"),
        JointIndex ? INVTEXT("B") : INVTEXT("A"), JointHealth - Plan.JointDamage(JointIndex), int32(JointHealth),
        bReady ? LOCTEXT("StrikeJoint","左键敲击") : PlacementMessage(Result));
    Buildings.ShowJoint(*Camera.Get(), TerrainMaterial.Get(), Plan, JointIndex);
}

void SGHPlanetView::AimReplacement(FVector Eye, FVector Aim)
{
    using namespace GH::Building;
    FPiece Plan;
    FGHBuildRequest Request;
    const bool bDoor = ActionMode == EGHBuildAction::DoorFrame;
    const auto Result = Walker->PreviewReplacement(Eye, Aim, bDoor, Plan, Request, WallDefinitionId);
    if (Result != EPlacement::Ready && Result != EPlacement::Shortage)
    {
        BrushHint = Result == EPlacement::Miss ? PlacementMessage(EPlacement::NeedWholeWall) : PlacementMessage(Result);
        return Buildings.HidePreview();
    }
    if (bDoor) BrushHint = LOCTEXT("DoorHint","改为门框  ·  不承托上方横梁");
    else
    {
        const auto* Catalog = WallOptions();
        const auto* Definition = Catalog ? Catalog->Find(Request.WallDefinitionId) : nullptr;
        if (!Definition) return Buildings.HidePreview();
        FString Quote = Definition->Label;
        const auto& Profile = Plan.WallProfile();
        Quote.Appendf(TEXT("  %d kg  承载 %d kN  每格 %d  抗爆 -%d"),
            Profile.MassKg, Profile.CapacityKN, Profile.MaxHP, Profile.BlastReduction);
        for (int32 Item = 0; Item < Definition->Costs.Num(); ++Item)
            if (Definition->Costs[Item])
                Quote.Appendf(TEXT("  ·  %s ×%d"), GH::Inventory::MaterialName(Item), Definition->Costs[Item]);
        BrushHint = FText::FromString(Quote);
        if (Result == EPlacement::Shortage)
        {
            BrushHint = FText::Format(LOCTEXT("WallShortage","{0}  ·  {1}"), BrushHint, PlacementMessage(Result));
            return Buildings.HidePreview();
        }
    }
    BuildPreview = Request;
    Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, EOutline::Ready);
}

void SGHPlanetView::AimBlast(FVector Eye, FVector Aim)
{
    using namespace GH::Building;
    FPiece Plan;
    FGHBuildRequest Request;
    TArray<int32> Targets;
    const auto Result = Walker->PreviewBlast(Eye, Aim, Plan, Request, &Targets);
    if (Result != EPlacement::Ready)
    {
        BrushHint = Result == EPlacement::NoChange ? LOCTEXT("NoBlast","范围内没有可爆破的构件") :
            Result == EPlacement::Miss ? LOCTEXT("AimBlast","瞄准静态建筑，查看球形爆破范围") : PlacementMessage(Result);
        return Buildings.HidePreview();
    }
    const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || State->GetBlastRadius() <= 0.)
    {
        BrushHint = PlacementMessage(EPlacement::Stale);
        return Buildings.HidePreview();
    }
    // 只列出直接命中的构件，连锁失支仍由专服裁决。
    const double Radius = State->GetBlastRadius();
    BuildPreview = Request;
    FString Affected;
    for (int32 I = 0; I < FMath::Min(3, Targets.Num()); ++I)
        Affected += FString::Printf(TEXT(" #%d"), Targets[I]);
    if (Targets.Num() > 3) Affected += TEXT(" …");
    BrushHint = FText::Format(LOCTEXT("BlastRange","左键引爆  ·  半径 {0} 厘米  ·  命中 {1} 件{2}  ·  可能坍塌"),
        Radius, Targets.Num(), FText::FromString(Affected));
    Buildings.ShowBlast(*Camera.Get(), TerrainMaterial.Get(),
        FTransform(Plan.Pose().GetRotation(), Request.Hit, FVector(Radius)));
}

bool SGHPlanetView::FPlacementInput::ChangedAnchor(const GH::Building::FPiece& Plan) const
{
    return PreferredSlot != INDEX_NONE && (FloorId != Plan.FloorId || HostId != Plan.HostId || Level != Plan.Level);
}

bool SGHPlanetView::FPlacementInput::Track(const GH::Building::FPiece& Plan, const FGHBuildRequest& Request, bool bFree)
{
    if (Plan.Floor.Equals(FTransform::Identity))
    {
        ReleaseSnap();
        return false;
    }
    TargetId = Request.TargetId;
    FloorId = Plan.FloorId;
    HostId = Plan.HostId;
    Level = Plan.Level;
    LastSlot = Plan.Slot;
    GuideId = bFree ? 0 : Plan.GuideId;
    return true;
}

void SGHPlanetView::AimPart(FVector Eye, FVector Aim)
{
    using namespace GH::Building;
    FPiece Plan;
    FGHBuildRequest Request;
    auto& Input = ActivePlacement();
    const bool bFreePart = FreePlacement(Part);
    const bool bFree = (bFreePart || Part == EPart::Wall) && !SnapHeld();
    if (bFree && bFreePart) Input.ReleaseSnap();
    FText Detail;
    const auto Preview = [&]
    {
        return Walker->PreviewBuild(Eye, Aim, Part, Input.Turns, Plan, Request, bFree, Input.LiftSteps,
            Input.Rotation, Input.PreferredSlot, Input.GuideId, &Detail);
    };
    auto Result = Preview();
    // 离开手选目标后回到自动选点。相同目标上的占位冲突仍保留红框，不能换到另一边。
    if (Input.ChangedAnchor(Plan))
    {
        Input.ReleaseSnap();
        Result = Preview();
    }
    const bool bHasPose = Input.Track(Plan, Request, bFree);
    if (bHasPose && GH::Debug::Enabled())
        GH::Debug::ObservePlacement(*Walker->GetWorld(), Input.GuideId, Plan.Pose().GetLocation());

    if (Result == EPlacement::Ready)
    {
        BuildPreview = Request;
        if (Part == EPart::Foundation)
        {
            BrushHint = !Detail.IsEmpty() ? Detail : Request.TargetId ?
                LOCTEXT("SnapHint","已对齐地基  ·  松开 Alt 自由放置  ·  Ctrl + 滚轮缩放") :
                FText::Format(LOCTEXT("FloorHint","{0}°  ·  按住 Alt 吸附或原址补建  ·  Shift + 滚轮调高 +{1} 厘米  ·  Ctrl + 滚轮缩放"),
                    Input.Turns * 15, Input.LiftSteps * Tuning(*Walker->GetWorld()).LiftStepCm);
        }
        else if (Part == EPart::Wall)
            BrushHint = FText::Format(LOCTEXT("WallEdge","第 {0} 层  ·  边 {1}/4  ·  相对朝向 {2}°  ·  R / 滚轮转 {3}°  ·  Alt 边缘吸附"),
                int32(Plan.Level) + 1, Plan.Slot + 1, Plan.Slot * 90, TurnStep(Part));
        else if (const int32 Count = SlotCount(Part))
            BrushHint = FText::Format(LOCTEXT("SnapSlot","第 {0} 层  ·  {1} {2}/{3}  ·  Shift + 滚轮原地转向 {4}°"),
                int32(Plan.Level) + 1, Part == EPart::Post ? (Plan.Slot < 4 ? INVTEXT("角柱") : INVTEXT("边中柱")) :
                    INVTEXT("接点"), Plan.Slot % Count + 1, Count, Input.Rotation * 15);
        else if (Part == EPart::Stairs)
            BrushHint = LOCTEXT("StairsHint","已对齐楼梯口  ·  方向由开口固定");
        else if (Part == EPart::Fence)
            BrushHint = FText::Format(LOCTEXT("FenceHint","{0}  ·  滚轮转向 {1}°  ·  按住 Alt 吸附"),
                Request.TargetId ? INVTEXT("已接到墙端") : INVTEXT("自由放置"), Input.Turns * 15);
        else if (Part == EPart::Decor)
            BrushHint = FText::Format(LOCTEXT("DecorHint","第 {0} 层  ·  {1}  ·  {2}°  ·  按住 Alt 对齐"),
                int32(Plan.Level) + 1, Plan.GuideId ? INVTEXT("轴线对齐") : INVTEXT("自由放置"), Input.Turns * 15);
        else
            BrushHint = FText::Format(LOCTEXT("CoverHint","第 {0} 层顶面  ·  滚轮转向 {1}°  ·  {2}"),
                int32(Plan.Level) + 1, Input.Rotation * 15, Part == EPart::StairDeck ?
                    INVTEXT("按箭头选择上楼方向") : INVTEXT("覆盖整块地基"));
    }
    else
    {
        if (!Detail.IsEmpty()) BrushHint = Detail;
        else if (Result == EPlacement::Uneven && Part == EPart::Foundation && Request.TargetId)
            BrushHint = LOCTEXT("UnevenSnap","相邻地面高差过大  ·  换一侧拼接，或用 Shift + 滚轮调高首块地基");
        else if (bFree && ((Part == EPart::Foundation && (Result == EPlacement::Occupied || Result == EPlacement::Blocked)) ||
            (Part == EPart::Wall && Result == EPlacement::NeedFloor) || (Part == EPart::Fence && Result == EPlacement::Blocked)))
            BrushHint = INVTEXT("请按住 Alt 对齐相邻构件或已拆地基原址");
        else if (Part == EPart::Stairs && (Result == EPlacement::NeedFloor || Result == EPlacement::NeedSupport))
            BrushHint = LOCTEXT("NeedStairDeck","请先建造楼梯口板，再瞄准开口边缘");
        else if (bHasPose && SlotCount(Part))
            BrushHint = FText::Format(LOCTEXT("BlockedSlot","接点 {0}/{1}  ·  {2}  ·  R 换位"),
                Plan.Slot % SlotCount(Part) + 1, SlotCount(Part), PlacementMessage(Result));
        else BrushHint = PlacementMessage(Result);
    }

    if (!bHasPose) return Buildings.HidePreview();
    Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan,
        Result == EPlacement::Ready ? EOutline::Ready : EOutline::Blocked);
    if (Preferences->On(GH::Options::EId::Guides) && Plan.GuideId && !bFree)
    {
        const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
        const auto* Reference = State ? State->GetHomePieces().FindByPredicate(
            [&](const FPiece& Piece) { return Piece.Id == Plan.GuideId && Piece.Fixed(); }) : nullptr;
        if (Reference)
            Buildings.ShowAlignment(*Camera.Get(), TerrainMaterial.Get(), *Reference, Plan);
    }
}

void SGHPlanetView::AimWall(FVector Eye, FVector Aim, FGHBuildRequest* Start)
{
    using namespace GH::Building;
    FPiece Plan;
    FGHBuildRequest Request;
    const auto Result = Walker->PreviewWall(StrokeStart ? StrokeStart->Eye : Eye,
        StrokeStart ? StrokeStart->Aim : Aim, Aim, ActionMode, Plan, Request, nullptr,
        ActionMode == EGHBuildAction::Cut ? Opening : EOpening::Free);
    if (Start) *Start = Request;
    BuildPreview.Reset();
    // 从空闲地基起墙时，同一个地基 ID 下还要锁住按下时的那条边。
    if (StrokeStart && Request.TargetId && (StrokeStart->TargetId != Request.TargetId || StrokeStart->Slot != Request.Slot ||
        StrokeStart->PlacementRevision != Request.PlacementRevision ||
        StrokeStart->Revision != Request.Revision || StrokeStart->TerrainRevision != Request.TerrainRevision))
    {
        BrushHint = PlacementMessage(EPlacement::Stale);
        return Buildings.HidePreview();
    }
    const bool bRemoving = RemovesCells();
    if (Plan.Cells.IsEmpty())
    {
        if (Result != EPlacement::Miss) BrushHint = PlacementMessage(Result);
        else if (IsOpening()) BrushHint = LOCTEXT("AimOpening","瞄准完整墙面  ·  滚轮换形状  ·  左键开洞");
        else if (!Request.TargetId && IsGridTool() && !bRemoving)
            BrushHint = LOCTEXT("GridStart","从地基顶面的空闲边缘起墙，或沿已有墙面向上和两侧各延伸 8 格");
        else if (ActionMode == EGHBuildAction::Line)
            BrushHint = LOCTEXT("AimLine","连铺  ·  单击铺一格，或沿墙边向上拖出支撑");
        else if (ActionMode == EGHBuildAction::Fill)
            BrushHint = LOCTEXT("AimFill","框填  ·  从墙边拖到对角，填满相连的空格");
        else if (ActionMode == EGHBuildAction::Erase)
            BrushHint = LOCTEXT("AimErase","框擦  ·  拖到对角，擦除框内墙格");
        else if (!Request.TargetId) BrushHint = LOCTEXT("AimWall","瞄准墙面，按住左键拖动，松开提交");
        else BrushHint = bRemoving ? LOCTEXT("NoWall","瞄准墙上仍有材料的位置") : LOCTEXT("NoGap","从残墙边缘向缺口补墙");
        return Buildings.HidePreview();
    }
    EOutline Style = EOutline::Blocked;
    if (Result == EPlacement::Ready)
    {
        BuildPreview = Request;
        Style = bRemoving ? EOutline::Cut : EOutline::Ready;
        int32 Changed = 0;
        for (uint8 Cell : Plan.Cells) Changed += Cell;
        const FText Action = IsGridTool() ? GridModeName() : bRemoving ? LOCTEXT("Cut","切除") : LOCTEXT("Patch","补回");
        BrushHint = IsOpening() ? FText::Format(LOCTEXT("OpenWall","左键切除 {0} 格  ·  滚轮换形状"), Changed) :
            FText::Format(LOCTEXT("WallChanges","{0} {1} 格  ·  按住左键拖动，松开提交"), Action, Changed);
    }
    else BrushHint = PlacementMessage(Result);
    Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, Style);
}

#undef LOCTEXT_NAMESPACE

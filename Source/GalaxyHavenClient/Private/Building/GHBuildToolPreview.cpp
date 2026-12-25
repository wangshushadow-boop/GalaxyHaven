#include "Planet/SGHPlanetView.h"
#include "Building/GHBuildText.h"
#include "Building/GHWinch.h"
#include "Building/GHPartShape.h"
#include "GameFramework/PlayerController.h"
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
    Construction.Outlines.Clear();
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
    case EGHBuildAction::MaterialSwap: AimMaterialSwap(Eye, Aim); break;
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
    FVector Marker = FVector::ZeroVector;
    auto Result = Walker->PreviewJoint(Eye, Aim, JointIndex, Plan, Request, &Marker);
    JointCount = Plan.Kind == EPart::Module ? FMath::Max(1,Plan.SupportCount()) : 2;
    if (JointIndex >= JointCount)
    {
        JointIndex = 0;
        Result = Walker->PreviewJoint(Eye, Aim, JointIndex, Plan, Request, &Marker);
    }
    if (Result != EPlacement::Ready && Result != EPlacement::BrokenJoint)
    {
        BrushHint = Result == EPlacement::Miss ? LOCTEXT("AimPost","瞄准立柱、跨缝板或拼装件，查看接头") : PlacementMessage(Result);
        return Buildings.HidePreview();
    }
    const bool bReady = Result == EPlacement::Ready;
    // 已断接头仍可查看，切换前不能再次提交。
    if (bReady) BuildPreview = Request;
    if (Plan.Kind != EPart::Post)
    {
        BrushHint = FText::Format(LOCTEXT("SupportJoint","接头 {0}  ·  支撑件 #{1}  ·  {2}"),
            JointCount > 2 ? FText::Format(INVTEXT("{0}/{1}"),Request.JointIndex+1,JointCount) :
                (Request.JointIndex ? INVTEXT("B") : INVTEXT("A")), Request.LowerId,
            bReady ? LOCTEXT("SeverSupport","左键断开连接") : PlacementMessage(Result));
        Buildings.ShowConnection(*Camera.Get(), TerrainMaterial.Get(), Marker, bReady);
        return;
    }
    BrushHint = FText::Format(LOCTEXT("JointStatus","接头 {0}  ·  耐久 {1}/{2}  ·  {3}"),
        JointIndex ? INVTEXT("B") : INVTEXT("A"), JointHealth - Plan.JointDamage(uint8(JointIndex)), int32(JointHealth),
        bReady ? LOCTEXT("StrikeJoint","左键敲击") : PlacementMessage(Result));
    Buildings.ShowJoint(*Camera.Get(), TerrainMaterial.Get(), Plan, uint8(JointIndex));
}

void SGHPlanetView::AimMaterialSwap(FVector Eye, FVector Aim)
{
    using namespace GH::Building;
    FPiece Plan;
    FGHBuildRequest Request;
    const auto Result = Walker->PreviewMaterialSwap(Eye,Aim,PartSpec.Material,Plan,Request);
    if (Result != EPlacement::Ready && Result != EPlacement::Shortage)
    {
        if (Result == EPlacement::NoChange)
            BrushHint = BuildText::Label(TEXT("已是这种材料，请选择其他材料"),TEXT("Same material. Choose a different one"));
        else BrushHint = Result == EPlacement::Invalid || Result == EPlacement::Miss ?
            BuildText::Label(TEXT("瞄准要换料的组合零件"),TEXT("Aim at a piece to change its material")) : BuildText::Reason(Result);
        return Buildings.HidePreview();
    }
    const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
    BrushHint = FText::Format(GH::Building::BuildText::Label(TEXT("保留外形与切口  ·  换成 {0}  ·  {1}"),TEXT("Keep shape and cuts  ·  Use {0}  ·  {1}")),
        BuildText::Material(PartSpec.Material), GH::Pack::ModulePrice(Plan.Spec,1,
            Bag ? &Bag->GetSnapshot().Layout : nullptr));
    if (Result == EPlacement::Ready) BuildPreview = Request;
    Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan,
        BuildPreview ? EOutline::Ready : EOutline::Blocked);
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
    // 从接点按钮预选时尚无宿主，首次命中后才开始约束基面。
    return PreferredSlot != INDEX_NONE && FloorId && (FloorId != Plan.FloorId || HostId != Plan.HostId || Level != Plan.Level);
}

bool SGHPlanetView::FPlacementInput::Track(const GH::Building::FPiece& Plan, const FGHBuildRequest& Request, bool bFree)
{
    if (Plan.Floor.Equals(FTransform::Identity))
    {
        if (FloorId || PreferredSlot == INDEX_NONE) ReleaseSnap();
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
            Input.Rotation, Input.PreferredSlot, Input.GuideId, &Detail,
            AutoLevel, Part == EPart::Module ? PartSpec : FGHPartSpec{});
    };
    auto Result = Preview();
    // 离开手选目标后回到自动选点。相同目标上的占位冲突仍保留红框，不能换到另一边。
    if (Input.ChangedAnchor(Plan))
    {
        Input.ReleaseSnap();
        Result = Preview();
    }
    const bool bHasPose = Input.Track(Plan, Request, bFree);
    if (!bPulling)
    {
        Construction.FocusId = bHasPose ? Plan.FloorId : 0;
        Construction.FocusLevel = Plan.Level;
    }
    if (bHasPose && GH::Debug::Enabled())
        GH::Debug::ObservePlacement(*Walker->GetWorld(), Input.GuideId, Plan.Pose().GetLocation());

    if (Result == EPlacement::Ready)
    {
        BuildPreview = Request;
        if (Part == EPart::Module)
        {
            const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
            const auto* Definition = Module::Find(PartSpec.Shape);
            BrushHint = FText::Format(INVTEXT("{0} · {1}  ·  {2}°  ·  {3}"),
                BuildText::Material(PartSpec.Material),Definition ? BuildText::Shape(*Definition) : FText::GetEmpty(),
                Plan.Rotation * 15, GH::Pack::ModulePrice(PartSpec,1,Bag ? &Bag->GetSnapshot().Layout : nullptr));
        }
        else if (Part == EPart::Foundation)
        {
            if (!Detail.IsEmpty() && !BuildText::English()) BrushHint = Detail;
            else if (Request.TargetId)
                BrushHint = FText::Format(BuildText::Label(TEXT("已对齐地基  ·  {0}"),TEXT("Aligned  ·  {0}")),
                    BuildText::Snap(*Preferences));
            else
                BrushHint = FText::Format(BuildText::Label(TEXT("{0}°  ·  {1}  ·  {2} + 滚轮调高 +{3} 厘米"),
                    TEXT("{0}°  ·  {1}  ·  {2} + wheel to lift +{3} cm")),
                    Input.Turns * 15, BuildText::Snap(*Preferences), Preferences->Label(EKeys::LeftShift),
                    Input.LiftSteps * Tuning(*Walker->GetWorld()).LiftStepCm);
        }
        else if (Part == EPart::Wall)
            BrushHint = FText::Format(BuildText::Label(TEXT("第 {0} 层  ·  边 {1}/4  ·  {2}°  ·  滚轮转 {3}°  ·  {4}"),
                TEXT("Level {0}  ·  Edge {1}/4  ·  {2}°  ·  Wheel to rotate {3}°  ·  {4}")),
                Plan.Level + 1, Plan.Slot + 1, Plan.Slot * 90, TurnStep(Part), BuildText::Snap(*Preferences));
        else if (const int32 Count = SlotCount(Part))
        {
            const auto Anchor = Part != EPart::Post ? BuildText::Label(TEXT("接点"),TEXT("Joint")) :
                Plan.Slot < 4 ? BuildText::Label(TEXT("角柱"),TEXT("Corner")) : BuildText::Label(TEXT("边中柱"),TEXT("Midpoint"));
            BrushHint = FText::Format(BuildText::Label(TEXT("第 {0} 层  ·  {1} {2}/{3}  ·  {4} + 滚轮原地转向 {5}°"),
                TEXT("Level {0}  ·  {1} {2}/{3}  ·  {4} + wheel to rotate {5}°")),
                Plan.Level + 1, Anchor, Plan.Slot % Count + 1, Count, Preferences->Label(EKeys::LeftShift), Input.Rotation * 15);
        }
        else if (Part == EPart::Stairs)
            BrushHint = FText::Format(BuildText::Label(TEXT("{0}起步  ·  {1} 换边  ·  白色入口，金色出口"),
                TEXT("{0} entry  ·  {1} to flip  ·  White entrance, gold exit")),
                Plan.bLeftStairs ? BuildText::Label(TEXT("左侧"),TEXT("Left")) : BuildText::Label(TEXT("右侧"),TEXT("Right")),
                Preferences->Label(EKeys::R));
        else if (Part == EPart::Fence || Part == EPart::Decor)
            BrushHint = FText::Format(INVTEXT("{0}  ·  {1}°  ·  {2}"),
                Request.TargetId || Plan.GuideId ? BuildText::Label(TEXT("已对齐"),TEXT("Aligned")) :
                    BuildText::Label(TEXT("自由放置"),TEXT("Free placement")), Input.Turns * 15, BuildText::Snap(*Preferences));
        else
            BrushHint = FText::Format(BuildText::Label(TEXT("第 {0} 层顶面  ·  {1}°  ·  {2}"),
                TEXT("Above level {0}  ·  {1}°  ·  {2}")),Plan.Level + 1, Input.Rotation * 15,
                Part == EPart::StairDeck ? BuildText::Label(TEXT("按箭头选择上楼方向"),TEXT("Arrow points upstairs")) :
                    BuildText::Label(TEXT("覆盖整块地基"),TEXT("Full tile")));
    }
    else
    {
        if (Part == EPart::Module && Result == EPlacement::Shortage)
        {
            const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
            BrushHint = GH::Pack::ModulePrice(PartSpec,1,Bag ? &Bag->GetSnapshot().Layout : nullptr);
        }
        else if (Part == EPart::Module && (Result == EPlacement::NeedFloor || Result == EPlacement::Miss))
            BrushHint = BuildText::Label(TEXT("瞄准平稳的地面或已有构件的实心面"),
                TEXT("Aim at level ground or a solid face on a placed part"));
        else if (BuildText::English()) BrushHint = BuildText::Reason(Result);
        else if (!Detail.IsEmpty()) BrushHint = Detail;
        else if (Result == EPlacement::Uneven && Part == EPart::Foundation && Request.TargetId)
            BrushHint = FText::Format(INVTEXT("相邻地面高差过大  ·  换一侧，或用 {0} + 滚轮调高首块地基"),Preferences->Label(EKeys::LeftShift));
        else if (bFree && ((Part == EPart::Foundation && (Result == EPlacement::Occupied || Result == EPlacement::Blocked)) ||
            (Part == EPart::Wall && Result == EPlacement::NeedFloor) || (Part == EPart::Fence && Result == EPlacement::Blocked)))
            BrushHint = FText::Format(INVTEXT("需要对齐相邻构件或原址  ·  {0}"), BuildText::Snap(*Preferences));
        else if (Part == EPart::Stairs && (Result == EPlacement::NeedFloor || Result == EPlacement::NeedSupport))
            BrushHint = LOCTEXT("NeedStairDeck","请先建造楼梯口板，再瞄准开口边缘");
        else if (bHasPose && SlotCount(Part))
            BrushHint = FText::Format(INVTEXT("接点 {0}/{1}  ·  {2}  ·  {3} 换位"),
                Plan.Slot % SlotCount(Part) + 1, SlotCount(Part), PlacementMessage(Result),Preferences->Label(EKeys::R));
        else BrushHint = PlacementMessage(Result);
    }

    if (!bHasPose)
    {
        Construction.Outlines.Clear();
        return Buildings.HidePreview();
    }
    const bool bReady = Result == EPlacement::Ready;
    const bool bNearLimit = Plan.LoadRatio >= .85;
    const bool bCanBrace = Plan.SuggestedSlot != INDEX_NONE;
    const EOutline Style = !bReady ? EOutline::Blocked : Part == EPart::Foundation ? EOutline::Base :
        bNearLimit ? EOutline::NearLoad : EOutline::Ready;
    Buildings.ShowPreview(*Camera.Get(), TerrainMaterial.Get(), Plan, Style);
    if (bReady && Plan.LoadRatio >= 0.)
    {
        FString Label = BrushHint.ToString();
        Label.Appendf(TEXT("  ·  %s %d%%"), bNearLimit ? TEXT("接近承载上限") : TEXT("最大负载"),
            int32(FMath::RoundToInt(Plan.LoadRatio*100.)));
        BrushHint = FText::FromString(Label);
    }
    if (bCanBrace)
    {
        FPiece Post;
        Post.Kind = EPart::Post;
        Post.Floor = Plan.Floor;
        Post.Level = Plan.SuggestedLevel;
        Post.Slot = Plan.SuggestedSlot;
        Construction.Outlines.Add(Post, FLinearColor(1.f,.36f,.03f));
        BrushHint = FText::Format(BuildText::Label(TEXT("{0}  ·  可在 {1}F 橙框处补柱"),
            TEXT("{0}  ·  Add a post at the orange outline on level {1}")), BrushHint, Post.Level+1);
    }
    if (Part == EPart::Stairs) Construction.Outlines.MarkStairs(Plan);
    Construction.Outlines.Show(*Camera.Get());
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
        StrokeStart->HostId != Request.HostId || StrokeStart->Level != Request.Level ||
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

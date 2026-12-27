#include "Planet/SGHPlanetView.h"
#include "Building/GHConstructionTarget.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHBuildText.h"
#include "Camera/CameraActor.h"
#include "Engine/GameViewportClient.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/SGHHotbar.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Widgets/SViewport.h"

#define LOCTEXT_NAMESPACE "GHPlanet"

bool SGHPlanetView::HasTerrainTool() const
{
    return bWalking && !Modes.Building() && Walker.IsValid() && GH::Planet::TerrainTool(Walker->HeldItem()).IsSet();
}

bool SGHPlanetView::AimRay(FVector2D Position, FVector& Eye, FVector& Aim) const
{
    // 用实际游戏视口换算物理像素，兼容编辑器嵌入窗口和桌面缩放。
    auto* Client = Player->GetWorld()->GetGameViewport();
    const auto View = Client ? Client->GetGameViewportWidget() : nullptr;
    if (!View) return false;
    const auto& Geo = View->GetCachedGeometry();
    if (!Geo.IsUnderLocation(Position)) return false;
    FVector2D Pixels;
    Client->GetViewportSize(Pixels);
    const FVector2D Pixel = FVector2D(Geo.AbsoluteToLocal(Position)) * Pixels / FVector2D(Geo.GetLocalSize());
    if (!Player->DeprojectScreenPositionToWorld(Pixel.X, Pixel.Y, Eye, Aim)) return false;
    // 临界位置的近裁面可能已越界。施工从实际眼位发射，保留球外命中供红框预览。
    if (!EntryDrag().Pulling() && (Modes.Building() || BlueprintControlsInput()) && Camera.IsValid()) Eye = Camera->GetActorLocation();
    return true;
}

void SGHPlanetView::ApplyTool(FVector2D Position)
{
    const bool bShot = IsShooting();
    if (!Modes.Building() && !bShot)
    {
        // 同一光标处沿用玩家已看到的材料和建筑版本。
        if (!BrushHit || !BrushHit->Pointer.Equals(Position, .25)) AimBrush(Position);
        return SubmitBrush();
    }
    // 试射重新取点。绞盘、接头和爆破只允许提交刚才显示的命中。
    if (bShot) AimBrush(Position);
    if (Walker.IsValid() && Construction.CanApplyAt(Position))
    {
        const int32 Operation = Walker->Construction().SubmitBuild(*Construction.Shown());
        if (bShot) BlockGun.Fired(Operation);
    }
    ClearBuildPreview();
    UpdateBrushMaterial();
}

void SGHPlanetView::AimBrush(FVector2D Position, FGHBuildRequest* Start)
{
    using namespace GH::Planet;
    BrushHit.Reset();
    bCanBrush = false;
    BrushHint = FText::GetEmpty();
    const bool bShot = IsShooting();
    ON_SCOPE_EXIT { UpdateBrushMaterial(); };
    if (!Player.IsValid() || !Walker.IsValid() || (PointerState.IsDragging() && !Construction.Draft().Stroke && !HasTerrainTool())) return ClearBuildPreview();
    // 拖出的泥土只改变当前射线的用途，不能改掉背包下面的工具选择。
    const bool bSoil = Modes.BagOpen() && EntryDrag().Pressed() && GH::Pack::Draggable(EntryDrag().Item);
    const bool bBuildTarget = Modes.Building() && !bSoil;
    if ((bBuildTarget || bShot) && !Camera.IsValid()) return ClearBuildPreview();
    if (bBuildTarget && Construction.Draft().Frozen) return BuildTarget().PreviewStock(*Construction.Draft().Frozen);
    const auto Active = bSoil ? TOptional<ETool>(ETool::Fill) : TerrainTool(Walker->HeldItem());
    if (!bBuildTarget && !bShot && !Active) return ClearBuildPreview();
    // 从世界开始的拖选可跨过工具栏。悬停按钮时不在按钮后取新目标。
    if (!IsMouseLook() && !EntryDrag().Pulling() && !Construction.Draft().Stroke && !IsWorldPoint(Position))
    {
        if (bBuildTarget && Modes.Action() == EGHBuildAction::Place && LastBuildPoint && !Start)
            Position = *LastBuildPoint;
        else return ClearBuildPreview();
    }
    if (bBuildTarget && Modes.Action() == EGHBuildAction::Place && !EntryDrag().Pulling() && !Construction.Draft().Stroke)
        LastBuildPoint = Position;
    if (CurrentDistance > NearCameraCm && bShot)
    {
        BrushHint = LOCTEXT("ReturnToShot","拉近镜头后射击");
        return ClearBuildPreview();
    }
    FVector Eye, Aim;
    const bool bDrag = Construction.Draft().Stroke && GH::Building::FBuildGesture::Moved(PressPoint,Position,
        GH::Debug::Read(Player->GetWorld(),EGHParam::BuildPixels),Preferences->Get(GH::Options::EId::Scale));
    const bool bUsePin = bBuildTarget && !EntryDrag().Pulling() && !bDrag;
    if (!(bUsePin ? PlacementRay(Position,Eye,Aim) : AimRay(Position,Eye,Aim)))
    {
        if (bBuildTarget) BrushHint = GH::Building::BuildText::Label(TEXT("请瞄准可见表面  ·  滚轮缩放"),
            TEXT("Aim at a visible surface  ·  Wheel to zoom"));
        return ClearBuildPreview();
    }
    if (!bShot && !bBuildTarget)
        return AimTerrain(Eye, Aim, Position, Brushes[uint8(Active.GetValue())]);
    BuildTarget().Aim(Modes.Action(), Eye, Aim, Position, bDrag, bShot, Start);
}

GH::Planet::EBrushResult SGHPlanetView::TraceTerrain(FVector& Eye, FVector Aim,
    const FTerrainBrush& Settings, FHitResult& Hit) const
{
    using GH::Planet::EBrushResult;
    const FVector Body = Walker->GetActorLocation();
    const double CameraRange = FVector::Dist(Eye, Body);
    EBrushResult Result = EBrushResult::Miss;
    if (CameraRange <= NearCameraCm)
    {
        Result = Walker->TerrainTool().TraceBrush(Settings, Eye, Aim, Hit);
        if (Hit.bBlockingHit) return Result;
    }

    // 用实际镜头找到最前方的面。远景只回传该面之前的短射线，避免大坐标在网络量化后偏离。
    const double Length = CameraRange + 200. * Terrain->OuterRadius();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(TerrainPointer), false, Walker.Get());
    if (!Walker->GetWorld()->LineTraceSingleByChannel(Hit, Eye, Eye + Aim * Length, ECC_Visibility, Query)) return Result;
    if (FVector::DistSquared(Hit.ImpactPoint, Body) > FMath::Square(Settings.RangeCm)) return EBrushResult::TooFar;
    Eye = Hit.ImpactPoint - Aim * FMath::Min(double(Hit.Distance), FTerrainBrush::ProbeCm);
    return Walker->TerrainTool().TraceBrush(Settings, Eye, Aim, Hit);
}

void SGHPlanetView::AimTerrain(FVector Eye, FVector Aim, FVector2D Position, FTerrainBrush Settings)
{
    using namespace GH::Planet;
    const ETool Tool = Settings.Tool;
    Settings.Tune(Walker->GetWorld());
    const auto* State = Walker->GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || State->Home().Revision() < 0 || !State->Structures().IsReady() || Settings.Revision < 0)
    {
        BrushHint = INVTEXT("正在同步施工现场");
        return;
    }
    FHitResult Hit;
    const EBrushResult Result = TraceTerrain(Eye, Aim, Settings, Hit);
    if (Hit.bBlockingHit)
    {
        // 保留实际工具和原始档位，贴壁切换只影响预览，专服会独立复算。
        const FGHTerrainRequest Request(*State, Settings, Eye, Aim, Hit.ImpactPoint);
        const bool bSurface = Hit.GetComponent() && Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"));
        if (bSurface) Settings.FitSurface(Hit,Aim);
        const uint8 Resource = bSurface ? Terrain->SurfaceMaterial((Hit.ImpactPoint-HomeCenter)/100.,Hit.ImpactNormal)
                                        : uint8(GH::Inventory::ResourceCount);
        BrushHit = FBrushTarget{Request, Position, Settings, bSurface, Resource};
    }
    bCanBrush = Result == EBrushResult::Ready;
    switch (Result)
    {
    case EBrushResult::Miss:
        BrushHint = Tool == ETool::Dig ? INVTEXT("请瞄准地形、树干、落石或建筑") :
            Hit.bBlockingHit ? LOCTEXT("NotGround","请指向地表") : LOCTEXT("NoHit","未对准地面");
        return;
    case EBrushResult::TooFar: BrushHint = FText::Format(LOCTEXT("TooFar", "请靠近目标，施工距离为 {0} 米"), FText::AsNumber(Settings.RangeCm / 100.)); return;
    case EBrushResult::Overlap: BrushHint = LOCTEXT("Overlap", "填土会覆盖角色、树干、岩块或建筑，请调整位置"); return;
    case EBrushResult::Blocked: BrushHint = LOCTEXT("Blocked", "前方有遮挡，请调整位置"); return;
    case EBrushResult::Ready: break;
    }
    if (!BrushHit) { bCanBrush = false; return; }
    if (!BrushHit->bTerrain && Scene.IsValid()) BrushHit->TreeId = Scene->TreeId(Hit.GetComponent());
    const bool bTree = BrushHit->TreeId != INDEX_NONE;
    if (!BrushHit->bTerrain && !bTree)
    {
        if (auto* Rock = Cast<AGHFallenRock>(Hit.GetActor()))
        {
            BrushHit->TargetPiece = INDEX_NONE;
            BrushHit->MovingTarget = Rock;
            BrushHint = INVTEXT("破碎岩块");
            return;
        }
        if (auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor()))
        {
            BrushHit->TargetPiece = Group->GetGroupId();
            BrushHit->MovingTarget = Group;
            BrushHint = INVTEXT("切削建筑残件");
        }
        else if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
            Box && State->Structures().Pieces().IsValidIndex(Box->PieceIndex))
        {
            BrushHit->TargetPiece = State->Structures().Pieces()[Box->PieceIndex].Id;
            BrushHint = INVTEXT("局部拆除");
        }
        else bCanBrush = false;
        return;
    }
    const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
    const bool bFree = !bTree && Bag && Bag->GetSnapshot().bFreeTerrain;
    if (!Bag || !Bag->GetSnapshot().Revision || (Tool != ETool::Fill && !bFree && Bag->IsPending()))
    {
        bCanBrush = false;
        BrushHint = LOCTEXT("WaitInventory","正在同步材料");
        return;
    }
    BrushHit->InventoryRevision = Bag->GetSnapshot().Revision;
    using namespace GH::Inventory;
    if (bTree)
    {
        const auto& Stock = Bag->GetSnapshot();
        const int32 WoodCount = Terrain->TreeWood();
        bCanBrush = Stock.CanReceiveMaterial(Wood) && Stock.Limit(Wood) - Stock.Quantity(Wood) >= WoodCount;
        BrushHint = bCanBrush ? FText::Format(LOCTEXT("ChopTree", "伐木  ·  木材 +{0}"), FText::AsNumber(WoodCount))
                             : LOCTEXT("WoodFull", "木材存放空间不足");
    }
    else if (Tool == ETool::Fill)
        BrushHint = LOCTEXT("FreeFill","填充  ·  不消耗材料");
    else
    {
        const auto Item = BrushHit->Material;
        FString Hint = Item < ResourceCount ? GH::Inventory::MaterialName(Item) : TEXT("");
        if (Settings.Tool == ETool::Tunnel) Hint += FString::Printf(TEXT("   ·   沿瞄准方向开凿 %g 米"),Settings.LengthM);
        if (bFree) Hint += TEXT("   ·   采集无上限");
        BrushHint = FText::FromString(Hint);
    }
}

#undef LOCTEXT_NAMESPACE

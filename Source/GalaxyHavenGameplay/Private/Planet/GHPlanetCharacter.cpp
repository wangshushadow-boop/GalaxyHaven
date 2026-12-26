#include "Planet/GHPlanetCharacter.h"
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHFallenRock.h"
#include "Building/GHBuildingDebris.h"
#include "Planet/GHPlanetMovement.h"
#include "Planet/GHCharacterMesh.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHHandSlots.h"
#include "Inventory/GHItemCatalog.h"
#include "Components/CapsuleComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"

AGHPlanetCharacter::AGHPlanetCharacter(const FObjectInitializer& Initializer)
    : Super(Initializer.SetDefaultSubobjectClass<UGHPlanetMovement>(ACharacter::CharacterMovementComponentName)
        .SetDefaultSubobjectClass<UGHCharacterMesh>(ACharacter::MeshComponentName))
{
    Equipment = CreateDefaultSubobject<UGHEquipmentComponent>(TEXT("Equipment"));
    ActionState = CreateDefaultSubobject<UGHActions>(TEXT("Actions"));
    Vehicle = CreateDefaultSubobject<UGHMountComponent>(TEXT("Mount"));
    Abilities = CreateDefaultSubobject<UAbilitySystemComponent>(TEXT("Abilities"));
    Abilities->SetIsReplicated(true);
    Abilities->SetReplicationMode(EGameplayEffectReplicationMode::Mixed);
    Vitals = CreateDefaultSubobject<UGHVitals>(TEXT("Vitals"));
    bReplicates = true;
    SetReplicateMovement(true);
    bUseControllerRotationYaw = false;
    GetCapsuleComponent()->InitCapsuleSize(35.f, 90.f);
    auto* Movement = GetCharacterMovement();
    Movement->bOrientRotationToMovement = true;
    // UE 蹲下和起身会从类默认对象恢复网格高度，保持双端脚底贴地。
    GetMesh()->SetRelativeLocationAndRotation(FVector(0,0,-90), FRotator(0,-90,0));
    Movement->GetNavAgentPropertiesRef().bCanCrouch = true;
    Movement->SetCrouchedHalfHeight(60.f);
}

void AGHPlanetCharacter::SetSprinting(bool bSprint)
{
    CastChecked<UGHPlanetMovement>(GetCharacterMovement())->bSprinting = bSprint;
}

void AGHPlanetCharacter::SetDebugSprint(float Value)
{
    if (Value == SprintOverride || !HasAuthority() || !GH::Debug::Enabled()) return;
    const auto& Def = GH::Debug::Def(EGHParam::Sprint);
    if (Value != 0.f && (!FMath::IsFinite(Value) || Value < Def.Min || Value > Def.Max)) return;
    SprintOverride = Value;
    OnRep_DebugSprint();
    ForceNetUpdate();
}

void AGHPlanetCharacter::OnRep_DebugSprint()
{
    CastChecked<UGHPlanetMovement>(GetCharacterMovement())->RefreshRules();
}

void AGHPlanetCharacter::SetAiming(bool bAim)
{
    CastChecked<UGHPlanetMovement>(GetCharacterMovement())->bAiming = bAim;
}

void AGHPlanetCharacter::RequestRoll(bool bEnable)
{
    CastChecked<UGHPlanetMovement>(GetCharacterMovement())->bRoll = bEnable;
}

bool AGHPlanetCharacter::HasPendingRoll() const
{
    return CastChecked<UGHPlanetMovement>(GetCharacterMovement())->bRoll;
}

float AGHPlanetCharacter::RollCooldown() const
{
    return CastChecked<UGHPlanetMovement>(GetCharacterMovement())->Step.Cooldown;
}

void AGHPlanetCharacter::OnRep_Traversal()
{
    if (GetLocalRole() == ROLE_AutonomousProxy)
        CastChecked<UGHPlanetMovement>(GetCharacterMovement())->Step.Confirm(Traversal);
    else if (Traversal.Action != EGHTraversal::None)
        Equipment->StopUse();
}

float AGHPlanetCharacter::GetTraversalDuration() const
{
    if (GetLocalRole() == ROLE_SimulatedProxy)
        return Traversal.Action == EGHTraversal::None ? 0.f : Traversal.Duration;
    const auto& Step = CastChecked<UGHPlanetMovement>(GetCharacterMovement())->Step;
    return Step.Action == EGHTraversal::None ? 0.f : Step.Duration;
}

EGHTraversal AGHPlanetCharacter::GetTraversal(float* Phase) const
{
    if (GetLocalRole() == ROLE_SimulatedProxy)
    {
        if (Phase)
        {
            const auto* Game = GetWorld()->GetGameState();
            *Phase = Game ? Traversal.Phase(Game->GetServerWorldTimeSeconds()) : 0.f;
        }
        return Traversal.Action;
    }
    const auto& Step = CastChecked<UGHPlanetMovement>(GetCharacterMovement())->Step;
    if (Phase) *Phase = Step.Action == EGHTraversal::None ? 0.f : Step.Phase();
    return Step.Action;
}

bool AGHPlanetCharacter::GetBackRoll(float Phase, float& Yaw, float& Progress) const
{
    const auto Read = [&](const auto& Move)
    {
        if (Move.Action != EGHTraversal::Roll || !Move.BackRollDegrees) return false;
        Yaw = FMath::DegreesToRadians(FMath::UnwindDegrees(float(Move.BackRollDegrees)-180.f));
        // 对移动步的正弦速度曲线积分，按走过的路程安排收腿、过肩和落脚。
        const float Arc = Move.Curve / UE_PI;
        const float Total = Move.BaseSpeed + 2.f*Arc;
        Progress = Total > UE_SMALL_NUMBER ?
            (Move.BaseSpeed*Phase + Arc*(1.f-FMath::Cos(UE_PI*Phase))) / Total : Phase;
        return true;
    };
    if (GetLocalRole() == ROLE_SimulatedProxy) return Read(Traversal);
    return Read(CastChecked<UGHPlanetMovement>(GetCharacterMovement())->Step);
}

AGHPlanetCharacter* AGHPlanetCharacter::Land(APlayerController& Player, FVector Origin, double RadiusCm)
{
    auto* World = Player.GetWorld();
    if (!World || !Player.HasAuthority() || RadiusCm <= 0) return nullptr;

    const auto* Capsule = GetDefault<AGHPlanetCharacter>()->GetCapsuleComponent();
    const double Height = Capsule->GetScaledCapsuleHalfHeight();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(HomeLanding), true);
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;

    // 先在已有角色身旁找落点，再搜索向阳面的平原。两者使用相同的坡度和胶囊检查。
    const AGHPlanetCharacter* Neighbor = nullptr;
    for (auto It = World->GetPlayerControllerIterator(); It; ++It)
    {
        if (!It->IsValid()) continue;
        Neighbor = Cast<AGHPlanetCharacter>(It->Get()->GetPawn());
        if (Neighbor) break;
    }
    const int32 Nearby = Neighbor ? 8 : 0;
    constexpr int32 Samples = 96;
    for (int32 I = -Nearby; I < 2 * Samples; ++I)
    {
        const int32 Index = I % Samples;
        FVector Up;
        if (I < 0)
        {
            const auto Offset = Neighbor->GetActorRightVector().RotateAngleAxis(45 * (I + Nearby), Neighbor->GetActorUpVector());
            Up = (Neighbor->GetActorLocation() + Offset * 260 - Origin).GetSafeNormal();
        }
        else Up = FRotator(52 - (Index % 8) * 7, (Index / 8) * 11 - 45, 0).Vector();
        FHitResult Hit;
        if (!World->LineTraceSingleByChannel(Hit, Origin + Up * (RadiusCm + 2000), Origin, ECC_Visibility, Query) ||
            !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) continue;
        const double Relief = FVector::Dist(Hit.ImpactPoint, Origin) - RadiusCm;
        if (Up.Dot(Hit.ImpactNormal) < .95 || Relief < -850) continue;
        if (I >= 0 && I < Samples && (Relief < 0 || Relief > 350)) continue;

        const FRotator Facing = FRotationMatrix::MakeFromZX(Up, FVector::UpVector).Rotator();
        const FVector Start = Hit.ImpactPoint + Up * (Height + 12);
        auto* Walker = World->SpawnActor<AGHPlanetCharacter>(Start, Facing, Params);
        if (!Walker) continue;
        Walker->GetCharacterMovement()->SetGravityDirection(-Up);
        if (const auto* Bag = Player.FindComponentByClass<UGHInventoryComponent>())
            Walker->Hands().SetWorn(Bag->GetSnapshot().Layout.Worn(),Bag->GetSnapshot().Layout.SurveyEquipped());
        Player.Possess(Walker);
        if (Player.GetPawn() == Walker)
        {
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven landing: up=%s relief=%.1fcm"), *Up.ToString(), Relief);
            return Walker;
        }
        Walker->Destroy();
        return nullptr;
    }
    return nullptr;
}

void AGHPlanetCharacter::BeginPlay()
{
    Super::BeginPlay();
    LandingPose = GetActorTransform();
    Abilities->InitAbilityActorInfo(this, this);
    // 自主代理在第一帧预测前初始化重力，模拟代理随后接收 UE 的重力方向复制。
    const FVector Down = (GH::Planet::HomeCenter - GetActorLocation()).GetSafeNormal();
    if (!Down.IsNearlyZero()) GetCharacterMovement()->SetGravityDirection(Down);
}

void AGHPlanetCharacter::SetBuildMode(bool bActive)
{
    if (BuildCenter.IsSet() == bActive || !IsLocallyControlled()) return;
    if (bActive) BuildCenter = GetActorLocation();
    else BuildCenter.Reset();
    if (!HasAuthority()) ServerSetBuildMode(bActive, ++BuildSession);
}

void AGHPlanetCharacter::ServerSetBuildMode_Implementation(bool bActive, uint32 Session)
{
    if (!bActive)
    {
        BuildCenter.Reset();
        return;
    }
    // 客户端只请求进入，专服从自身角色取位置。重复进入不移动球心。
    if (!BuildCenter) BuildCenter = GetActorLocation();
    ClientBuildCenter(Session, *BuildCenter);
}

void AGHPlanetCharacter::ClientBuildCenter_Implementation(uint32 Session, FVector Center)
{
    // 进入时立即使用本地预测。快速退出再进入时，忽略上一轮的回包。
    if (BuildCenter && Session == BuildSession) BuildCenter = Center;
}

GH::Building::FBuildArea AGHPlanetCharacter::GetBuildArea() const
{
    return {BuildCenter ? *BuildCenter : GetActorLocation(), GH::Debug::Read(GetWorld(), EGHParam::Reach)};
}

GH::Planet::EBrushResult AGHPlanetCharacter::TraceSite(FVector Eye, FVector Aim, FHitResult& Hit, ESiteTrace Mode) const
{
    using namespace GH::Planet;
    const bool bTerrain = Mode == ESiteTrace::Terrain;
    const UWorld* World = GetWorld();
    const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    const auto* Scene = State ? State->GetHomeScene() : nullptr;
    if (!Scene || !Scene->IsReady() || (!HasAuthority() && !IsLocallyControlled()) || !IsPlayerControlled() ||
        Eye.ContainsNaN() || Aim.ContainsNaN() || !Aim.Normalize()) return EBrushResult::Miss;
    const FVector Body = GetActorLocation();
    GH::Building::FBuildArea Area{Body, 0.};
    double RayLength = 3000.;
    if (bTerrain)
    {
        // 远景地形仍使用命中点前的短射线，距离始终相对当前角色。
        Area.RadiusCm = GH::Debug::Read(World, EGHParam::TerrainReach);
        const double EyeDistanceSq = FVector::DistSquared(Eye,Body);
        if (EyeDistanceSq > FMath::Square(900.)) RayLength = FTerrainBrush::ProbeCm + 2.;
        if (EyeDistanceSq > FMath::Square(Area.RadiusCm + RayLength)) return EBrushResult::Miss;
    }
    else if (Mode == ESiteTrace::Shot)
    {
        // 手持试射枪仅在建造外使用，保留原来的 12 米射程和第三人称机位余量。
        Area.RadiusCm = 1200.;
        if (FVector::DistSquared(Eye,Body) > FMath::Square(Area.RadiusCm + 100.)) return EBrushResult::Miss;
    }
    else
    {
        Area = GetBuildArea();
        if (!Area.Contains(Eye)) return EBrushResult::Miss;
        RayLength = Area.TraceLengthCm();
    }
    // 地表用三角面作为简单碰撞，活动岩块与残件用组合盒。射线和遮挡检查必须一致。
    FCollisionQueryParams Query(SCENE_QUERY_STAT(HomeBrush), !bTerrain, this);
    if (!World->LineTraceSingleByChannel(Hit, Eye, Eye + Aim * RayLength, ECC_Visibility, Query)) return EBrushResult::Miss;
    const FVector Target = Hit.ImpactPoint;
    if (!Area.Contains(Target)) return EBrushResult::TooFar;
    // 建造以鼠标命中的表面为准，不再从角色肩部向墙顶等落点补射。
    if (Mode == ESiteTrace::Construction) return EBrushResult::Ready;
    // 地形和其他工具仍须从角色位置看得到目标。
    const FVector From = Body + GetActorUpVector() * 50;
    // 镜头与肩膀可能看到同一块碎石的不同面，避免目标本身挡住第二条射线。
    if (bTerrain && (Cast<AGHFallenRock>(Hit.GetActor()) || Cast<AGHBuildingDebris>(Hit.GetActor())))
        Query.AddIgnoredActor(Hit.GetActor());
    if (World->LineTraceTestByChannel(From, Target + (From - Target).GetSafeNormal() * 5, ECC_Visibility, Query))
        return EBrushResult::Blocked;
    return EBrushResult::Ready;
}

GH::Building::EPlacement AGHPlanetCharacter::Dismantle(FVector Eye, FVector Aim, GH::Building::FPiece& Plan, bool bCommit)
{
    using namespace GH::Building;
    FGHBuildRequest Request;
    const auto Result = PreviewDismantle(Eye, Aim, Plan, Request);
    if (!bCommit || Result != EPlacement::Ready) return Result;
    if (!HasAuthority()) return EPlacement::Invalid;
    int32 Id = 0;
    return BuildAuthority.IsBound() ? BuildAuthority.Execute(*this, Request, Id) : EPlacement::Invalid;
}

GH::Planet::EBrushResult AGHPlanetCharacter::TraceBrush(GH::Planet::FTerrainBrush Brush, FVector Eye, FVector Aim, FHitResult& Hit) const
{
    using namespace GH::Planet;
    Brush.Tune(GetWorld());
    if (!Brush.IsValid()) return EBrushResult::Miss;
    const auto Result = TraceSite(Eye, Aim, Hit, ESiteTrace::Terrain);
    if (Result != EBrushResult::Ready) return Result;
    if (Brush.Tool == ETool::Dig)
    {
        if (Cast<AGHFallenRock>(Hit.GetActor())) return EBrushResult::Ready;
        if (const auto* Group = Cast<AGHBuildingDebris>(Hit.GetActor()))
            return Group->IsActiveGroup() ? EBrushResult::Ready : EBrushResult::Miss;
        if (const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent()))
        {
            const auto& Parts = GetWorld()->GetGameState<AGHGalaxyGameState>()->GetHomePieces();
            if (!Parts.IsValidIndex(Box->PieceIndex)) return EBrushResult::Miss;
            const auto& Part = Parts[Box->PieceIndex];
            return Part.Fixed() && Part.Owns(Box) && GH::Building::CheckDismantle(*GetWorld(),Part) ==
                GH::Building::EPlacement::Ready ? EBrushResult::Ready : EBrushResult::Blocked;
        }
    }
    if (!Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) return EBrushResult::Miss;

    // 填土时为胶囊和插值误差留出空间，防止角色被埋进新网格。
    if (Brush.Tool == ETool::Fill)
    {
        const FVector Target = Hit.ImpactPoint;
        // 检查现场所有玩家，包括发起者和正在经过施工区域的其他玩家。
        if (GetWorld()->OverlapAnyTestByObjectType(Target, FQuat::Identity, FCollisionObjectQueryParams(ECC_Pawn),
            FCollisionShape::MakeSphere(Brush.RadiusCm() + GH::Debug::Read(GetWorld(), EGHParam::TerrainClearance)))) return EBrushResult::Overlap;
        // 填土不能覆盖已落地的岩块或建筑。
        FCollisionObjectQueryParams Objects(ECC_PhysicsBody);
        Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
        if (GetWorld()->OverlapAnyTestByObjectType(Target, FQuat::Identity, Objects,
            FCollisionShape::MakeSphere(Brush.RadiusCm()))) return EBrushResult::Overlap;
    }
    return EBrushResult::Ready;
}

void AGHPlanetCharacter::Equip(EGHHeldItem Item)
{
    if (Item <= EGHHeldItem::Firearm) EquipEntry(uint8(GH::Pack::HandEntry(Item)));
}

void AGHPlanetCharacter::EquipEntry(uint8 Entry)
{
    using namespace GH::Pack;
    if (!IsLocallyControlled()) return;
    const int32 Version = ItemCatalogVersion();
    if (Entry != uint8(EEntry::Empty))
    {
        const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!Version || !State || State->GetItemCatalogVersion() != Version) return;
    }
    if (!Equipment->CanEquip(HandItem(EEntry(Entry))) || !Equipment->SetHeldEntry(Entry)) return;
    FeedbackUntil = 0;
    bRejected = false;
    // 换装与使用请求保持在同一角色的可靠通道上。
    if (!HasAuthority()) ServerEquip(Entry, Version, ++EquipRequest);
}

void AGHPlanetCharacter::ServerEquip_Implementation(uint8 Entry, int32 CatalogVersion, uint16 Request)
{
    using namespace GH::Pack;
    const int32 Version = ItemCatalogVersion();
    const bool bMatch = Entry == uint8(EEntry::Empty) || (Version && Version == CatalogVersion);
    const bool bAccepted = bMatch && Equipment->CanEquip(HandItem(EEntry(Entry))) &&
        (Entry == Equipment->HeldEntry() || Equipment->SetHeldEntry(Entry));
    if (!bAccepted) ClientRestoreHands(Equipment->HeldEntry(), Request);
#if WITH_DEV_AUTOMATION_TESTS
    if (FParse::Param(FCommandLine::Get(), TEXT("GHItemVariantTest")))
        UE_LOG(LogTemp, Display, TEXT("Equipment authority entry=%u version=%d accepted=%d"),
            uint32(Entry), Version, int32(bAccepted));
#endif
}

void AGHPlanetCharacter::ClientRestoreHands_Implementation(uint8 Entry, uint16 Request)
{
    // 上一次被拒的纠正不能覆盖随后已经预测的换装。
    if (Request == EquipRequest) Equipment->SetHeldEntry(Entry);
}

void AGHPlanetCharacter::ServerEditTerrain_Implementation(uint8 Tool, FVector_NetQuantize10 Eye,
    FVector_NetQuantizeNormal Aim, FVector_NetQuantize10 ExpectedHit, int32 InventoryRevision, uint8 RadiusSteps,
    int32 TuningRevision, int32 TargetPiece, AActor* MovingTarget, int32 BuildVersion)
{
    const auto Active = GH::Planet::TerrainTool(HeldItem());
    if (!Actions().Allows(EGHMotion::Tool))
    {
        ClientBrushResult(false, INVTEXT("请先停止当前动作或下车"));
        return;
    }
    if (!Active || uint8(*Active) != Tool)
    {
        ClientBrushResult(false, NSLOCTEXT("GHPlanet", "WrongTool", "请先装备对应的地形工具"));
        return;
    }
    GH::Planet::FTerrainBrush Brush(*Active,RadiusSteps);
    Brush.Tune(GetWorld());
    if (Brush.Revision != TuningRevision)
    {
        ClientBrushResult(false, INVTEXT("施工参数已变更，请重新瞄准"));
        return;
    }
    if (!Brush.IsValid())
    {
        ClientBrushResult(false, NSLOCTEXT("GHPlanet","InvalidRadius","工具半径超出范围"));
        return;
    }
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now < NextEditTime) return;
    NextEditTime = Now + GH::Debug::Read(GetWorld(), EGHParam::TerrainInterval) / 1000.;
    if (TargetPiece || MovingTarget || BuildVersion)
    {
        FHitResult Hit;
        FText Feedback;
        // 先复核真实射线与命中偏差。由 DrillObject 核对对象、版本和设施保护，保留具体拒绝原因。
        const bool bApplied = HeldItem() == EGHHeldItem::Drill && !ExpectedHit.ContainsNaN() &&
            TraceSite(Eye,Aim,Hit,ESiteTrace::Terrain) == GH::Planet::EBrushResult::Ready &&
            FVector::DistSquared(ExpectedHit,Hit.ImpactPoint) <= FMath::Square(MovingTarget ? 60. : 2.) &&
            DrillObject(Hit,TargetPiece,MovingTarget,BuildVersion,Brush,Feedback);
        if (bApplied) Equipment->StartUse(Hit.ImpactPoint);
        else if (Feedback.IsEmpty()) Feedback = INVTEXT("目标已变化，请重新瞄准");
        ClientBrushResult(bApplied,Feedback);
        return;
    }
    auto* Inventory = GetController() ? GetController()->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    if (!Inventory || (Brush.Tool != GH::Planet::ETool::Fill && !Inventory->GetSnapshot().bFreeTerrain &&
        (InventoryRevision <= 0 || Inventory->GetSnapshot().Revision != InventoryRevision)))
    {
        ClientBrushResult(false, NSLOCTEXT("GHPlanet", "StaleBag", "库存已变化，请重新瞄准施工"));
        return;
    }
    FText Message;
    const bool bSuccess = !EditTerrain(Brush, Eye, Aim, &ExpectedHit, &Message).IsEmpty();
    if (!bSuccess && Message.IsEmpty())
        Message = NSLOCTEXT("GHPlanet", "Rejected", "施工未生效，请检查目标与周围玩家后重试");
    if (bSuccess) Equipment->StartUse(ExpectedHit);
    ClientBrushResult(bSuccess, Message);
}

void AGHPlanetCharacter::ClientBrushResult_Implementation(bool bSuccess, const FText& Message)
{
    bRejected = !bSuccess;
    BrushFeedback = Message;
    FeedbackUntil = GetWorld()->GetTimeSeconds() + GH::Debug::Read(GetWorld(), EGHParam::TerrainFeedback) / 1000.;
}

FText AGHPlanetCharacter::GetBrushFeedback() const
{
    return GetWorld()->GetTimeSeconds() < FeedbackUntil ? BrushFeedback : FText::GetEmpty();
}

TArray<FIntVector> AGHPlanetCharacter::EditTerrain(GH::Planet::FTerrainBrush Brush, FVector Eye, FVector Aim,
    const FVector* ExpectedHit, FText* Feedback)
{
    if (!HasAuthority() || !Actions().Allows(EGHMotion::Tool)) return {};
    Brush.Tune(GetWorld());
    FHitResult Hit;
    const auto Result = TraceBrush(Brush, Eye, Aim, Hit);
    if (Result != GH::Planet::EBrushResult::Ready || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")))
    {
        UE_LOG(LogTemp, Verbose, TEXT("GalaxyHaven terrain rejected tool=%d result=%d"), int32(Brush.Tool), int32(Result));
        return {};
    }
    if (ExpectedHit || HeldItem() == EGHHeldItem::Drill) Brush.FitSurface(Hit,Aim);
    const auto Tool = Brush.Tool;
    // 服务端仍独立求交。只容许射线网络量化带来的小误差，避免斜坡上滑到别的面。
    if (ExpectedHit && (ExpectedHit->ContainsNaN() || FVector::DistSquared(*ExpectedHit, Hit.ImpactPoint) > FMath::Square(2.)))
    {
        UE_LOG(LogTemp, Verbose, TEXT("GalaxyHaven terrain rejected stale target"));
        return {};
    }
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->HomeTerrain) return {};
    auto* Bag = GetController() ? GetController()->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    if (!Bag) return {};
    using namespace GH::Inventory;
    const auto& Stock = Bag->GetSnapshot();
    // 测试阶段所有服都直接回填泥土。填土不读材料余额，不改背包或库存版本。
    const bool bFreeFill = Tool == GH::Planet::ETool::Fill;
    const auto Plan = State->HomeTerrain->PlanBrush(Brush, (Hit.ImpactPoint - GH::Planet::HomeCenter) / 100.0,
        Aim, MAX_int32);
    if (Plan.Samples.IsEmpty()) return {};
    // 游戏线程内同步结算。库存拒绝时尚未改动密度、承重、碰撞或网络队列。
    FText Error;
    if (!bFreeFill && Brush.Harvest > 0 && !Bag->ApplyMaterials(Plan.Amounts, Stock.Revision, Error))
    {
        if (Feedback) *Feedback = Error;
        return {};
    }
    TSet<FIntVector> Points;
    auto Dirty = State->HomeTerrain->CommitBrush(Plan, Points);
    ++State->TerrainRevision;
    if (Feedback && bFreeFill) *Feedback = NSLOCTEXT("GHPlanet","FreeFill","已填充 · 不消耗材料");
    else if (Feedback)
    {
        FString Summary;
        for (int32 I = 0; I < ResourceCount; ++I)
            if (Plan.Amounts[I]) Summary += FString::Printf(TEXT("%s %+d   "), GH::Inventory::MaterialName(I), Plan.Amounts[I]);
        *Feedback = FText::FromString(Summary.TrimEnd());
    }
    auto* Scene = State->GetHomeScene();
    Scene->RefreshTerrain(Dirty);
    Scene->OnTerrainEdited.Broadcast(Points);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven terrain committed player=%s tool=%d samples=%d chunks=%d total=%d radius=%.1fm"),
        *GetName(), int32(Tool), Points.Num(), Dirty.Num(), State->HomeTerrain->GetChanges().Num(), Brush.RadiusM());
    return Dirty;
}

#include "Planet/GHPlanetCharacter.h"
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHFallenRock.h"
#include "Building/GHBuildingDebris.h"
#include "Planet/GHPlanetMovement.h"
#include "Planet/GHCharacterMesh.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Components/CapsuleComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"

AGHPlanetCharacter::AGHPlanetCharacter(const FObjectInitializer& Initializer)
    : Super(Initializer.SetDefaultSubobjectClass<UGHPlanetMovement>(ACharacter::CharacterMovementComponentName)
        .SetDefaultSubobjectClass<UGHCharacterMesh>(ACharacter::MeshComponentName))
{
    Equipment = CreateDefaultSubobject<UGHEquipmentComponent>(TEXT("Equipment"));
    RangedWeapons = CreateDefaultSubobject<UGHRangedComponent>(TEXT("RangedWeapons"));
    ActionState = CreateDefaultSubobject<UGHActions>(TEXT("Actions"));
    Vehicle = CreateDefaultSubobject<UGHMountComponent>(TEXT("Mount"));
    ConstructionState = CreateDefaultSubobject<UGHConstructionComponent>(TEXT("Construction"));
    Winch = CreateDefaultSubobject<UGHWinchComponent>(TEXT("Winch"));
    Terrain = CreateDefaultSubobject<UGHTerrainToolComponent>(TEXT("TerrainTool"));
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

void AGHPlanetCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHPlanetCharacter, Traversal);
    DOREPLIFETIME(AGHPlanetCharacter, SprintOverride);
}

void AGHPlanetCharacter::PossessedBy(AController* NewController)
{
    Super::PossessedBy(NewController);
    Abilities->InitAbilityActorInfo(this, this);
    if (auto* Bag = NewController->FindComponentByClass<UGHInventoryComponent>())
    {
        const auto& Layout = Bag->GetSnapshot().Layout;
        Hands().SetWorn(Layout.Worn(), Layout.SurveyEquipped());
        Bag->WearChanged.BindUObject(&Hands(), &UGHEquipmentComponent::SetWorn);
        Ranged().SetArrowAvailability(Bag->ArrowCount() > 0);
        Bag->ArrowAvailabilityChanged.BindUObject(&Ranged(), &UGHRangedComponent::SetArrowAvailability);
    }
    // 旅程进度归控制器。替换角色时只恢复已学技能，不重复扣费。
    const auto* Journey = NewController->FindComponentByClass<UGHJourney>();
    if (Journey)
        for (const int32 Id : Journey->State().Skills.Learned) LearnDash(Id);
}

void AGHPlanetCharacter::OnRep_Controller()
{
    Super::OnRep_Controller();
    if (!IsLocallyControlled()) Construction().ResetSession();
    Abilities->InitAbilityActorInfo(this, this);
}

void AGHPlanetCharacter::ServerPickUp_Implementation(AGHGroundItem* Item, int32 DrawRequest)
{
    // 旧拾取请求不能取消之后才开始的拉弓。
    if (Ranged().DrawingBow() && Ranged().BowRequest() != DrawRequest) return;
    auto* Bag = GetController() ? GetController()->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    if (!Bag || !Bag->PickUp(Item)) return;
    Ranged().CancelBow();
    Hands().ShowGesture(EGHWorkGesture::Pickup);
}

void AGHPlanetCharacter::UnPossessed()
{
    if (auto* Bag = GetController() ? GetController()->FindComponentByClass<UGHInventoryComponent>() : nullptr)
    {
        if (Bag->WearChanged.IsBoundToObject(&Hands())) Bag->WearChanged.Unbind();
        if (Bag->ArrowAvailabilityChanged.IsBoundToObject(&Ranged())) Bag->ArrowAvailabilityChanged.Unbind();
    }
    Construction().ResetSession();
    SetDebugSprint(0.f);
    CancelActions();
    WinchTool().Release(TEXT("unpossessed"));
    Super::UnPossessed();
}

GH::Planet::EBrushResult AGHPlanetCharacter::TraceSite(FVector Eye, FVector Aim, FHitResult& Hit, ESiteTrace Mode) const
{
    using namespace GH::Planet;
    const bool bTerrain = Mode == ESiteTrace::Terrain;
    const UWorld* World = GetWorld();
    const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    const auto* Scene = State ? State->Home().Scene() : nullptr;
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
        Area = Construction().GetBuildArea();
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

void AGHPlanetCharacter::ShowToolFeedback(bool bSuccess, const FText& Message, double Duration)
{
    bRejected = !bSuccess;
    ToolFeedback = Message;
    FeedbackUntil = GetWorld()->GetTimeSeconds() + Duration;
}

FText AGHPlanetCharacter::GetToolFeedback() const
{
    return GetWorld()->GetTimeSeconds() < FeedbackUntil ? ToolFeedback : FText::GetEmpty();
}

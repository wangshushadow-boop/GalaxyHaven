#include "Planet/GHPlanetCharacter.h"
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetMovement.h"
#include "Planet/GHCharacterMesh.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
#include "Components/CapsuleComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Planet/GHPlanetFrame.h"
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
    JumpMaxCount = 2;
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

void AGHPlanetCharacter::RequestClimbJump(bool bEnable)
{
    CastChecked<UGHPlanetMovement>(GetCharacterMovement())->bClimbJump = bEnable;
}

void AGHPlanetCharacter::CheckJumpInput(float DeltaTime)
{
    // 两次按下可能落在相邻移动包。单帧起跳不能被 UE 当作上一次的持续施力。
    if (bPressedJump && GetJumpMaxHoldTime() <= 0.f) bWasJumping = false;
    Super::CheckJumpInput(DeltaTime);
}

void AGHPlanetCharacter::OnJumped_Implementation()
{
    Super::OnJumped_Implementation();
    // 仅记录实际起跳，客户端重放已预测的移动步时不重新计时。
    if (JumpCurrentCount == 2 && !bClientUpdating)
        AirJumpStarted = GetWorld()->GetTimeSeconds();
}

void AGHPlanetCharacter::ResetJumpState()
{
    Super::ResetJumpState();
    if (!JumpCurrentCount && GetLocalRole() != ROLE_SimulatedProxy) AirJumpStarted = -1.;
}

float AGHPlanetCharacter::AirJumpAge() const
{
    if (AirJumpStarted < 0. || !GetCharacterMovement()->IsFalling()) return -1.f;
    const auto* World = GetWorld();
    const auto* Game = World->GetGameState();
    // 操作者立即使用预测时间，旁观者按专服时间定位动作相位。
    const double Now = GetLocalRole() == ROLE_SimulatedProxy && Game ?
        Game->GetServerWorldTimeSeconds() : World->GetTimeSeconds();
    return float(Now - AirJumpStarted);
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
    const auto& Step = CastChecked<UGHPlanetMovement>(GetCharacterMovement())->Step;
    const bool bRemote = GetLocalRole() == ROLE_SimulatedProxy;
    const auto Action = bRemote ? Traversal.Action : Step.Action;
    if (Phase)
    {
        // 每上升一米交替踏步一周。受阻时手脚停在原处，旁观者沿用复制的位置。
        if (Action == EGHTraversal::Climb)
            *Phase = float(FMath::Frac(GH::Planet::FrameFor(GetWorld()).ToLocal(GetActorLocation()).Size()));
        else if (bRemote)
        {
            const auto* Game = GetWorld()->GetGameState();
            *Phase = Game ? Traversal.Phase(Game->GetServerWorldTimeSeconds()) : 0.f;
        }
        else *Phase = Action == EGHTraversal::None ? 0.f : Step.Phase();
    }
    return Action;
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

AGHPlanetCharacter* AGHPlanetCharacter::Land(APlayerController& Player, const UGHPlanetInstance& Instance,
    FVector FocusCm)
{
    auto* World = Player.GetWorld();
    const auto Field = Instance.Terrain();
    if (!World || !Player.HasAuthority() || Instance.GetWorld() != World || !Field) return nullptr;
    const auto& Coordinates = Instance.Frame();

    const auto* Capsule = GetDefault<AGHPlanetCharacter>()->GetCapsuleComponent();
    const double Height = Capsule->GetScaledCapsuleHalfHeight();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(HomeLanding), true);
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;

    // 后到玩家优先靠近队友。台地上先用预留的两个位置，再逐圈搜索未被施工占用的地面。
    const auto& Sites = Field->Landmarks();
    const AGHPlanetCharacter* Neighbor = nullptr;
    for (auto It = World->GetPlayerControllerIterator(); It; ++It)
    {
        if (!It->IsValid()) continue;
        const auto* Peer = It->Get()->GetPawn<AGHPlanetCharacter>();
        if (Peer && Peer->Health() > 0 && FVector::DistSquared(Peer->GetActorLocation(), FocusCm) <= FMath::Square(400.))
        {
            Neighbor = Peer;
            break;
        }
    }
    TArray<FVector, TInlineAllocator<72>> Spots;
    if (Neighbor)
    {
        const FVector Local = Coordinates.ToLocal(Neighbor->GetActorLocation());
        if (FVector::DistSquared(Local, Sites.Landing[1]) <= FMath::Square(4.)) Spots.Add(Sites.Landing[1]);
        for (int32 I = 0; I < 8; ++I)
            Spots.Add(Local + Neighbor->GetActorRightVector().RotateAngleAxis(I * 45., Neighbor->GetActorUpVector()) * 2.6);
    }
    const int32 Nearby = Spots.Num();
    for (FVector Slot : Sites.Landing) Spots.Add(Slot);
    const FVector Normal = Sites.Plateau.GetSafeNormal();
    const FVector Forward = FVector::VectorPlaneProject(Sites.Pass - Sites.Plateau, Normal).GetSafeNormal();
    // 先找台地外沿。整片台地已建满或被挖空时，再向外围找安全地面。
    for (double Distance : {6., 4., 2., 9., 12., 16., 24.})
    for (int32 I = 0; I < 8; ++I)
        Spots.Add(Sites.Plateau + Forward.RotateAngleAxis(I * 45., Normal) * Distance);

    for (int32 I = 0; I < Spots.Num(); ++I)
    {
        const FVector Up = Spots[I].GetSafeNormal();
        // 只选外层地表。采空后射线不得穿过洞口，把角色放到远低于天然表面的洞底。
        const double Floor = Field->Radius() + Field->SurfaceHeight(Up);
        FHitResult Hit;
        // 只在双方已核对的球内探地，给胶囊留余量。远端高空填土不扩大本次射线。
        const FVector Top = Coordinates.ToWorld(Up * FMath::Min(Field->OuterRadius() + 1., Floor + 16.));
        const FVector Bottom = Coordinates.ToWorld(Up * (Floor - 2.));
        constexpr double Limit = (GH::Planet::LandingRadiusM - 3.) * 100.;
        if (FVector::DistSquared(Top, FocusCm) > Limit * Limit ||
            FVector::DistSquared(Bottom, FocusCm) > Limit * Limit) continue;
        if (!World->LineTraceSingleByChannel(Hit, Top, Bottom, ECC_Visibility, Query) ||
            !Hit.GetComponent() || !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) ||
            Up.Dot(Hit.ImpactNormal) < .95) continue;
        const FVector Start = Hit.ImpactPoint + Up * (Height + 12);
        if (I < Nearby && FVector::DistSquared(Start, Neighbor->GetActorLocation()) > FMath::Square(400.)) continue;
        const FRotator Facing = FRotationMatrix::MakeFromZX(Up, Sites.Pass).Rotator();
        if (World->OverlapBlockingTestByChannel(Start, Facing.Quaternion(), Capsule->GetCollisionObjectType(),
            Capsule->GetCollisionShape(), Query, FCollisionResponseParams(Capsule->GetCollisionResponseToChannels()))) continue;
        auto* Walker = World->SpawnActor<AGHPlanetCharacter>(Start, Facing, Params);
        if (!Walker) continue;
        Walker->GetCharacterMovement()->SetGravityDirection(Coordinates.GravityAt(Start));
        Player.Possess(Walker);
        if (Player.GetPawn() == Walker)
        {
            const double Relief = (Coordinates.ToLocal(Hit.ImpactPoint).Size() - Field->Radius()) * 100.;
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
    const FVector Down = GH::Planet::FrameFor(GetWorld()).GravityAt(GetActorLocation());
    if (!Down.IsNearlyZero()) GetCharacterMovement()->SetGravityDirection(Down);
}

void AGHPlanetCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHPlanetCharacter, Traversal);
    DOREPLIFETIME_CONDITION(AGHPlanetCharacter, AirJumpStarted, COND_SimulatedOnly);
    DOREPLIFETIME(AGHPlanetCharacter, SprintOverride);
}

void AGHPlanetCharacter::PossessedBy(AController* NewController)
{
    Super::PossessedBy(NewController);
    Abilities->InitAbilityActorInfo(this, this);
    if (auto* Bag = NewController->FindComponentByClass<UGHInventoryComponent>())
    {
        const auto& Layout = Bag->GetSnapshot().Layout;
        Hands().SetWorn(Layout.Worn(), Layout.BonusSlots() > 0);
        Bag->WearChanged.BindUObject(&Hands(), &UGHEquipmentComponent::SetWorn);
        Ranged().SetArrowAvailability(Bag->ArrowCount() > 0);
        Bag->ArrowAvailabilityChanged.BindUObject(&Ranged(), &UGHRangedComponent::SetArrowAvailability);
    }
    const auto* Session = NewController->FindComponentByClass<UGHPlayerSession>();
    TConstArrayView<int32> Learned;
    if (Session && Session->IsBound()) Learned = Session->State().Skills.Learned;
    if (!RestoreSkills(Learned))
        UE_LOG(LogTemp, Error, TEXT("技能簿恢复失败，已撤销本角色的学习能力 owner=%s pawn=%s"),
            *NewController->GetName(), *GetName());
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
    if (Ranged().DrawingBow() && Ranged().BowRequest() != DrawRequest) return ClientPickupFailed(EGHResult::Stale);
    auto* Bag = GetController() ? GetController()->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    if (!Bag || GetController()->GetPawn() != this) return ClientPickupFailed(EGHResult::Stale);
    const auto Result = Bag->PickUp(Item);
    if (Result != EGHResult::Success) return ClientPickupFailed(Result);
    Ranged().CancelBow();
    Hands().ShowGesture(EGHWorkGesture::Pickup);
}

void AGHPlanetCharacter::ClientPickupFailed_Implementation(EGHResult Result)
{
    ShowToolFeedback(false, GH::Interaction::Failure(GH::Interaction::EVerb::PickUp, Result), 2.);
}

void AGHPlanetCharacter::UnPossessed()
{
    TransferUntil = 0.;
    bReturnNearby = false;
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

#include "Planet/GHPlanetCharacter.h"
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetInstance.h"
#include "Planet/GHPlanetMovement.h"
#include "Planet/GHCharacterMesh.h"
#include "Inventory/GHInventoryComponent.h"
#include "Home/GHHome.h"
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
    ActionState = CreateDefaultSubobject<UGHActions>(TEXT("Actions"));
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

AGHExplorerCharacter::AGHExplorerCharacter(const FObjectInitializer& Initializer)
    : Super(Initializer)
{
    RangedWeapons = CreateDefaultSubobject<UGHRangedComponent>(TEXT("RangedWeapons"));
    Vehicle = CreateDefaultSubobject<UGHMountComponent>(TEXT("Mount"));
    FlightPack = CreateDefaultSubobject<UGHAntiGravity>(TEXT("AntiGravity"));
    ConstructionState = CreateDefaultSubobject<UGHConstructionComponent>(TEXT("Construction"));
    Winch = CreateDefaultSubobject<UGHWinchComponent>(TEXT("Winch"));
    Terrain = CreateDefaultSubobject<UGHTerrainToolComponent>(TEXT("TerrainTool"));
}

bool AGHPlanetCharacter::HasGroundSupport(float Clearance) const
{
    const auto* Movement = GetCharacterMovement();
    // 地形或地基可能刚被移除，沿当前球面重力重新检测脚下支撑，不使用上帧缓存。
    const auto* Capsule = GetCapsuleComponent();
    const FVector Position = Capsule->GetComponentLocation();
    FFindFloorResult Floor;
    Movement->FindFloor(Position, Floor, false);
    if (!Floor.IsWalkableFloor() || Floor.GetDistanceToFloor() > Clearance) return false;

    return GH::Planet::CapsuleFits(*GetWorld(), *Capsule, Position, Capsule->GetComponentQuat(),
        FCollisionQueryParams(SCENE_QUERY_STAT(GroundClearance), false, this));
}

bool AGHPlanetCharacter::CrossesFlightExclusion(FVector From, FVector To) const
{
    // 半高覆盖胶囊两端及沿球面转向时的全部姿态，静止和连续位移使用同一边界。
    return GH::Planet::CrossesProtected(*GetWorld(), From, To, GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
}

bool AGHPlanetCharacter::CanFlyHere() const
{
    const auto& World = *GetWorld();
    const auto Site = GH::Planet::Role(World);
    return (Site == EGHPlanetRole::Resource || Site == EGHPlanetRole::Home) &&
        !CrossesFlightExclusion(GetActorLocation(), GetActorLocation()) &&
        GH::Home::Allowed(*this, EGHHomeRight::Visit);
}

bool AGHPlanetCharacter::CanTakeOff() const
{
    const auto& Move = *GetCharacterMovement();
    return HasAuthority() && GetNetMode() == NM_DedicatedServer && IsPlayerControlled() &&
        GetController()->GetPawn() == this && Move.IsMovingOnGround() && !Move.bWantsToCrouch && !bIsCrouched &&
        Actions().Allows(EGHMotion::Jump) && !Actions().HasMeleeWork() && !IsDrawingBow() &&
        !IsReloading() && !Hands().IsCarrying() && (!Winch || !Winch->State().A.Id) && HasGroundSupport(6.f);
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

AGHExplorerCharacter* AGHExplorerCharacter::Land(APlayerController& Player, const UGHPlanetInstance& Instance,
    FVector FocusCm)
{
    auto* World = Player.GetWorld();
    const auto Field = Instance.Terrain();
    if (!World || World->GetNetMode() != NM_DedicatedServer || !Player.HasAuthority() || Instance.GetWorld() != World || !Field) return nullptr;
    const auto& Coordinates = Instance.Frame();

    const auto* Capsule = GetDefault<AGHExplorerCharacter>()->GetCapsuleComponent();
    const double Lift = Capsule->GetScaledCapsuleHalfHeight() + GH::Planet::GroundClearanceCm;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(HomeLanding), true);
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;

    // 预留双人落点优先。备用位只在台地切平面内搜索，逐个复核动态占用。
    const auto& Sites = Field->Landmarks();
    TArray<FVector, TInlineAllocator<18>> Spots;
    for (FVector Slot : Sites.Landing) Spots.Add(Slot);
    const FVector Normal = Sites.Plateau.GetSafeNormal();
    const FVector Forward = (Sites.Plateau - (Sites.Landing[0] + Sites.Landing[1]) * .5).GetSafeNormal();
    for (double Distance : {2.2, 5.})
    for (int32 I = 0; I < 8; ++I)
        Spots.Add(Sites.Plateau + Forward.RotateAngleAxis(I * 45., Normal) * Distance);

    for (const FVector Spot : Spots)
    {
        const FVector Up = Spot.GetSafeNormal();
        // 只选外层地表。采空后射线不得穿过洞口，把角色放到远低于天然表面的洞底。
        const double Floor = Field->Radius() + Field->SurfaceHeight(Up);
        FHitResult Hit;
        // 只在双方已核对的球内探地，给胶囊留余量。远端高空填土不扩大本次射线。
        const double Ceiling = Instance.Role() == EGHPlanetRole::Resource ?
            Sites.Plateau.Size() + GH::Planet::PlateauProbeM : FMath::Min(Field->OuterRadius() + 1., Floor + 16.);
        const FVector Top = Coordinates.ToWorld(Up * Ceiling);
        const FVector Bottom = Coordinates.ToWorld(Up * (Floor - 2.));
        constexpr double Limit = (GH::Planet::LandingRadiusM - 3.) * 100.;
        if (FVector::DistSquared(Top, FocusCm) > Limit * Limit ||
            FVector::DistSquared(Bottom, FocusCm) > Limit * Limit) continue;
        if (!GH::Planet::TraceGround(*World, Hit, Top, Bottom, Query, Up, GH::Planet::LandingMinUp)) continue;
        const FVector Start = Hit.ImpactPoint + Up * Lift;
        const FRotator Facing = FRotationMatrix::MakeFromZX(Up, Forward).Rotator();
        if (!GH::Planet::CapsuleFits(*World, *Capsule, Start, Facing.Quaternion(), Query)) continue;
        auto* Walker = World->SpawnActor<AGHExplorerCharacter>(Start, Facing, Params);
        if (!Walker) continue;
        Walker->GetCharacterMovement()->SetGravityDirection(Coordinates.GravityAt(Start));
        Player.Possess(Walker);
        if (Player.GetPawn() == Walker)
        {
            Walker->LandingPose = FTransform(FRotationMatrix::MakeFromZX(Normal, Forward).ToQuat(),
                Coordinates.ToWorld(Sites.Plateau) + Normal * Lift);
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
    DOREPLIFETIME_CONDITION(AGHPlanetCharacter, ControlEpoch, COND_OwnerOnly);
    DOREPLIFETIME(AGHPlanetCharacter, Traversal);
    DOREPLIFETIME(AGHPlanetCharacter, ShipPhase);
    DOREPLIFETIME_CONDITION(AGHPlanetCharacter, AirJumpStarted, COND_SimulatedOnly);
    DOREPLIFETIME(AGHPlanetCharacter, SprintOverride);
}

bool AGHPlanetCharacter::MatchesControl(uint32 Control) const
{
    const auto* OwnerController = GetController();
    return Control && Control == ControlId() && !IsActorBeingDestroyed() && IsValid(OwnerController) &&
        !OwnerController->IsActorBeingDestroyed() && OwnerController->GetPawn() == this &&
        (HasAuthority() || IsLocallyControlled());
}

void AGHPlanetCharacter::PossessedBy(AController* NewController)
{
    AdvanceControl();
    Super::PossessedBy(NewController);
    const bool bSameOwner = SkillOwner.Get() == NewController;
    if (!bSameOwner)
    {
        Traversal = {};
        Actions().NextSwordParryMs = 0;
    }
    ResetInput(bSameOwner);
    Hands().ReleaseEquipment();
    Abilities->InitAbilityActorInfo(this, this);
    RestoreLoadout(*NewController);
}

void AGHPlanetCharacter::RestoreLoadout(AController& ControllerOwner)
{
    ControlEpoch.Binding = 0;
    TConstArrayView<int32> Learned;
    if (auto* PC = Cast<APlayerController>(&ControllerOwner))
    {
        auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
        const auto Entry = GH::Pack::EEntry(Hands().HeldEntry());
        if (Entry != GH::Pack::EEntry::Empty && (!Bag || !Bag->GetSnapshot().Layout.Has(Entry)))
            Hands().ReleaseEquipment();
        if (Bag) Bag->BindEquipment(*this);
        if (const auto* Session = PC->FindComponentByClass<UGHPlayerSession>(); Session && Session->IsBound())
        {
            ControlEpoch.Binding = Session->BindingId();
            Learned = Session->State().Skills.Learned;
        }
    }
    if (!RestoreSkills(Learned))
        UE_LOG(LogTemp, Error, TEXT("技能簿恢复失败，已撤销本角色的学习能力 owner=%s pawn=%s"),
            *ControllerOwner.GetName(), *GetName());
}

void AGHPlanetCharacter::ResetTraversal()
{
    auto* Move = CastChecked<UGHPlanetMovement>(GetCharacterMovement());
    Move->Step = {};
    Move->bRoll = Move->bClimbJump = false;
    Move->bSprinting = Move->bAiming = Move->bWantsToCrouch = false;
    StopJumping();
    if (Traversal.Cooldown <= 0.f) return;
    const auto* Game = GetWorld()->GetGameState();
    const double Now = Game ? Game->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
    Move->Step.Cooldown = FMath::Clamp(Traversal.Cooldown - float(Now - Traversal.Started), 0.f, Traversal.Cooldown);
}

void AGHPlanetCharacter::ResetInput(bool bSameOwner)
{
    ResetTraversal();
    if (RangedWeapons) RangedWeapons->ResetControl(bSameOwner);
    ResetTools(bSameOwner);
}

void AGHPlanetCharacter::ResetLife()
{
    Traversal = {};
    ResetInput(true);
    Hands().ResetUse();
}

void AGHPlanetCharacter::ResetTools(bool bSameOwner)
{
    if (ConstructionState) ConstructionState->ResetSession(bSameOwner);
    if (Terrain) Terrain->ResetSession(bSameOwner);
    FeedbackUntil = 0.;
    bRejected = false;
}

// 同一角色原地换绑也开启新的输入期。未收到复制的客户端只能发出旧请求。
void AGHPlanetCharacter::RebindPlayer()
{
    if (!HasAuthority() || !IsPlayerControlled()) return;
    AdvanceControl();
    if (ShipPhase == EGHShipPhase::Flying) SetShipPhase(EGHShipPhase::Landing);
    Actions().Clear();
    if (Winch) Winch->Release(TEXT("rebound"));
    ResetInput(true);
    Hands().ResetUse();
    RestoreLoadout(*GetController());
    ForceNetUpdate();
}

void AGHPlanetCharacter::SyncClientBinding()
{
    const auto* PC = Cast<APlayerController>(GetController());
    if (!PC || PC->GetPawn() != this || !ControlEpoch.Binding) return;
    if (auto* Session = PC->FindComponentByClass<UGHPlayerSession>())
        Session->ObserveBinding(ControlEpoch.Binding);
}

void AGHPlanetCharacter::PawnClientRestart()
{
    Super::PawnClientRestart();
    SyncClientBinding();
}

void AGHPlanetCharacter::OnRep_ControlEpoch(const FGHControlState& Previous)
{
    Actions().ResetPrediction();
    ResetInput(false);
    SyncClientBinding();
    Hands().ReleaseEquipment();
    if (Previous.Id) Hands().ResetUse();
}

void AGHPlanetCharacter::OnRep_Controller()
{
    Super::OnRep_Controller();
    if (!IsLocallyControlled())
    {
        if (ControlId() && GetLocalRole() == ROLE_SimulatedProxy)
        {
            ControlEpoch = {};
            if (RangedWeapons) RangedWeapons->LoseControl();
            Hands().LoseControl();
            ResetTools(false);
        }
        Actions().ResetPrediction();
    }
    Abilities->InitAbilityActorInfo(this, this);
}

void AGHPlanetCharacter::ServerPickUp_Implementation(const FGHActionEpoch& Epoch, AGHGroundItem* Item,
    int32 ExpectedCount, int32 DrawRequest)
{
    if (!Epoch.Matches(*this)) return;
    auto* Bag = UGHInventoryComponent::ForPlayer(*this);
    const auto Result = Bag ? Bag->PickUp(Item, ExpectedCount, DrawRequest) : EGHResult::Stale;
    if (!Epoch.Matches(*this)) return;
    if (Result != EGHResult::Success) return ClientPickupFailed(Epoch, Result);
    // 销毁包裹时也可能触发新的操作，只打断发起拾取时的那次拉弓。
    if (!MatchesPickupDraw(DrawRequest)) return;
    if (RangedWeapons) RangedWeapons->CancelBow();
    Hands().ShowGesture(EGHWorkGesture::Pickup);
}

void AGHPlanetCharacter::ClientPickupFailed_Implementation(const FGHActionEpoch& Epoch, EGHResult Result)
{
    if (!Epoch.Matches(*this)) return;
    ShowToolFeedback(false, GH::Interaction::Failure(GH::Interaction::EVerb::PickUp, Result), 2.);
}

void AGHPlanetCharacter::UnPossessed()
{
    TransferUntil = 0.;
    bCombatAI = false;
    if (auto* PC = Cast<APlayerController>(GetController()))
    {
        if (auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>()) Bag->UnbindEquipment(*this);
    }
    // 解除控制立即停动作。原操作者重新接管时只恢复尚未走完的共享闪避冷却。
    const float Remaining = RollCooldown();
    CancelActions();
    if (Remaining > 0.f)
    {
        Traversal.Started = GetWorld()->GetTimeSeconds();
        Traversal.Cooldown = Remaining;
    }
    if (GH::Debug::Enabled())
    {
        Actions().InvincibleLife = Actions().InfiniteStaminaLife = 0;
        SetDebugSprint(0.f);
        // 反重力和飞船已在 CancelActions 中退出，剩下的调试飞行也不能交给下一位。
        if (GetCharacterMovement()->IsFlying()) GetCharacterMovement()->SetMovementMode(MOVE_Falling);
    }
    ResetTools(true);
    Hands().ReleaseEquipment();
    if (RangedWeapons) RangedWeapons->SetArrowAvailability(false);
    if (Winch) Winch->Release(TEXT("unpossessed"));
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

#include "Planet/GHPlanetMovement.h"
#include "Settings/GHRuleDefaults.h"
#include "Planet/GHHomeScene.h"
#include "Building/GHHomeBuilding.h"
#include "Building/GHBuildingSync.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerState.h"

namespace
{
    // 在 UE 扫掠前约束径向高度，保留切向驾驶。已越界的角色仍能下降。
    FVector FlightDelta(const AGHPlanetCharacter& Pawn, FVector From, FVector Delta)
    {
        const auto& World = *Pawn.GetWorld();
        const auto* State = World.GetGameState<AGHGalaxyGameState>();
        const auto Field = State ? State->Planet().Terrain() : nullptr;
        if (!Field) return FVector::ZeroVector;
        const auto& Frame = State->Planet().Frame();
        const double CeilingM = Field->OuterRadius() + (Pawn.IsPiloting() ? 50. : 12.);
        const double Limit = FMath::Max(CeilingM, Frame.ToLocal(From).Size());
        const FVector Target = Frame.ToLocal(From + Delta);
        if (Target.SizeSquared() > Limit * Limit)
            Delta = Frame.ToWorld(Target.GetClampedToMaxSize(Limit)) - From;
        if (Pawn.AntiGravity().Active() && Pawn.CrossesFlightExclusion(From, From + Delta))
            return FVector::ZeroVector;
        return Delta;
    }

    // 根位移不直接驱动胶囊。按出刀阶段限制玩家输入产生的步幅，原地挥击不会自动冲向目标。
    float SwordStepScale(const FGHActionView& Action)
    {
        const auto& F = Action.Frame;
        const float Age = float(Action.AgeMs);
        const float Hit = FMath::Max(1.f,float(F.BeginMs));
        const float End = FMath::Max(Hit+1.f,float(F.EndMs));
        const float Drive = FMath::SmoothStep(0.f,Hit,Age)*(1.f-FMath::SmoothStep(Hit,End+55.f,Age));
        const float Recover = F.PressId || F.QueuedId ? 0.f :
            FMath::SmoothStep(End,FMath::Max(End+1.f,float(F.DurationMs)),Age);
        const bool Heavy = F.Motion == EGHMotion::Heavy;
        // 轻击第二刀基本站定反切，其余刀向前踏步。重击蓄势、落剑时压低速度。
        const float Reach = Heavy ? .48f : F.Combo == 2 ? .24f : .51f;
        const float Settle = Heavy ? .13f : .20f;
        return FMath::Lerp(Settle,Reach,Drive) + Recover*(.65f-Settle);
    }

    class FPlanetMove final : public FSavedMove_Character
    {
    public:
        virtual void SetMoveFor(ACharacter* Character, float Delta, const FVector& Accel,
            FNetworkPredictionData_Client_Character& Data) override
        {
            Super::SetMoveFor(Character, Delta, Accel, Data);
            auto* Move = CastChecked<UGHPlanetMovement>(Character->GetCharacterMovement());
            Flags = (Move->bSprinting ? FLAG_Custom_0 : 0) | (Move->bAiming ? FLAG_Custom_1 : 0) |
                (Move->bRoll ? FLAG_Custom_2 : 0) | (Move->bClimbJump ? FLAG_Custom_3 : 0);
            Epoch = FGHActionEpoch(*CastChecked<AGHPlanetCharacter>(Character));
            Before = Move->Step;
            Rules = Move->Snapshot();
            // 合并移动会回退位置后重演前一帧，不能重复扣减自定义动作的冷却。
            if (Move->bRoll || Move->bClimbJump ||
                Before.Cooldown > 0 || Before.Action != EGHTraversal::None ||
                Move->bWantsToCrouch != Character->bIsCrouched)
                bForceNoCombine = true;
        }

        virtual bool CanCombineWith(const FSavedMovePtr& Other, ACharacter* Character, float MaxDelta) const override
        {
            const auto& Next = static_cast<const FPlanetMove&>(*Other);
            return Epoch == Next.Epoch && Rules == Next.Rules &&
                Super::CanCombineWith(Other, Character, MaxDelta);
        }

        virtual void PrepMoveFor(ACharacter* Character) override
        {
            auto* Move = CastChecked<UGHPlanetMovement>(Character->GetCharacterMovement());
            if (!Epoch.Matches(*CastChecked<AGHPlanetCharacter>(Character))) return;
            Move->UseSnapshot(Rules);
            Super::PrepMoveFor(Character);
            // 短动作恢复历史计时，攀附从服务端校正或上一步重算的结果连续推进。
            const FVector Inward = Move->Step.ClimbDirection();
            Move->Step = Before;
            Move->Step.SetClimb(Inward);
        }

        FGHActionEpoch Epoch;

        virtual uint8 GetCompressedFlags() const override
        {
            return Super::GetCompressedFlags() | Flags;
        }

    private:
        using Super = FSavedMove_Character;
        uint8 Flags = 0;
        FGHTravelStep Before;
        TSharedPtr<const FGHMoveRules> Rules;
    };

    class FPlanetPrediction final : public FNetworkPredictionData_Client_Character
    {
    public:
        using FNetworkPredictionData_Client_Character::FNetworkPredictionData_Client_Character;
        virtual FSavedMovePtr AllocateNewMove() override { return FSavedMovePtr(new FPlanetMove()); }
    };
}

FGHMoveRules::FGHMoveRules(const UGHDebugTuning* Source, float Override)
    : SprintOverride(Override)
{
    Revision = Source ? Source->Revision(EGHParam::Sprint) : 0;
    Sprint = SprintOverride > 0.f ? SprintOverride :
        (Source ? float(Source->Get(EGHParam::Sprint)) : float(GH::Defaults::Sprint));
#define GH_PARAM(Id, ...) Id = Source ? float(Source->Get(EGHParam::Id)) : float(GH::Defaults::Id);
#include "Debug/GHMoveParams.inl"
#undef GH_PARAM
}

void FGHTravelStep::Start(EGHTraversal Type, const FGHMoveRules& Rules, float Stamp, float Delta)
{
    Action = Type;
    BackRollDegrees = 0;
    MoveTime = Stamp;
    FirstDelta = Delta;
    Elapsed = 0;
    Cooldown = Rules.MoveCooldownMs / 1000.f;
    const bool bSlide = Type == EGHTraversal::Slide;
    Duration = (bSlide ? Rules.MoveSlideMs : Rules.MoveRollMs) / 1000.f;
    BaseSpeed = bSlide ? Rules.MoveSlideStart : Rules.MoveRollBase;
    Curve = bSlide ? Rules.MoveSlideEnd : Rules.MoveRollPeak;
}

void FGHTravelStep::Confirm(const FGHTraversalState& State)
{
    // 只修正同一个已核准的移动步。保留本地已推进的时间，不把整个往返延迟重复算入动作。
    if (MoveTime <= 0.f || State.MoveTime != MoveTime || State.Duration <= 0.f) return;
    Duration = State.Duration;
    BaseSpeed = State.BaseSpeed;
    Curve = State.Curve;
    BackRollDegrees = State.BackRollDegrees;
    Cooldown = FMath::Max(0.f, State.Cooldown - FMath::Max(0.f, Elapsed - FirstDelta));
    if (Elapsed >= Duration) Action = EGHTraversal::None;
    else if (State.Action != EGHTraversal::None) Action = State.Action;
}

void FGHTravelStep::SetClimb(const FVector& Inward)
{
    if (Inward.IsZero())
    {
        if (Action == EGHTraversal::Climb) Action = EGHTraversal::None;
        return;
    }
    Action = EGHTraversal::Climb;
    Direction = Inward;
    MoveTime = Duration = 0.f;
    BackRollDegrees = 0;
}

float FGHTravelStep::Speed() const
{
    return Action == EGHTraversal::Slide ? FMath::Lerp(BaseSpeed, Curve, Phase()) :
        BaseSpeed + Curve * FMath::Sin(UE_PI * Phase());
}

float FGHTravelStep::Limit() const
{
    const float Peak = Action == EGHTraversal::Slide ? FMath::Max(BaseSpeed, Curve) : BaseSpeed + Curve;
    return FMath::Max(960.f, Peak);
}

void FGHNetworkMove::ClientFillNetworkMoveData(const FSavedMove_Character& Saved, ENetworkMoveType Type)
{
    FCharacterNetworkMoveData::ClientFillNetworkMoveData(Saved, Type);
    Epoch = static_cast<const FPlanetMove&>(Saved).Epoch;
}

static bool SerializeEpoch(FArchive& Ar, FGHActionEpoch& Epoch)
{
    uint32 Life = uint32(Epoch.Life);
    Ar.SerializeIntPacked(Epoch.Control);
    Ar.SerializeIntPacked(Life);
    Epoch.Life = int32(Life);
    return !Ar.IsError();
}

bool FGHNetworkMove::Serialize(UCharacterMovementComponent& Movement, FArchive& Ar, UPackageMap* Map, ENetworkMoveType Type)
{
    return FCharacterNetworkMoveData::Serialize(Movement, Ar, Map, Type) && SerializeEpoch(Ar, Epoch);
}

void FGHMoveResponse::Capture(const FClientAdjustment& Pending, float TimeStamp, FGHActionEpoch Source,
    const FGHTravelStep& Step)
{
    // UE 可能延后发送。未生成新调整的移动步不能覆盖待发包的代次和攀附方向。
    if (Pending.TimeStamp != TimeStamp) return;
    Epoch = Source;
    Inward = Step.ClimbDirection();
}

bool FGHMoveResponse::Serialize(UCharacterMovementComponent& Movement, FArchive& Ar, UPackageMap* Map)
{
    if (!FCharacterMoveResponseDataContainer::Serialize(Movement, Ar, Map) || !SerializeEpoch(Ar, Epoch)) return false;
    if (IsCorrection())
        NetSerializeOptionalValue(Ar.IsSaving(), Ar, Inward, FVector_NetQuantizeNormal(ForceInitToZero), Map);
    return !Ar.IsError();
}

UGHPlanetMovement::UGHPlanetMovement()
{
    SetNetworkMoveDataContainer(Moves);
    SetMoveResponseDataContainer(Response);
    ApplyRules();
}

const FGHMoveRules& UGHPlanetMovement::Rules() const
{
    static const FGHMoveRules Defaults;
    return Active ? *Active : Defaults;
}

void UGHPlanetMovement::ApplyRules()
{
    const auto& R = Rules();
    MaxWalkSpeed = R.MoveWalk;
    MaxWalkSpeedCrouched = R.MoveCrouch;
    JumpZVelocity = R.MoveJump;
    AirControl = R.MoveAir;
    MaxAcceleration = R.MoveAccel;
    BrakingDecelerationWalking = R.MoveBrake;
    GroundFriction = R.MoveFriction;
    GravityScale = R.MoveGravity;
    RotationRate = FRotator(0, R.MoveTurn, 0);
    SetWalkableFloorAngle(R.MoveSlope);
}

void UGHPlanetMovement::UseSnapshot(const TSharedPtr<const FGHMoveRules>& NewRules)
{
    if (Active == NewRules) return;
    Active = NewRules;
    ApplyRules();
}

void UGHPlanetMovement::BeginPlay()
{
    Super::BeginPlay();
    if (auto* Tuning = GetWorld()->GetSubsystem<UGHDebugTuning>())
    {
        RefreshRules();
        Tuning->Changed.AddUObject(this, &ThisClass::OnTuned);
    }
}

void UGHPlanetMovement::EndPlay(const EEndPlayReason::Type Reason)
{
    if (Active)
        if (auto* Tuning = GetWorld()->GetSubsystem<UGHDebugTuning>()) Tuning->Changed.RemoveAll(this);
    Super::EndPlay(Reason);
}

void UGHPlanetMovement::OnTuned(EGHParam Id)
{
    if (!FCString::Strcmp(GH::Debug::Def(Id).Domain, GH::Debug::Def(EGHParam::Sprint).Domain))
        RefreshRules();
}

void UGHPlanetMovement::RefreshRules()
{
    auto* Tuning = GetWorld()->GetSubsystem<UGHDebugTuning>();
    const auto* Rider = Cast<AGHPlanetCharacter>(CharacterOwner);
    const float Override = Rider ? Rider->DebugSprint() : 0.f;
    if (!Tuning) return;
    // 初次连接时两端版本都可能是 0，但客户端已有的本地基线可能不同。
    const FGHMoveRules Next(Tuning, Override);
    if (Active && *Active == Next) return;

    // 专服按照已经核准的移动时间划分在途旧步。客户端不发送版本，不能选择旧规则。
    if (Active && CharacterOwner && CharacterOwner->HasAuthority() && HasPredictionData_Server())
    {
        const auto* Player = CharacterOwner->GetPlayerState();
        const double RTT = Player ? FMath::Clamp(Player->GetPingInMilliseconds() * .001, 0., .5) : 0.;
        auto* Server = GetPredictionData_Server_Character();
        const double Until = Server->ServerAccumulatedClientTimeStamp + RTT;
        if (Previous.Num() >= 16)
        {
            Previous.Reset();
            Server->bForceClientUpdate = true;
            if (auto* PC = CharacterOwner->GetController())
                if (auto* Peer = PC->FindComponentByClass<UGHDebugComponent>(); Peer && Peer->SessionId())
                    Peer->ClientSnapshot(Tuning->Snapshot(Peer->SessionId()), Peer->CanWrite());
        }
        else if (RTT > 0 && (Previous.IsEmpty() || Previous.Last().Until < Until))
            Previous.Add(FPrevious{Until, Active});
    }
    UseSnapshot(MakeShared<FGHMoveRules>(Next));
    if (!CharacterOwner) return;
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven movement tuning role=%d revision=%d sprint=%.1f roll=%.0f corrections=%d peakCm=%.2f"),
        int32(CharacterOwner->GetLocalRole()), Rules().Revision, Rules().Sprint, Rules().MoveRollMs, Corrections, PeakErrorCm);
}

void UGHPlanetMovement::ServerMove_PerformMovement(const FCharacterNetworkMoveData& MoveData)
{
    const auto* Pawn = Cast<AGHPlanetCharacter>(CharacterOwner);
    if (!Pawn) return;
    for (const auto& Input : Moves.Inputs)
        if (&Input == &MoveData && Input.Epoch.Matches(*Pawn))
        {
            TGuardValue<FGHActionEpoch> Guard(ProcessingEpoch, Input.Epoch);
            return Super::ServerMove_PerformMovement(MoveData);
        }
}

void UGHPlanetMovement::MoveAutonomous(float TimeStamp, float Delta, uint8 Flags, const FVector& Accel)
{
    // 控制器未变时 UE 仍可能重放上一次接管或复活前的移动步。
    const auto* Replay = static_cast<const FPlanetMove*>(GetCurrentReplayedSavedMove());
    if (Replay && !Replay->Epoch.Matches(*CastChecked<AGHPlanetCharacter>(CharacterOwner))) return;
    if (Previous.IsEmpty()) return Super::MoveAutonomous(TimeStamp, Delta, Flags, Accel);
    const double Clock = GetPredictionData_Server_Character()->ServerAccumulatedClientTimeStamp;
    while (!Previous.IsEmpty() && Previous[0].Until <= Clock)
        Previous.RemoveAt(0, 1, EAllowShrinking::No);
    const auto Latest = Active;
    if (!Previous.IsEmpty()) UseSnapshot(Previous[0].Snapshot);
    Super::MoveAutonomous(TimeStamp, Delta, Flags, Accel);
    UseSnapshot(Latest);
}

void UGHPlanetMovement::ServerMoveHandleClientError(float TimeStamp, float Delta, const FVector& Accel,
    const FVector& Location, FMovementBaseInterfaceData* Base, FName Bone, uint8 ClientMode)
{
    const auto* Pawn = Cast<AGHPlanetCharacter>(CharacterOwner);
    if (!Pawn || !ProcessingEpoch.Matches(*Pawn)) return;
    Super::ServerMoveHandleClientError(TimeStamp, Delta, Accel, Location, Base, Bone, ClientMode);
    Response.Capture(GetPredictionData_Server_Character()->PendingAdjustment, TimeStamp, ProcessingEpoch, Step);
}

void UGHPlanetMovement::ClientHandleMoveResponse(const FCharacterMoveResponseDataContainer& MoveResponse)
{
    // 必须先于 UE 确认预测步、修正位置及根运动。同一时间戳可能已属于新控制期或新生命。
    const auto* Pawn = Cast<AGHPlanetCharacter>(CharacterOwner);
    if (&MoveResponse != &Response || !Pawn || !Response.Epoch.Matches(*Pawn)) return;
    Super::ClientHandleMoveResponse(MoveResponse);
}

void UGHPlanetMovement::OnClientCorrectionReceived(FNetworkPredictionData_Client_Character& ClientData,
    float TimeStamp, FVector Location, FVector NewVelocity, FMovementBaseInterfaceData* Base, FName Bone,
    bool bHasBase, bool bRelative, uint8 ServerMode, FVector Gravity)
{
    // UE 已核对移动时间戳。即使没有待重放的输入，也要同步攀附状态。
    Step.SetClimb(Response.Inward.GetSafeNormal());
    if (Active)
    {
        ++Corrections;
        if (ClientData.LastAckedMove.IsValid())
            PeakErrorCm = FMath::Max(PeakErrorCm, FVector::Dist(ClientData.LastAckedMove->SavedLocation, Location));
    }
    Super::OnClientCorrectionReceived(ClientData, TimeStamp, Location, NewVelocity, Base, Bone, bHasBase,
        bRelative, ServerMode, Gravity);
}

FNetworkPredictionData_Client* UGHPlanetMovement::GetPredictionData_Client() const
{
    if (!ClientPredictionData)
        const_cast<UGHPlanetMovement*>(this)->ClientPredictionData = new FPlanetPrediction(*this);
    return ClientPredictionData;
}

void UGHPlanetMovement::ResetPredictionData_Server()
{
    // UE 换控制器时会重置已核准的移动时钟，旧角色的在途快照不能沿用。
    Previous.Reset();
    Response.Epoch = {};
    Super::ResetPredictionData_Server();
}

void UGHPlanetMovement::UpdateFromCompressedFlags(uint8 Flags)
{
    Super::UpdateFromCompressedFlags(Flags);
    bSprinting = (Flags & FSavedMove_Character::FLAG_Custom_0) != 0;
    bAiming = (Flags & FSavedMove_Character::FLAG_Custom_1) != 0;
    bRoll = (Flags & FSavedMove_Character::FLAG_Custom_2) != 0;
    bClimbJump = (Flags & FSavedMove_Character::FLAG_Custom_3) != 0;
}

bool UGHPlanetMovement::ClientUpdatePositionAfterServerUpdate()
{
    // 重放使用历史按键，结束时还原玩家这一帧刚按下或松开的输入。
    const bool Sprint = bSprinting, Aim = bAiming, Roll = bRoll, ClimbJump = bClimbJump;
    const auto Latest = Active;
    const bool bReplayed = Super::ClientUpdatePositionAfterServerUpdate();
    UseSnapshot(Latest);
    bSprinting = Sprint;
    bAiming = Aim;
    bRoll = Roll;
    bClimbJump = ClimbJump;
    return bReplayed;
}

float UGHPlanetMovement::GetMaxSpeed() const
{
    if (IsMovingOnGround() || IsFalling())
    {
        const auto* Pawn = Cast<AGHPlanetCharacter>(CharacterOwner);
        if (Pawn && Pawn->Mount().IsMounted()) return Pawn->Mount().SpeedLimit();
        if (Step.Action == EGHTraversal::Climb) return Rules().MoveClimb;
        if (Step.Action != EGHTraversal::None) return Step.Limit();
        const bool Sword = Pawn && Pawn->HeldItem() == EGHHeldItem::Sword;
        const auto Motion = Pawn ? Pawn->Actions().Current() : EGHMotion::Idle;
        if (Sword && IsMovingOnGround())
        {
            // 校正重放沿用这个移动步记录的限速，避免拿当前刀的相位重演上一刀。
            if (const auto* Replay = GetCurrentReplayedSavedMove()) return Replay->MaxSpeed;
            if (Motion == EGHMotion::Strike || Motion == EGHMotion::Heavy)
            {
                const auto Action = Pawn->Actions().View();
                if (Action.Frame.bSword) return FMath::Min(Super::GetMaxSpeed(),MaxWalkSpeed*SwordStepScale(Action));
            }
        }
        if (Motion == EGHMotion::Charge)
            return FMath::Min(Super::GetMaxSpeed(), MaxWalkSpeed * Rules().MoveCharge);
        if (IsCrouching()) return MaxWalkSpeedCrouched;
        if (bAiming || (Sword && Motion == EGHMotion::Guard)) return Rules().MoveAim;
        if (bSprinting) return Rules().Sprint;
    }
    return Super::GetMaxSpeed();
}

bool UGHPlanetMovement::CanCrouchInCurrentState() const
{
    const auto* Pawn = Cast<AGHPlanetCharacter>(CharacterOwner);
    return Pawn && !Pawn->IsPiloting() && !Pawn->Mount().IsMounted() && Super::CanCrouchInCurrentState();
}

bool UGHPlanetMovement::CanAttemptJump() const
{
    const auto* Pawn = Cast<AGHPlanetCharacter>(CharacterOwner);
    return Pawn && Pawn->Actions().Allows(EGHMotion::Jump) && Super::CanAttemptJump();
}

void UGHPlanetMovement::SetBase(FMovementBaseInterfaceData* Base, FName Bone, bool bNotifyActor)
{
    // 静态地表只参与落脚检测，不将本地网格组件作为移动平台发给其他进程。
    if (Base && Base->IsValid() && Cast<AGHHomeScene>(Base->GetMovementBaseObjectOwner()))
    {
        const auto* Component = Cast<UPrimitiveComponent>(Base->GetMovementBaseObject());
        if (Component && (Component->ComponentHasTag(TEXT("HomeSurface")) ||
            Component->IsA<UGHBuildingBox>())) Base = nullptr;
    }
    Super::SetBase(Base, Bone, bNotifyActor);
}

bool UGHPlanetMovement::EnsureSweep(FVector From, FVector To, double ExtraCm) const
{
    // 模拟代理只跟随复制，不用远端角色的位置扩大本机加载范围。
    if (!CharacterOwner || CharacterOwner->GetLocalRole() == ROLE_SimulatedProxy || !GetWorld()) return true;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State) return true;
    auto* Scene = State->Planet().Scene();
    // 即使本步从蹲姿站起也要容纳完整胶囊和向下探测台阶的距离。
    const double Height = GetDefault<AGHPlanetCharacter>()->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const double Margin = Height + MaxStepHeight + MAX_FLOOR_DIST + ExtraCm;
    if (!Scene || !Scene->EnsureMovement(From, To, Margin)) return false;
    const auto* Player = CharacterOwner->GetController();
    if (!Player || (CharacterOwner->HasAuthority() && !Player->GetNetConnection())) return true;
    const auto* Sync = Player->FindComponentByClass<UGHBuildingSync>();
    return Sync && Sync->Ready() && Sync->Covers(FBox(ForceInit) + From + To, Margin);
}

bool UGHPlanetMovement::MoveUpdatedComponentImpl(const FVector& Delta, const FQuat& NewRotation,
    bool bSweep, FHitResult* OutHit, ETeleportType Teleport)
{
    FVector Travel = Delta;
    if (UpdatedComponent && !Delta.IsZero())
    {
        // 平台带动、贴坡和碰撞滑动可能超出预计的中心轨迹。只对越界的实际位移补查。
        const FVector From = UpdatedComponent->GetComponentLocation();
        const auto* Pawn = IsFlying() ? Cast<AGHPlanetCharacter>(CharacterOwner) : nullptr;
        if (Pawn && (Pawn->AntiGravity().Active() || Pawn->IsPiloting()) && Pawn->GetLocalRole() != ROLE_SimulatedProxy)
            Travel = FlightDelta(*Pawn, From, Delta);
        const FVector To = From + Travel;
        if ((!ReadyCenters.IsValid || !ReadyCenters.IsInsideOrOn(From) || !ReadyCenters.IsInsideOrOn(To)) &&
            !EnsureSweep(From, To, 0.))
        {
            if (OutHit) OutHit->Init();
            bForceNextFloorCheck = true;
            return false;
        }
    }
    return Super::MoveUpdatedComponentImpl(Travel, NewRotation, bSweep, OutHit, Teleport);
}

void UGHPlanetMovement::UpdateClimb(AGHPlanetCharacter& Pawn, bool bWasClimbing)
{
    if (bAiming || IsCrouching() || bWantsToCrouch || Pawn.Mount().IsMounted()) return;
    const FVector Up = -GetGravityDirection();
    const FVector Input = FVector::VectorPlaneProject(Acceleration, Up).GetSafeNormal();
    // 抓墙后沿原方向复核。空中起跳的上升阶段不重新吸附。
    const FVector Toward = bWasClimbing ? Step.Direction : Input;
    const bool bAirborneGrab = !bWasClimbing && IsFalling();
    if (Toward.IsZero() || (bAirborneGrab && Velocity.Dot(Up) > 0.)) return;

    const auto* Capsule = Pawn.GetCapsuleComponent();
    const double Radius = Capsule->GetScaledCapsuleRadius();
    // 首次抓墙在地面和空中都要越过可走台阶，仅续爬时降至小腿高度以便翻越顶沿。
    const double Height = bWasClimbing ? Radius * .45 : MaxStepHeight + 5.;
    const FVector From = Pawn.GetActorLocation() - Up * (Capsule->GetScaledCapsuleHalfHeight() - Height);
    FHitResult Wall;
    if (!GetWorld()->LineTraceSingleByChannel(Wall, From, From + Toward * (Radius + 15.),
        Capsule->GetCollisionObjectType(), FCollisionQueryParams(SCENE_QUERY_STAT(GHClimb), false, &Pawn),
        FCollisionResponseParams(Capsule->GetCollisionResponseToChannels()))) return;
    const auto* Surface = Wall.GetComponent();
    const FVector Normal = Wall.ImpactNormal;
    // 蹬墙后即使斜向转回，只要仍在远离这面墙就不能借力。
    if (bAirborneGrab && Velocity.Dot(Normal) > UE_KINDA_SMALL_NUMBER) return;
    if (!Surface || (!Surface->ComponentHasTag(TEXT("HomeSurface")) && !Surface->IsA<UGHBuildingBox>()) ||
        IsWalkable(Wall) || Normal.Dot(Up) < -.1 || Normal.Dot(Toward) > -.7 ||
        Pawn.Ranged().DrawingBow() || Pawn.Ranged().Reloading() || !CanAttemptJump()) return;

    const FVector Inward = FVector::VectorPlaneProject(-Normal, Up).GetSafeNormal();
    const bool bAdvance = Input.Dot(Inward) >= .5;
    if (bWasClimbing && bClimbJump)
    {
        // 只有上一移动步已攀附且墙面仍在，才允许借力。墙跳不占用或刷新空跳。
        Velocity = bAdvance ? Up * JumpZVelocity : Up * (JumpZVelocity / 3.) - Inward * (MaxWalkSpeed * .6);
        return;
    }
    if (!bAdvance && !Input.IsZero())
    {
        Velocity = FVector::ZeroVector;
        return;
    }
    if (!bWasClimbing)
    {
        SetMovementMode(MOVE_Falling);
        if (Pawn.HasAuthority()) Pawn.Traversal = {};
        if (!Pawn.bClientUpdating) Pawn.Hands().StopUse();
    }
    Step.SetClimb(Inward);
    Velocity = bAdvance ? FVector::VectorPlaneProject(Up, Normal).GetSafeNormal() * Rules().MoveClimb +
        Inward * 90. : FVector::ZeroVector;
}

FVector UGHPlanetMovement::NewFallVelocity(const FVector& InitialVelocity, const FVector& Gravity, float DeltaTime) const
{
    const auto* Pawn = Cast<AGHPlanetCharacter>(CharacterOwner);
    // 保留 UE 沿重力探地、斜面滑动与落地处理，飞船制动限制下降速度。
    if (Pawn && Pawn->IsShipLanding())
        return Super::NewFallVelocity(InitialVelocity, Gravity, DeltaTime).GetClampedToMaxSize(400.);
    // 攀爬沿用 UE 的空中碰撞，悬停时旁观端也不能自行积累下落速度。
    if (Pawn && Pawn->GetTraversal() == EGHTraversal::Climb) return InitialVelocity;
    return Super::NewFallVelocity(InitialVelocity, Gravity, DeltaTime);
}

void UGHPlanetMovement::PerformMovement(float DeltaSeconds)
{
    if (UpdatedComponent)
    {
        const FVector From = UpdatedComponent->GetComponentLocation();
        const FVector Down = GH::Planet::FrameFor(GetWorld()).GravityAt(From);
        if (!Down.IsNearlyZero()) SetGravityDirection(Down);

        // 起跳已计入速度。给本步急转、下落和新发起的闪避留出余量，缺块时不消耗动作相位。
        const FVector Speed = PendingLaunchVelocity.IsZero() ?
            Velocity + PendingImpulseToApply + PendingForceToApply * DeltaSeconds : PendingLaunchVelocity;
        const FVector To = From + Speed * DeltaSeconds;
        double TurnSpeed = GetMaxSpeed();
        if (bRoll) TurnSpeed = FMath::Max(TurnSpeed, double(Rules().MoveRollBase + Rules().MoveRollPeak));
        if (bSprinting && bWantsToCrouch)
            TurnSpeed = FMath::Max(TurnSpeed, double(FMath::Max(Rules().MoveSlideStart, Rules().MoveSlideEnd)));
        const double Extra = MaxStepHeight + (TurnSpeed + FMath::Abs(GetGravityZ()) * DeltaSeconds) * DeltaSeconds;
        if (!EnsureSweep(From, To, Extra))
        {
            CharacterOwner->ClearJumpInput(DeltaSeconds);
            bRoll = bClimbJump = false; // 等待期间不能重复发送同一次输入。
            bForceNextFloorCheck = true;
            return;
        }
        ReadyCenters = (FBox(ForceInit) + From + To).ExpandBy(Extra);
    }
    auto* Rider = Cast<AGHPlanetCharacter>(CharacterOwner);
    // PrepMoveFor 恢复的旧步也可能跨过了已确认的动作边界，不能把校正后的曲线覆盖掉。
    if (Rider && Rider->bClientUpdating) Step.Confirm(Rider->Traversal);
    // 只从移动意图、地面状态和当前速度派生动作，客户端不能指定时长或位移。
    Step.Cooldown = FMath::Max(0.f,Step.Cooldown - DeltaSeconds);
    // 客户端预测、旧输入重放和服务端移动共用此处。着陆期间不接受驾驶或攀附输入。
    if (Rider && Rider->IsShipLanding())
    {
        Acceleration = FVector::ZeroVector;
        bWantsToCrouch = bRoll = bClimbJump = false;
        Step.Action = EGHTraversal::None;
        if (IsFlying())
        {
            StopMovementImmediately();
            SetMovementMode(MOVE_Falling);
        }
    }
    const bool bWasClimbing = Step.Action == EGHTraversal::Climb;
    const bool bMounted = Rider && Rider->Mount().IsMounted();
    if (bMounted) bWantsToCrouch = false;
    if (bWasClimbing || bMounted || !IsMovingOnGround() || (Step.Action == EGHTraversal::Slide && !bWantsToCrouch))
    {
        Step.MoveTime = 0.f; // 已被打断的动作不能因迟到的时长修正再次启动。
        Step.Action = EGHTraversal::None;
    }
    else if (Step.Elapsed >= Step.Duration)
        Step.Action = EGHTraversal::None;
    if (Rider && IsMovingOnGround() && !IsCrouching() && Step.Cooldown <= 0 && Step.Action == EGHTraversal::None)
    {
        const bool bSlide = bSprinting && !bAiming && bWantsToCrouch &&
            Velocity.SizeSquared() > FMath::Square(Rules().MoveSlideGate);
        if ((bSlide || (bRoll && !bWantsToCrouch)) &&
            Rider->Actions().Allows(bSlide ? EGHMotion::Slide : EGHMotion::Roll))
        {
            bRoll = bClimbJump = false;
            // 只在服务器清除被打断的攻击。客户端的移动重放不能再次提交伤害或取消技能。
            if (Rider->HasAuthority() && !Rider->Actions().InterruptForEvade())
            {
                ReadyCenters.Init();
                return;
            }
            float Stamp = 0.f;
            if (Rider->HasAuthority())
            {
                if (HasPredictionData_Server()) Stamp = GetPredictionData_Server_Character()->CurrentClientTimeStamp;
            }
            else if (const auto* Replay = GetCurrentReplayedSavedMove()) Stamp = Replay->TimeStamp;
            else if (HasPredictionData_Client()) Stamp = GetPredictionData_Client_Character()->CurrentTimeStamp;
            Step.Start(bSlide ? EGHTraversal::Slide : EGHTraversal::Roll, Rules(), Stamp, DeltaSeconds);
            Step.Direction = bSlide ? Velocity : Acceleration;
            if (Step.Direction.IsNearlyZero()) Step.Direction = CharacterOwner->GetControlRotation().Vector();
            const FVector Up = -GetGravityDirection();
            const FVector Front = FVector::VectorPlaneProject(Rider->GetActorForwardVector(),Up).GetSafeNormal();
            Step.Direction = FVector::VectorPlaneProject(Step.Direction,Up).GetSafeNormal(UE_SMALL_NUMBER,Front);
            // 只在起步时判定后方扇区，斜后滚也不让胶囊追着位移方向转身。
            const double Along = Front.Dot(Step.Direction);
            if (!bSlide && Along < -.5)
                Step.BackRollDegrees = int16(FMath::RoundToInt(FMath::RadiansToDegrees(
                    FMath::Atan2(Up.Cross(Front).Dot(Step.Direction),Along))));
            if (Rider->HasAuthority())
            {
                auto& State = Rider->Traversal;
                State.Started = GetWorld()->GetTimeSeconds() - DeltaSeconds;
                State.MoveTime = Stamp;
                State.Duration = Step.Duration;
                State.Cooldown = Step.Cooldown;
                State.BaseSpeed = Step.BaseSpeed;
                State.Curve = Step.Curve;
                State.BackRollDegrees = Step.BackRollDegrees;
            }
            else if (Rider->bClientUpdating) Step.Confirm(Rider->Traversal);
            if (!CharacterOwner->bClientUpdating) Rider->Hands().StopUse();
        }
    }
    if (Rider && !Rider->IsPiloting() && Step.Action == EGHTraversal::None && (IsMovingOnGround() || IsFalling()))
        UpdateClimb(*Rider, bWasClimbing && IsFalling());
    bRoll = bClimbJump = false;
    Super::PerformMovement(DeltaSeconds);
    ReadyCenters.Init();
    if (Step.Action == EGHTraversal::Climb && !IsFalling()) Step.Action = EGHTraversal::None;
    // 预测的短动作可能先于权威时长结束，等待对应回包期间仍推进它的年龄。
    if (Step.Action != EGHTraversal::None ||
        (Rider && Step.MoveTime > 0.f && Rider->Traversal.MoveTime != Step.MoveTime))
        Step.Elapsed += DeltaSeconds;
    if (Rider && Rider->HasAuthority()) Rider->Traversal.Action = Step.Action;
}

void UGHPlanetMovement::CalcVelocity(float Delta, float Friction, bool bFluid, float Braking)
{
    if (IsFlying())
    {
        const auto* Pawn = Cast<AGHPlanetCharacter>(CharacterOwner);
        if (Pawn && Pawn->AntiGravity().Active()) Braking = 1800.f;
    }
    if (Step.Action == EGHTraversal::None || Step.Action == EGHTraversal::Climb || !IsMovingOnGround())
        return Super::CalcVelocity(Delta,Friction,bFluid,Braking);

    // 让 UE 行走物理继续处理台阶、墙面阻挡和坠落。
    Velocity = FVector::VectorPlaneProject(Step.Direction,GetGravityDirection()).GetSafeNormal() * Step.Speed();
}

FRotator UGHPlanetMovement::ComputeOrientToMovementRotation(const FRotator& Current, float Delta, FRotator& DeltaRot) const
{
    if (Step.Action != EGHTraversal::None) return Step.BackRollDegrees ? Current : Step.Direction.Rotation();
    const auto* Pawn = Cast<AGHPlanetCharacter>(CharacterOwner);
    if (Pawn)
    {
        if (IsFlying() && (Pawn->AntiGravity().Active() || Pawn->IsPiloting()))
        {
            // 升降不改变航向，角色的上方始终指向本地球面法线。
            const FVector Up = -GetGravityDirection();
            const FVector Forward = FVector::VectorPlaneProject(Acceleration, Up);
            return FRotationMatrix::MakeFromZX(Up, Forward.SizeSquared() > 1. ? Forward : Current.Vector()).Rotator();
        }
        const auto Item = Pawn->HeldItem();
        if (GH::Planet::CanMelee(Item))
        {
            const auto Action = Pawn->Actions().View();
            const auto Motion = Action.Frame.Motion;
            // 起手和蓄力沿用正常移动转向，每段出手到接触结束保持该段的方向。
            if ((Motion == EGHMotion::Strike || Motion == EGHMotion::Heavy) &&
                Action.AgeMs <= Action.Frame.EndMs && !Action.Frame.StrikeDirection.IsNearlyZero())
                return Action.Frame.StrikeForward(-GetGravityDirection()).Rotation();
            if (Motion == EGHMotion::Guard && Item == EGHHeldItem::Sword) return Pawn->GetControlRotation();
        }
        if ((bAiming || Pawn->Ranged().DrawingBow() || Item == EGHHeldItem::Firearm) && !Pawn->Mount().IsMounted())
            return Pawn->GetControlRotation();
    }
    return Super::ComputeOrientToMovementRotation(Current,Delta,DeltaRot);
}

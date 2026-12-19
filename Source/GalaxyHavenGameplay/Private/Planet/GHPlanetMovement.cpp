#include "Planet/GHPlanetMovement.h"
#include "Planet/GHHomeScene.h"
#include "Building/GHHomeBuilding.h"
#include "GameFramework/Character.h"

namespace
{
    class FPlanetMove final : public FSavedMove_Character
    {
    public:
        virtual void SetMoveFor(ACharacter* Character, float Delta, const FVector& Accel,
            FNetworkPredictionData_Client_Character& Data) override
        {
            Super::SetMoveFor(Character, Delta, Accel, Data);
            auto* Move = CastChecked<UGHPlanetMovement>(Character->GetCharacterMovement());
            Flags = (Move->bSprinting ? FLAG_Custom_0 : 0) | (Move->bAiming ? FLAG_Custom_1 : 0) |
                (Move->bRoll ? FLAG_Custom_2 : 0);
            Before = Move->Step;
            // 合并移动会回退位置后重演前一帧，不能重复扣减自定义动作的冷却。
            if (Move->bRoll || Before.Cooldown > 0 || Move->bWantsToCrouch != Character->bIsCrouched)
                bForceNoCombine = true;
        }

        virtual void PrepMoveFor(ACharacter* Character) override
        {
            Super::PrepMoveFor(Character);
            CastChecked<UGHPlanetMovement>(Character->GetCharacterMovement())->Step = Before;
        }

        virtual uint8 GetCompressedFlags() const override
        {
            return Super::GetCompressedFlags() | Flags;
        }

    private:
        using Super = FSavedMove_Character;
        uint8 Flags = 0;
        FGHTravelStep Before;
    };

    class FPlanetPrediction final : public FNetworkPredictionData_Client_Character
    {
    public:
        using FNetworkPredictionData_Client_Character::FNetworkPredictionData_Client_Character;
        virtual FSavedMovePtr AllocateNewMove() override { return FSavedMovePtr(new FPlanetMove()); }
    };
}

FNetworkPredictionData_Client* UGHPlanetMovement::GetPredictionData_Client() const
{
    if (!ClientPredictionData)
        const_cast<UGHPlanetMovement*>(this)->ClientPredictionData = new FPlanetPrediction(*this);
    return ClientPredictionData;
}

void UGHPlanetMovement::UpdateFromCompressedFlags(uint8 Flags)
{
    Super::UpdateFromCompressedFlags(Flags);
    bSprinting = (Flags & FSavedMove_Character::FLAG_Custom_0) != 0;
    bAiming = (Flags & FSavedMove_Character::FLAG_Custom_1) != 0;
    bRoll = (Flags & FSavedMove_Character::FLAG_Custom_2) != 0;
}

bool UGHPlanetMovement::ClientUpdatePositionAfterServerUpdate()
{
    // 重放使用历史按键，结束时还原玩家这一帧刚按下或松开的输入。
    const bool Sprint = bSprinting, Aim = bAiming, Roll = bRoll;
    const bool bReplayed = Super::ClientUpdatePositionAfterServerUpdate();
    bSprinting = Sprint;
    bAiming = Aim;
    bRoll = Roll;
    return bReplayed;
}

float UGHPlanetMovement::GetMaxSpeed() const
{
    if (IsMovingOnGround() || IsFalling())
    {
        const auto* Pawn = Cast<AGHPlanetCharacter>(CharacterOwner);
        if (Pawn && Pawn->Mount().IsMounted()) return Pawn->Mount().SpeedLimit();
        if (Step.Action != EGHTraversal::None) return 960.f;
        if (Pawn && Pawn->Actions().Current() == EGHMotion::Charge)
            return FMath::Min(Super::GetMaxSpeed(), MaxWalkSpeed * .5f);
        if (IsCrouching()) return MaxWalkSpeedCrouched;
        if (bAiming) return 300.f;
        if (bSprinting) return 700.f;
    }
    return Super::GetMaxSpeed();
}

bool UGHPlanetMovement::CanCrouchInCurrentState() const
{
    const auto* Pawn = Cast<AGHPlanetCharacter>(CharacterOwner);
    return Pawn && !Pawn->Mount().IsMounted() && Super::CanCrouchInCurrentState();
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

void UGHPlanetMovement::PerformMovement(float DeltaSeconds)
{
    if (UpdatedComponent)
    {
        const FVector Down = (GH::Planet::HomeCenter - UpdatedComponent->GetComponentLocation()).GetSafeNormal();
        if (!Down.IsNearlyZero()) SetGravityDirection(Down);
    }
    // 只从移动意图、地面状态和当前速度派生动作，客户端不能指定时长或位移。
    Step.Cooldown = FMath::Max(0.f,Step.Cooldown - DeltaSeconds);
    if (Step.Action != EGHTraversal::None && (!IsMovingOnGround() ||
        Step.Elapsed >= FGHTravelStep::Duration(Step.Action) ||
        (Step.Action == EGHTraversal::Slide && !bWantsToCrouch)))
        Step.Action = EGHTraversal::None;

    auto* Rider = Cast<AGHPlanetCharacter>(CharacterOwner);
    if (Rider && Rider->Mount().IsMounted())
    {
        bWantsToCrouch = false;
        Step.Action = EGHTraversal::None;
    }
    if (Rider && IsMovingOnGround() && !IsCrouching() && Step.Cooldown <= 0)
    {
        const bool bSlide = bSprinting && !bAiming && bWantsToCrouch && Velocity.SizeSquared() > FMath::Square(520.);
        if ((bSlide || (bRoll && !bWantsToCrouch)) &&
            Rider->Actions().Allows(bSlide ? EGHMotion::Slide : EGHMotion::Roll))
        {
            // 只在服务器清除被打断的攻击。客户端的移动重放不能再次提交伤害或取消技能。
            if (Rider->HasAuthority()) Rider->Actions().InterruptForEvade();
            else if (!CharacterOwner->bClientUpdating) Rider->Actions().CancelLocalMelee();
            Step.Action = bSlide ? EGHTraversal::Slide : EGHTraversal::Roll;
            Step.Direction = bSlide ? Velocity : Acceleration;
            if (Step.Direction.IsNearlyZero()) Step.Direction = CharacterOwner->GetControlRotation().Vector();
            Step.Direction = FVector::VectorPlaneProject(Step.Direction, GetGravityDirection()).GetSafeNormal();
            if (Step.Direction.IsNearlyZero()) Step.Direction = CharacterOwner->GetActorForwardVector();
            Step.Elapsed = 0;
            Step.Cooldown = .9f;
            CastChecked<AGHPlanetCharacter>(CharacterOwner)->Hands().StopUse();
        }
    }
    bRoll = false;
    Super::PerformMovement(DeltaSeconds);
    if (Step.Action != EGHTraversal::None) Step.Elapsed += DeltaSeconds;
    if (CharacterOwner && CharacterOwner->HasAuthority())
        CastChecked<AGHPlanetCharacter>(CharacterOwner)->Traversal = Step.Action;
}

void UGHPlanetMovement::CalcVelocity(float Delta, float Friction, bool bFluid, float Braking)
{
    if (Step.Action == EGHTraversal::None || !IsMovingOnGround())
        return Super::CalcVelocity(Delta,Friction,bFluid,Braking);

    // 让 UE 行走物理继续处理台阶、墙面阻挡和坠落。
    const float T = FMath::Clamp(Step.Elapsed / FGHTravelStep::Duration(Step.Action),0.f,1.f);
    const float Speed = Step.Action == EGHTraversal::Slide ? FMath::Lerp(850.f,220.f,T) :
        400.f + 550.f * FMath::Sin(UE_PI*T);
    Velocity = FVector::VectorPlaneProject(Step.Direction,GetGravityDirection()).GetSafeNormal() * Speed;
}

FRotator UGHPlanetMovement::ComputeOrientToMovementRotation(const FRotator& Current, float Delta, FRotator& DeltaRot) const
{
    if (Step.Action != EGHTraversal::None) return Step.Direction.Rotation();
    const auto* Pawn = Cast<AGHPlanetCharacter>(CharacterOwner);
    if (Pawn && (bAiming || Pawn->Actions().Current() == EGHMotion::Charge))
        return Pawn->GetControlRotation();
    return Super::ComputeOrientToMovementRotation(Current,Delta,DeltaRot);
}

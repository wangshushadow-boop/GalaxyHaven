#include "Planet/GHEquipment.h"
#include "Combat/GHArrow.h"
#include "Combat/GHBeast.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "TimerManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogGHArchery,Log,All);

namespace GH::Archery
{
    static UGHInventoryComponent* Quiver(const AGHPlanetCharacter& Pawn)
    {
        auto* PC = Pawn.GetController();
        return PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    }

    // 专服关心模拟进度，本机按实际输入时刻计时。渲染阻塞时帧首的世界时间会偏早，
    // 若把它当成松手时刻，下一帧会把松手之前的卡顿也算进冷却。
    static double InputTime(const AActor& Pawn)
    {
        return Pawn.HasAuthority() ? Pawn.GetWorld()->GetTimeSeconds() : FPlatformTime::Seconds();
    }

    // 方向走不可靠通道。发射包自带最终方向，不依赖最后一帧采样到达。
    constexpr double AimPeriod = 1./15.;
}

bool UGHEquipmentComponent::CanEquip(EGHHeldItem Item) const
{
    if (Item == EGHHeldItem::Empty) return true;
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.Mount().IsMounted()) return Pawn.Actions().Allows(EGHMotion::Equip);
    return Item == EGHHeldItem::Bow && Pawn.Mount().CanHoldBow() && Pawn.Health() > 0 &&
        Pawn.GetTraversal() == EGHTraversal::None && Pawn.Actions().Current() == EGHMotion::Idle;
}

bool UGHEquipmentComponent::ArrowReady() const
{
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.IsLocallyControlled() && !Pawn.HasAuthority()) return true;
    const auto* Bag = GH::Archery::Quiver(Pawn);
    return Bag && Bag->ArrowCount() > 0 && GH::Archery::InputTime(Pawn) >= NextShot;
}

FVector UGHEquipmentComponent::BowOrigin() const
{
    const double Height = DrawingBow() ? BowRules.Height : GH::Debug::Read(GetWorld(),EGHParam::BowHeight);
    return GetOwner()->GetActorLocation()+GetOwner()->GetActorUpVector()*Height;
}

FVector UGHEquipmentComponent::SightDirection(FVector Eye, FVector Aim, AGHBeast** OutHit) const
{
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const FVector Origin = BowOrigin();
    const double Range = DrawingBow() ? BowRules.Range : GH::Debug::Read(GetWorld(),EGHParam::BowRange);
    const double Radius = DrawingBow() ? BowRules.Radius : GH::Debug::Read(GetWorld(),EGHParam::BowRadius);
    // 镜头可能在玩家背后数米，从与出箭点齐平的准星射线开始，排除身后目标。
    const FVector Start = Eye + Aim*FMath::Max(0.,(Origin-Eye).Dot(Aim));
    double Distance;
    const auto* Target = GH::Archery::Trace(Pawn,Start,Aim,Range,Radius,Distance);
    const FVector Point = Target ? Target->GetActorLocation() : Start + Aim*Distance;
    const FVector Direction = (Point-Origin).GetSafeNormal(UE_SMALL_NUMBER,Aim);
    if (OutHit) *OutHit = GH::Archery::Trace(Pawn,Origin,Direction,Range,Radius,Distance);
    return Direction;
}

bool UGHEquipmentComponent::CanDraw(FVector Direction) const
{
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (State.Item != EGHHeldItem::Bow || Direction.ContainsNaN() || !Direction.IsNormalized() ||
        !Pawn.IsPlayerControlled() || !IsValid(&Pawn.Mount()) || Pawn.Health() <= 0 ||
        Pawn.GetTraversal() != EGHTraversal::None || bCarrying) return false;
    // 客户端到点才能按下。专服允许提前一个采样周期收到按压，抖动不能提前蓄力或发射。
    const auto* Bag = GH::Archery::Quiver(Pawn);
    const double Early = Pawn.HasAuthority() ? GH::Archery::AimPeriod : 0.;
    const double Now = GH::Archery::InputTime(Pawn);
    if (!Bag || Bag->ArrowCount() <= 0 || Now+Early < NextShot) return false;
    if (DrawingBow() && (Pawn.Actions().Life() != DrawLife || Pawn.Mount().SeatRevision() != DrawSeat ||
        Now - Bow.Start > BowRules.Timeout)) return false;
    if (Pawn.Mount().IsMounted()) return CanEquip(EGHHeldItem::Bow) && Pawn.Mount().AllowsBow(Direction);
    // 步行中可以侧移、倒退，按同步的视角朝向复核，不能直接向镜头后方发射。
    const FVector Up = Pawn.GetActorUpVector();
    FVector Front = FVector::VectorPlaneProject(Pawn.GetControlRotation().Vector(),Up).GetSafeNormal();
    if (Front.IsNearlyZero()) Front = FVector::VectorPlaneProject(Pawn.GetActorForwardVector(),Up).GetSafeNormal();
    return Pawn.Actions().Allows(EGHMotion::Tool) && !Front.IsNearlyZero() && Direction.Dot(Front) >= -.05;
}

float UGHEquipmentComponent::BowCharge() const
{
    if (!DrawingBow()) return Bow.Strength;
    const auto& Pawn = *CastChecked<APawn>(GetOwner());
    const auto* Game = GetWorld()->GetGameState();
    const double Time = Pawn.IsLocallyControlled() || Pawn.HasAuthority() ? GH::Archery::InputTime(Pawn) :
        Game ? Game->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
    return FMath::Clamp(float((Time-Bow.Start)/Bow.Duration),0.f,1.f);
}

void UGHEquipmentComponent::StartDraw(int32 Request, FVector Direction)
{
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    StopUse();
    DrawLife = Pawn.Actions().Life();
    DrawSeat = Pawn.Mount().SeatRevision();
    LastRequest = Bow.Request = Request;
    AimSample = 0;
    SentDirection = Direction;
    Bow.Direction = Direction;
    Bow.Start = FMath::Max(GH::Archery::InputTime(Pawn),NextShot);
    NextAim = Bow.Start;
    using P = EGHParam;
    const auto Read = [this](P Id){ return GH::Debug::Read(GetWorld(),Id); };
    // 本次松弦沿用按下时的快照。座位许可、生命和障碍始终使用最新状态。
    Bow.Duration = float(Read(P::BowDrawMs)*.001);
    BowRules.Power = int32(Read(P::BowPower));
    BowRules.Bonus = int32(Read(P::BowBonus));
    BowRules.Speed = float(Read(P::BowSpeed));
    BowRules.Range = float(Read(P::BowRange));
    BowRules.Radius = float(Read(P::BowRadius));
    BowRules.Height = float(Read(P::BowHeight));
    BowRules.Interval = Read(P::BowIntervalMs)*.001;
    BowRules.Timeout = Bow.Duration+Read(P::BowHoldMs)*.001;
    UE_LOG(LogGHArchery,Verbose,TEXT("draw id=%d seat=%d input=%.3f start=%.3f interval=%.3f"),
        Request,DrawSeat,GH::Archery::InputTime(Pawn),Bow.Start,BowRules.Interval);
    if (Pawn.HasAuthority())
    {
        GetWorld()->GetTimerManager().SetTimer(DrawWatch,this,&UGHEquipmentComponent::CheckDraw,.05f,true);
        GetOwner()->ForceNetUpdate();
    }
}

bool UGHEquipmentComponent::BeginBow(FVector Direction)
{
    if (!CastChecked<APawn>(GetOwner())->IsLocallyControlled() || GetNetMode()!=NM_Client ||
        DrawingBow() || LastRequest == MAX_int32 || !CanDraw(Direction)) return false;
    StartDraw(LastRequest+1,Direction);
    ServerBeginBow(Bow.Request,DrawLife,DrawSeat,Direction);
    return true;
}

void UGHEquipmentComponent::ServerBeginBow_Implementation(int32 Request, int32 Life, int32 Seat, FVector_NetQuantizeNormal Direction)
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Request <= LastRequest) return;
    LastRequest = Request;
    if (DrawingBow() || Pawn.Actions().Life()!=Life || Pawn.Mount().SeatRevision()!=Seat || !CanDraw(Direction))
    {
        UE_LOG(LogGHArchery,Verbose,TEXT("reject id=%d seat=%d/%d life=%d/%d cooldown=%.3f"),
            Request,Seat,Pawn.Mount().SeatRevision(),Life,Pawn.Actions().Life(),NextShot-GetWorld()->GetTimeSeconds());
        ClientRejectBow(Request);
        return;
    }
    StartDraw(Request,Direction.GetSafeNormal());
}

void UGHEquipmentComponent::AimBow(FVector Direction)
{
    if (!DrawingBow() || GetNetMode()!=NM_Client || !CastChecked<APawn>(GetOwner())->IsLocallyControlled()) return;
    if (!CanDraw(Direction)) return CancelBow();
    Bow.Direction = Direction;
    const double Now = GH::Archery::InputTime(*GetOwner());
    // 静止时低频补发，避免最后一个不可靠样本丢失后旁观者一直朝向旧位置。
    if (Now < NextAim || (SentDirection.Equals(Direction,.002) && Now < NextAim+2.*GH::Archery::AimPeriod)) return;
    NextAim = Now+GH::Archery::AimPeriod;
    SentDirection = Direction;
    ServerAimBow(Bow.Request,++AimSample,Direction);
}

void UGHEquipmentComponent::ServerAimBow_Implementation(int32 Request, uint16 Sample, FVector_NetQuantizeNormal Direction)
{
    const double Now = GetWorld()->GetTimeSeconds();
    if (!DrawingBow() || Request!=Bow.Request || Sample <= AimSample || Now < NextAim) return;
    NextAim = Now+GH::Archery::AimPeriod*.75;
    AimSample = Sample;
    if (!CanDraw(Direction)) return CancelBow();
    Bow.Direction = Direction.GetSafeNormal();
    GetOwner()->ForceNetUpdate();
}

void UGHEquipmentComponent::CheckDraw()
{
    if (DrawingBow() && !CanDraw(Bow.Direction)) CancelBow();
}

void UGHEquipmentComponent::CancelBow()
{
    if (!DrawingBow()) return;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.HasAuthority() && !Pawn.IsLocallyControlled()) return;
    const int32 Request = Bow.Request;
    UE_LOG(LogGHArchery,Verbose,TEXT("cancel id=%d world=%.3f seat=%d life=%d"),Request,
        GetWorld()->GetTimeSeconds(),Pawn.Mount().SeatRevision(),Pawn.Actions().Life());
    Bow.Request = 0;
    if (Pawn.HasAuthority())
    {
        GetWorld()->GetTimerManager().ClearTimer(DrawWatch);
        Pawn.ForceNetUpdate();
        if (Pawn.GetController()) ClientRejectBow(Request);
    }
    else ServerEndBow(Request,false,FVector::ForwardVector);
}

void UGHEquipmentComponent::ReleaseBow(FVector Direction)
{
    if (!DrawingBow() || GetNetMode()!=NM_Client || !CastChecked<APawn>(GetOwner())->IsLocallyControlled()) return;
    if (!CanDraw(Direction)) return CancelBow();
    Bow.Strength = BowCharge();
    Bow.Direction = Direction;
    ReleasedAt = GH::Archery::InputTime(*GetOwner());
    NextShot = ReleasedAt+BowRules.Interval;
    const int32 Request = Bow.Request;
    UE_LOG(LogGHArchery,Verbose,TEXT("release id=%d ready=%.3f"),Request,NextShot);
    Bow.Request = 0;
    ServerEndBow(Request,true,Direction);
}

bool UGHEquipmentComponent::Shoot(FVector Direction)
{
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    auto* Bag = GH::Archery::Quiver(*Pawn);
    if (!Bag || !Bag->GetSnapshot().Layout.Has(GH::Pack::EEntry::Bow) || Shots==MAX_int32 ||
        GetWorld()->GetTimeSeconds() < NextShot) return false;
    const FTransform Launch(Direction.Rotation(),BowOrigin());
    auto* Arrow = GetWorld()->SpawnActorDeferred<AGHArrow>(AGHArrow::StaticClass(),Launch,Pawn,Pawn,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Arrow) return false;
    if (!Bag->SpendArrow())
    {
        Arrow->Destroy();
        return false;
    }
    Bow.Strength = BowCharge();
    Bow.Direction = Direction;
    Arrow->Origin = Launch.GetLocation();
    Arrow->Direction = Direction;
    Arrow->Range = BowRules.Range;
    Arrow->Speed = BowRules.Speed;
    Arrow->Radius = BowRules.Radius;
    Arrow->Power = BowRules.Power + FMath::RoundToInt(BowRules.Bonus*Bow.Strength);
    Arrow->ShooterLife = DrawLife;
    Arrow->Fired = GetWorld()->GetTimeSeconds();
    NextShot = Arrow->Fired + BowRules.Interval;
    Bow.FiredAt = Arrow->Fired;
    ++Shots;
    UE_LOG(LogGHArchery,Verbose,TEXT("shoot id=%d power=%d fired=%.3f ready=%.3f arrows=%d"),
        Bow.Request,Arrow->Power,Arrow->Fired,NextShot,Bag->ArrowCount());
    Arrow->FinishSpawning(Launch);
    return true;
}

void UGHEquipmentComponent::ServerEndBow_Implementation(int32 Request, bool bShoot, FVector_NetQuantizeNormal Direction)
{
    if (!DrawingBow() || Request!=Bow.Request) return;
    GetWorld()->GetTimerManager().ClearTimer(DrawWatch);
    if (!bShoot || !CanDraw(Direction) || !Shoot(Direction.GetSafeNormal())) return CancelBow();
    Bow.Request = 0;
    GetOwner()->ForceNetUpdate();
}

void UGHEquipmentComponent::ClientRejectBow_Implementation(int32 Request)
{
    if (Request != LastRequest) return;
    Bow.Request = 0;
    ReleasedAt = -1.;
    NextShot = 0.;
}

void UGHEquipmentComponent::OnRep_Bow(const FGHBowPose& Previous)
{
    if (Bow.FiredAt > Previous.FiredAt)
    {
        // 进入网络相关范围时，已经结束的松弦不再从头播放。
        const auto* Game = GetWorld()->GetGameState();
        const double Age = Game ? FMath::Max(0.,Game->GetServerWorldTimeSeconds()-Bow.FiredAt) : 0.;
        ReleasedAt = FPlatformTime::Seconds()-Age;
    }
    if (DrawingBow()) ActiveCue.Gesture = EGHWorkGesture::None;
}

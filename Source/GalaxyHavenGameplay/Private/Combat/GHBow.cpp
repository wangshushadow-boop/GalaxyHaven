#include "Planet/GHEquipment.h"
#include "Combat/GHArrow.h"
#include "Combat/GHBeast.h"
#include "Combat/GHRangedWeapons.h"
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
    // 点射也要走完举弓和起拉。满蓄时长不变，默认 320 毫秒后才可松弦。
    constexpr double QuickDraw = .4;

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

    static FText Reason(EGHBowBlock Block)
    {
        switch (Block)
        {
        case EGHBowBlock::Expired: return INVTEXT("拉弓超时，已取消");
        case EGHBowBlock::Seat: return INVTEXT("座位已变化，骑射取消");
        case EGHBowBlock::Angle: return INVTEXT("射向越界，已取消");
        case EGHBowBlock::Empty: return INVTEXT("箭已用完");
        case EGHBowBlock::Cooldown: return INVTEXT("射击冷却中");
        case EGHBowBlock::Busy: return INVTEXT("当前动作无法射击");
        default: return FText::GetEmpty();
        }
    }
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
    if (!Pawn.IsLocallyControlled() && !Pawn.HasAuthority())
    {
        const auto* Game = GetWorld()->GetGameState();
        return Bow.bHasArrow && (!Bow.ReadyAt || (Game && Game->GetServerWorldTimeSeconds() >= Bow.ReadyAt));
    }
    const auto* Bag = GH::Archery::Quiver(Pawn);
    return Bag && Bag->ArrowCount() > 0 && GH::Archery::InputTime(Pawn) >= NextShot;
}

double UGHEquipmentComponent::BowRemaining() const
{
    if (!DrawingBow()) return 0.;
    return FMath::Max(0.,Bow.Start+BowRules.Timeout-GH::Archery::InputTime(*GetOwner()));
}

double UGHEquipmentComponent::BowCooldown() const
{
    return FMath::Max(0.,NextShot-GH::Archery::InputTime(*GetOwner()));
}

double UGHEquipmentComponent::BowDrawWait() const
{
    if (!DrawingBow()) return 0.;
    return FMath::Max(0.,Bow.Start + Bow.Duration * GH::Archery::QuickDraw - GH::Archery::InputTime(*GetOwner()));
}

void UGHEquipmentComponent::NotifyBow(const FText& Message)
{
    Notice = Message;
    NoticeUntil = FPlatformTime::Seconds()+1.5;
}

FText UGHEquipmentComponent::BowNotice() const
{
    return FPlatformTime::Seconds() < NoticeUntil ? Notice : FText::GetEmpty();
}

FVector UGHEquipmentComponent::BowOrigin() const
{
    const auto* Profile = GH::Pack::FindRanged(GH::Pack::EEntry(State.Entry));
    const double Height = DrawingBow() ? BowRules.Height : Profile ? GH::Debug::Read(GetWorld(),Profile->HeightCm) : 0.;
    return GetOwner()->GetActorLocation()+GetOwner()->GetActorUpVector()*Height;
}

FVector UGHEquipmentComponent::SightDirection(FVector Eye, FVector Aim, AGHBeast** OutHit, FVector* OutPoint) const
{
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const auto* Profile = GH::Pack::FindRanged(GH::Pack::EEntry(State.Entry));
    if (!Profile)
    {
        if (OutHit) *OutHit = nullptr;
        if (OutPoint) *OutPoint = Eye;
        return FVector::ZeroVector;
    }
    const FVector Origin = BowOrigin();
    const double Range = DrawingBow() ? BowRules.Range : GH::Debug::Read(GetWorld(),Profile->RangeCm);
    const double Radius = DrawingBow() ? BowRules.Radius : GH::Debug::Read(GetWorld(),Profile->RadiusCm);
    // 镜头可能在玩家背后数米，从与出箭点齐平的准星射线开始，排除身后目标。
    const FVector Start = Eye + Aim*FMath::Max(0.,(Origin-Eye).Dot(Aim));
    double Distance;
    // 保留准星射线上的入点，瞄到边缘也不吸附到兽心。再从出箭点复查近身遮挡。
    GH::Archery::Trace(Pawn,Start,Aim,Range,Radius,Distance);
    const FVector Point = Start + Aim*Distance;
    if (OutPoint) *OutPoint = Point;
    const FVector Direction = (Point-Origin).GetSafeNormal(UE_SMALL_NUMBER,Aim);
    if (OutHit) *OutHit = GH::Archery::Trace(Pawn,Origin,Direction,Range,Radius,Distance);
    return Direction;
}

EGHBowBlock UGHEquipmentComponent::DrawBlock(FVector Direction) const
{
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (State.Item != EGHHeldItem::Bow || Direction.ContainsNaN() || !Direction.IsNormalized() ||
        !Pawn.IsPlayerControlled() || !IsValid(&Pawn.Mount()) || Pawn.Health() <= 0 ||
        Pawn.GetTraversal() != EGHTraversal::None || bCarrying) return EGHBowBlock::Busy;
    // 客户端到点才能按下。专服允许提前一个采样周期收到按压，抖动不能提前蓄力或发射。
    const auto* Bag = GH::Archery::Quiver(Pawn);
    const double Now = GH::Archery::InputTime(Pawn);
    if (!Bag || Bag->ArrowCount() <= 0) return EGHBowBlock::Empty;
    if (!DrawingBow())
    {
        const double Early = Pawn.HasAuthority() ? 1./GH::Debug::Read(GetWorld(),EGHParam::BowAimHz) : 0.;
        if (Now+Early < NextShot) return EGHBowBlock::Cooldown;
    }
    else
    {
        if (Pawn.Actions().Life() != DrawLife) return EGHBowBlock::Busy;
        if (Pawn.Mount().SeatRevision() != DrawSeat) return EGHBowBlock::Seat;
        if (Now - Bow.Start >= BowRules.Timeout) return EGHBowBlock::Expired;
    }
    if (Pawn.Mount().IsMounted())
    {
        if (!CanEquip(EGHHeldItem::Bow)) return EGHBowBlock::Seat;
        return Pawn.Mount().AllowsBow(Direction) ? EGHBowBlock::None : EGHBowBlock::Angle;
    }
    if (!Pawn.Actions().Allows(EGHMotion::Tool)) return EGHBowBlock::Busy;
    return AllowsShot(Direction) ? EGHBowBlock::None : EGHBowBlock::Angle;
}

bool UGHEquipmentComponent::AllowsShot(FVector Direction) const
{
    if (Direction.ContainsNaN() || !Direction.IsNormalized()) return false;
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    // 步行中可以侧移、倒退，按同步的视角朝向复核，不能直接向镜头后方发射。
    const FVector Up = Pawn.GetActorUpVector();
    FVector Front = FVector::VectorPlaneProject(Pawn.GetControlRotation().Vector(),Up).GetSafeNormal();
    if (Front.IsNearlyZero()) Front = FVector::VectorPlaneProject(Pawn.GetActorForwardVector(),Up).GetSafeNormal();
    const auto* Profile = GH::Pack::FindRanged(GH::Pack::EEntry(State.Entry));
    return Profile && !Front.IsNearlyZero() && Direction.Dot(Front) >=
        -FMath::Sin(FMath::DegreesToRadians(GH::Debug::Read(GetWorld(),Profile->BackToleranceDeg)));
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
    NoticeUntil = 0.;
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
    const auto& Profile = *GH::Pack::FindRanged(GH::Pack::EEntry::Bow);
    Bow.Duration = float(Read(Profile.DrawMs)*.001);
    BowRules.Power = int32(Read(Profile.Damage));
    BowRules.Bonus = int32(Read(Profile.Bonus));
    BowRules.Speed = float(Read(Profile.SpeedCmS));
    BowRules.Range = float(Read(Profile.RangeCm));
    BowRules.Radius = float(Read(Profile.RadiusCm));
    BowRules.Height = float(Read(Profile.HeightCm));
    BowRules.Interval = Read(Profile.IntervalMs)*.001;
    BowRules.AimPeriod = 1./Read(P::BowAimHz);
    BowRules.StaySeconds = float(Read(P::BowStayMs)*.001);
    BowRules.Timeout = Bow.Duration+Read(Profile.HoldMs)*.001;
    UE_LOG(LogGHArchery,Verbose,TEXT("draw id=%d seat=%d input=%.3f start=%.3f interval=%.3f"),
        Request,DrawSeat,GH::Archery::InputTime(Pawn),Bow.Start,BowRules.Interval);
    if (Pawn.HasAuthority())
    {
        GetWorld()->GetTimerManager().SetTimer(DrawWatch,this,&UGHEquipmentComponent::CheckDraw,
            float(Read(P::BowCheckMs)*.001),true);
        GetOwner()->ForceNetUpdate();
    }
}

bool UGHEquipmentComponent::BeginBow(FVector Direction)
{
    if (!CastChecked<APawn>(GetOwner())->IsLocallyControlled() || GetNetMode()!=NM_Client ||
        DrawingBow() || LastRequest == MAX_int32) return false;
    const auto Block = DrawBlock(Direction);
    if (Block != EGHBowBlock::None)
    {
        if (Block != EGHBowBlock::Cooldown) NotifyBow(GH::Archery::Reason(Block));
        return false;
    }
    StartDraw(LastRequest+1,Direction);
    ServerBeginBow(Bow.Request,DrawLife,DrawSeat,Direction);
    return true;
}

void UGHEquipmentComponent::ServerBeginBow_Implementation(int32 Request, int32 Life, int32 Seat, FVector_NetQuantizeNormal Direction)
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Request <= LastRequest) return;
    LastRequest = Request;
    const auto Block = DrawingBow() || Pawn.Actions().Life()!=Life ? EGHBowBlock::Busy :
        Pawn.Mount().SeatRevision()!=Seat ? EGHBowBlock::Seat : DrawBlock(Direction);
    if (Block != EGHBowBlock::None)
    {
        UE_LOG(LogGHArchery,Verbose,TEXT("reject id=%d seat=%d/%d life=%d/%d cooldown=%.3f"),
            Request,Seat,Pawn.Mount().SeatRevision(),Life,Pawn.Actions().Life(),NextShot-GetWorld()->GetTimeSeconds());
        ClientRejectBow(Request,Block);
        return;
    }
    StartDraw(Request,Direction.GetSafeNormal());
}

void UGHEquipmentComponent::AimBow(FVector Direction)
{
    if (!DrawingBow() || GetNetMode()!=NM_Client || !CastChecked<APawn>(GetOwner())->IsLocallyControlled()) return;
    if (const auto Block = DrawBlock(Direction); Block != EGHBowBlock::None) return CancelBow(Block);
    Bow.Direction = Direction;
    const double Now = GH::Archery::InputTime(*GetOwner());
    // 静止时低频补发，避免最后一个不可靠样本丢失后旁观者一直朝向旧位置。
    if (Now < NextAim || (SentDirection.Equals(Direction,.002) && Now < NextAim+2.*BowRules.AimPeriod)) return;
    NextAim = Now+BowRules.AimPeriod;
    SentDirection = Direction;
    ServerAimBow(Bow.Request,++AimSample,Direction);
}

void UGHEquipmentComponent::ServerAimBow_Implementation(int32 Request, uint16 Sample, FVector_NetQuantizeNormal Direction)
{
    const double Now = GetWorld()->GetTimeSeconds();
    if (!DrawingBow() || Request!=Bow.Request || Sample <= AimSample || Now < NextAim) return;
    NextAim = Now+BowRules.AimPeriod*.75;
    AimSample = Sample;
    if (const auto Block = DrawBlock(Direction); Block != EGHBowBlock::None) return CancelBow(Block);
    Bow.Direction = Direction.GetSafeNormal();
    GetOwner()->ForceNetUpdate();
}

void UGHEquipmentComponent::CheckDraw()
{
    if (!DrawingBow()) return;
    if (const auto Block = DrawBlock(Bow.Direction); Block != EGHBowBlock::None) CancelBow(Block);
}

void UGHEquipmentComponent::CancelBow(EGHBowBlock Block)
{
    if (!DrawingBow()) return;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.HasAuthority() && !Pawn.IsLocallyControlled()) return;
    const int32 Request = Bow.Request;
    UE_LOG(LogGHArchery,Verbose,TEXT("cancel id=%d world=%.3f seat=%d life=%d"),Request,
        GetWorld()->GetTimeSeconds(),Pawn.Mount().SeatRevision(),Pawn.Actions().Life());
    if (Block != EGHBowBlock::None && Pawn.IsLocallyControlled()) NotifyBow(GH::Archery::Reason(Block));
    Bow.Request = 0;
    if (Pawn.HasAuthority())
    {
        GetWorld()->GetTimerManager().ClearTimer(DrawWatch);
        Pawn.ForceNetUpdate();
        if (Pawn.GetController()) ClientRejectBow(Request,Block);
    }
    else ServerEndBow(Request,false,FVector::ForwardVector);
}

void UGHEquipmentComponent::ReleaseBow(FVector Direction)
{
    if (!DrawingBow() || GetNetMode()!=NM_Client || !CastChecked<APawn>(GetOwner())->IsLocallyControlled()) return;
    if (const auto Block = DrawBlock(Direction); Block != EGHBowBlock::None) return CancelBow(Block);
    NoticeUntil = 0.;
    Bow.Strength = BowCharge();
    Bow.Direction = Direction;
    ReleasedAt = GH::Archery::InputTime(*GetOwner());
    const double Recovery = GH::Debug::Read(GetWorld(), EGHParam::BowRecoveryMs) * .001;
    NextShot = ReleasedAt + FMath::Max(BowRules.Interval, Recovery);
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
    Arrow->StaySeconds = BowRules.StaySeconds;
    // 必要的起拉时间不额外增加点射威力。
    const float Charge = float(FMath::Max(0., (Bow.Strength - GH::Archery::QuickDraw) / (1. - GH::Archery::QuickDraw)));
    Arrow->Power = BowRules.Power + FMath::RoundToInt(BowRules.Bonus * Charge);
    Arrow->bFullDraw = Bow.Strength >= 1.f;
    Arrow->ShotId = Shots + 1;
    Arrow->ShooterLife = DrawLife;
    Arrow->Fired = GetWorld()->GetTimeSeconds();
    NextShot = Arrow->Fired + BowRules.Interval;
    Bow.FiredAt = Arrow->Fired;
    Bow.ReadyAt = NextShot;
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
    if (!bShoot) return CancelBow();
    if (const auto Block = DrawBlock(Direction); Block != EGHBowBlock::None) return CancelBow(Block);
    // 起拉从上一箭冷却结束后计时。两条消息同帧到达也必须完成起拉，再复核状态和扣箭。
    if (const double Wait = BowDrawWait(); Wait > 0.)
    {
        const auto Fire = FTimerDelegate::CreateUObject(this,&UGHEquipmentComponent::ServerEndBow_Implementation,
            Request,true,Direction);
        GetWorld()->GetTimerManager().SetTimer(DrawWatch,Fire,float(Wait),false);
        return;
    }
    if (!Shoot(Direction.GetSafeNormal())) return CancelBow(EGHBowBlock::Busy);
    Bow.Request = 0;
    GetOwner()->ForceNetUpdate();
}

void UGHEquipmentComponent::ClientRejectBow_Implementation(int32 Request, EGHBowBlock Block)
{
    if (Request != LastRequest) return;
    if (Block != EGHBowBlock::None && (DrawingBow() || ReleasedAt >= 0.))
        NotifyBow(GH::Archery::Reason(Block));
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

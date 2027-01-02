#include "Combat/GHRangedComponent.h"
#include "Planet/GHPlanetCatalog.h"
#include "Combat/GHArrow.h"
#include "Combat/GHRangedWeapons.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "TimerManager.h"
#include <gametools/combat/draw.hpp>

DEFINE_LOG_CATEGORY_STATIC(LogGHArchery,Log,All);

namespace GH::Archery
{
    // 点射也要走完举弓和起拉。满蓄时长不变，默认 320 毫秒后才可松弦。
    static gametools::combat::Draw Draw(const FGHBowPose& Pose)
    {
        constexpr double QuickDraw = .4;
        return {Pose.Duration, QuickDraw};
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

bool UGHRangedComponent::ArrowReady() const
{
    const auto& Pawn = Character();
    if (!Pawn.IsLocallyControlled() && !Pawn.HasAuthority())
    {
        const auto* Game = GetWorld()->GetGameState();
        return Bow.bHasArrow && (!Bow.ReadyAt || (Game && Game->GetServerWorldTimeSeconds() >= Bow.ReadyAt));
    }
    const auto* Bag = Inventory();
    return Bag && Bag->ArrowCount() > 0 && (Pawn.HasAuthority() || CanPredictShot()) && !BowCooldown();
}

double UGHRangedComponent::BowRemaining() const
{
    if (!DrawingBow()) return 0.;
    return FMath::Max(0.,Bow.Start+BowRules.Timeout-GH::Archery::InputTime(*GetOwner()));
}

double UGHRangedComponent::BowCooldown() const
{
    return RemainingCooldown(NextShot - GH::Archery::InputTime(*GetOwner()), ControlRecovery.BowUntil);
}

double UGHRangedComponent::BowDrawWait() const
{
    if (!DrawingBow()) return 0.;
    return FMath::Max(0.,GH::Archery::Draw(Bow).release_at(Bow.Start) - GH::Archery::InputTime(*GetOwner()));
}

void UGHRangedComponent::NotifyBow(const FText& Message)
{
    Notice = Message;
    NoticeUntil = FPlatformTime::Seconds()+1.5;
}

FText UGHRangedComponent::BowNotice() const
{
    return FPlatformTime::Seconds() < NoticeUntil ? Notice : FText::GetEmpty();
}

EGHBowBlock UGHRangedComponent::DrawBlock(FVector Direction) const
{
    const auto& Pawn = Character();
    if (GH::Planet::Protected(*GetWorld(), Pawn.GetActorLocation()) ||
        Pawn.HeldItem() != EGHHeldItem::Bow || Direction.ContainsNaN() || !Direction.IsNormalized() ||
        !Pawn.IsPlayerControlled() || Pawn.Health() <= 0 ||
        Pawn.GetTraversal() != EGHTraversal::None || Pawn.Hands().IsCarrying()) return EGHBowBlock::Busy;
    // 客户端到点才能按下。专服允许提前一个采样周期收到按压，抖动不能提前蓄力或发射。
    const auto* Bag = Inventory();
    const double Now = GH::Archery::InputTime(Pawn);
    if (!Bag || Bag->ArrowCount() <= 0) return EGHBowBlock::Empty;
    if (!DrawingBow())
    {
        const double Early = Pawn.HasAuthority() ? 1./GH::Debug::Read(GetWorld(),EGHParam::BowAimHz) : 0.;
        if (BowCooldown() > Early) return EGHBowBlock::Cooldown;
    }
    else
    {
        if (!DrawEpoch.Matches(Pawn)) return EGHBowBlock::Busy;
        if (Pawn.SeatRevision() != DrawSeat) return EGHBowBlock::Seat;
        if (Now - Bow.Start >= BowRules.Timeout) return EGHBowBlock::Expired;
    }
    if (Pawn.IsMounted())
    {
        if (!Pawn.Hands().CanEquip(EGHHeldItem::Bow)) return EGHBowBlock::Seat;
        return Pawn.Mount()->AllowsBow(Direction) ? EGHBowBlock::None : EGHBowBlock::Angle;
    }
    if (!Pawn.Actions().Allows(EGHMotion::Tool)) return EGHBowBlock::Busy;
    return AllowsShot(Direction,RangedProfile()) ? EGHBowBlock::None : EGHBowBlock::Angle;
}

float UGHRangedComponent::BowCharge() const
{
    if (!DrawingBow()) return Bow.Strength;
    const auto& Pawn = Character();
    const auto* Game = GetWorld()->GetGameState();
    const double Time = Pawn.IsLocallyControlled() || Pawn.HasAuthority() ? GH::Archery::InputTime(Pawn) :
        Game ? Game->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
    return GH::Archery::Draw(Bow).strength(Time - Bow.Start);
}

void UGHRangedComponent::StartDraw(int32 Request, FVector Direction)
{
    const auto& Pawn = Character();
    Pawn.Hands().InterruptGesture();
    ReleasedAt = -1.;
    NoticeUntil = 0.;
    DrawEpoch = FGHActionEpoch(Pawn);
    DrawSeat = Pawn.SeatRevision();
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
    BowRules.Power = int32(Profile.Damage.Get(GetWorld()));
    BowRules.Bonus = int32(Read(Profile.Bonus));
    BowRules.Effect = Profile.ReadEffect(FGHArrowEffect::EKind(int32(Read(Profile.ArrowEffect))), Read);
    BowRules.Speed = float(Read(Profile.SpeedCmS));
    BowRules.Range = float(Profile.RangeCm.Get(GetWorld()));
    BowRules.Radius = float(Profile.RadiusCm.Get(GetWorld()));
    BowRules.Height = float(Profile.HeightCm.Get(GetWorld()));
    BowRules.Interval = Profile.IntervalMs.Get(GetWorld())*.001;
    BowRules.AimPeriod = 1./Read(P::BowAimHz);
    BowRules.StaySeconds = float(Read(P::BowStayMs)*.001);
    BowRules.Timeout = Bow.Duration+Read(Profile.HoldMs)*.001;
    UE_LOG(LogGHArchery,Verbose,TEXT("draw id=%d seat=%d input=%.3f start=%.3f interval=%.3f"),
        Request,DrawSeat,GH::Archery::InputTime(Pawn),Bow.Start,BowRules.Interval);
    if (Pawn.HasAuthority())
    {
        GetWorld()->GetTimerManager().SetTimer(DrawWatch,this,&UGHRangedComponent::CheckDraw,
            float(Read(P::BowCheckMs)*.001),true);
        GetOwner()->ForceNetUpdate();
    }
}

bool UGHRangedComponent::BeginBow(FVector Direction)
{
    if (!CanPredictShot() || DrawingBow() || LastRequest == MAX_int32) return false;
    const auto Block = DrawBlock(Direction);
    if (Block != EGHBowBlock::None)
    {
        if (Block != EGHBowBlock::Cooldown) NotifyBow(GH::Archery::Reason(Block));
        return false;
    }
    StartDraw(LastRequest+1,Direction);
    ServerBeginBow(DrawEpoch, Bow.Request,DrawSeat,Direction);
    return true;
}

void UGHRangedComponent::ServerBeginBow_Implementation(const FGHActionEpoch& Epoch, int32 Request, int32 Seat, FVector_NetQuantizeNormal Direction)
{
    auto& Pawn = Character();
    if (GetNetMode() != NM_DedicatedServer)
    {
        if (Epoch.Matches(Pawn) && Request > LastRequest)
        {
            LastRequest = Request;
            ClientRejectBow(Epoch, Request, EGHBowBlock::Busy);
        }
        return;
    }
    if (!Epoch.Matches(Pawn) || Request <= LastRequest) return;
    LastRequest = Request;
    const auto Block = DrawingBow() ? EGHBowBlock::Busy :
        Pawn.SeatRevision()!=Seat ? EGHBowBlock::Seat : DrawBlock(Direction);
    if (Block != EGHBowBlock::None)
    {
        UE_LOG(LogGHArchery,Verbose,TEXT("reject id=%d seat=%d/%d life=%d/%d cooldown=%.3f"),
            Request,Seat,Pawn.SeatRevision(),Epoch.Life,Pawn.Actions().Life(),NextShot-GetWorld()->GetTimeSeconds());
        ClientRejectBow(Epoch, Request,Block);
        return;
    }
    StartDraw(Request,Direction.GetSafeNormal());
}

void UGHRangedComponent::AimBow(FVector Direction)
{
    if (!DrawingBow() || !Character().CanSendInput()) return;
    if (const auto Block = DrawBlock(Direction); Block != EGHBowBlock::None) return CancelBow(Block);
    Bow.Direction = Direction;
    const double Now = GH::Archery::InputTime(*GetOwner());
    // 静止时低频补发，避免最后一个不可靠样本丢失后旁观者一直朝向旧位置。
    if (Now < NextAim || (SentDirection.Equals(Direction,.002) && Now < NextAim+2.*BowRules.AimPeriod)) return;
    NextAim = Now+BowRules.AimPeriod;
    SentDirection = Direction;
    ServerAimBow(DrawEpoch, Bow.Request,++AimSample,Direction);
}

void UGHRangedComponent::ServerAimBow_Implementation(const FGHActionEpoch& Epoch, int32 Request, uint16 Sample, FVector_NetQuantizeNormal Direction)
{
    const double Now = GetWorld()->GetTimeSeconds();
    if (GetNetMode() != NM_DedicatedServer)
    {
        if (Epoch.Matches(Character()) && DrawingBow() && Request == Bow.Request) CancelBow(EGHBowBlock::Busy);
        return;
    }
    if (!Epoch.Matches(Character()) || !DrawingBow() || Request != Bow.Request ||
        PendingBowTarget || Sample <= AimSample || Now < NextAim) return;
    NextAim = Now+BowRules.AimPeriod*.75;
    AimSample = Sample;
    if (const auto Block = DrawBlock(Direction); Block != EGHBowBlock::None) return CancelBow(Block);
    Bow.Direction = Direction.GetSafeNormal();
    GetOwner()->ForceNetUpdate();
}

void UGHRangedComponent::CheckDraw()
{
    if (!DrawingBow()) return;
    if (const auto Block = DrawBlock(Bow.Direction); Block != EGHBowBlock::None) CancelBow(Block);
}

void UGHRangedComponent::CancelBow(EGHBowBlock Block)
{
    if (!DrawingBow()) return;
    auto& Pawn = Character();
    if (!Pawn.HasAuthority() && !Pawn.CanSendInput()) return;
    const int32 Request = Bow.Request;
    UE_LOG(LogGHArchery,Verbose,TEXT("cancel id=%d world=%.3f seat=%d life=%d"),Request,
        GetWorld()->GetTimeSeconds(),Pawn.SeatRevision(),Pawn.Actions().Life());
    if (Block != EGHBowBlock::None && Pawn.IsLocallyControlled()) NotifyBow(GH::Archery::Reason(Block));
    Bow.Request = 0;
    if (Pawn.HasAuthority())
    {
        PendingBowTarget.Reset();
        GetWorld()->GetTimerManager().ClearTimer(DrawWatch);
        Pawn.ForceNetUpdate();
        if (Pawn.GetNetConnection()) ClientRejectBow(DrawEpoch, Request,Block);
    }
    else ServerEndBow(DrawEpoch, Request,false,FVector::ZeroVector);
}

void UGHRangedComponent::ReleaseBowAt(FVector TargetPoint)
{
    if (!DrawingBow() || !Character().CanSendInput()) return;
    const FVector Direction = ShotDirection(TargetPoint);
    if (const auto Block = DrawBlock(Direction); Block != EGHBowBlock::None) return CancelBow(Block);
    NoticeUntil = 0.;
    SightPoint = TargetPoint;
    Bow.Strength = BowCharge();
    Bow.Direction = Direction;
    ReleasedAt = GH::Archery::InputTime(*GetOwner());
    const double Recovery = GH::Debug::Read(GetWorld(), EGHParam::BowRecoveryMs) * .001;
    NextShot = ReleasedAt + FMath::Max(BowRules.Interval, Recovery);
    const int32 Request = Bow.Request;
    UE_LOG(LogGHArchery,Verbose,TEXT("release id=%d ready=%.3f"),Request,NextShot);
    Bow.Request = 0;
    ServerEndBow(DrawEpoch, Request,true,TargetPoint);
}

bool UGHRangedComponent::Shoot(FVector Direction)
{
    auto* Pawn = &Character();
    auto* Bag = Inventory();
    if (!Bag || Shots == MAX_int32 || GetWorld()->GetTimeSeconds() < NextShot) return false;
    const FGHArrowSource Source(*Pawn);
    const int32 Request = Bow.Request;
    const FTransform Launch(Direction.Rotation(),ShotOrigin());
    // 装载碰撞与延迟生成均会触发回调。旧松弦不能借用同一角色的新拉弓。
    const auto Current = [&]
    {
        return IsValid(this) && Source.Get() == Pawn && Bow.Request == Request && PendingBowTarget &&
            Inventory() == Bag && ShotOrigin() == Launch.GetLocation();
    };
    if (!GH::Archery::EnsureShot(*GetWorld(), Launch.GetLocation(), Direction, BowRules.Range, BowRules.Radius) ||
        !Current()) return false;
    auto* Arrow = GetWorld()->SpawnActorDeferred<AGHArrow>(AGHArrow::StaticClass(),Launch,Pawn,Pawn,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!IsValid(Arrow)) return false;
    if (!Current() || !Bag->GetSnapshot().Layout.Has(GH::Pack::EEntry::Bow) ||
        DrawBlock(Direction) != EGHBowBlock::None || !Bag->SpendArrow())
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
    Arrow->Power = GH::Archery::Draw(Bow).power(Bow.Strength, BowRules.Power, BowRules.Bonus);
    Arrow->bFullDraw = Bow.Strength >= 1.f;
    Arrow->ShotId = Shots + 1;
    Arrow->Source = Source;
    Arrow->Scope = FGHTargetScope(*Pawn);
    Arrow->Effect = BowRules.Effect;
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

void UGHRangedComponent::ServerEndBow_Implementation(const FGHActionEpoch& Epoch, int32 Request, bool bShoot, FVector_NetQuantize10 TargetPoint)
{
    // 首次松弦已锁定落点。等待起拉期间不再接受同号释放或取消，专服仍能主动中断。
    if (GetNetMode() != NM_DedicatedServer)
    {
        if (Epoch.Matches(Character()) && DrawingBow() && Request==Bow.Request)
            CancelBow(EGHBowBlock::Busy);
        return;
    }
    if (!Epoch.Matches(Character()) || !DrawingBow() || Request!=Bow.Request || PendingBowTarget) return;
    if (!bShoot) return CancelBow();
    GetWorld()->GetTimerManager().ClearTimer(DrawWatch);
    PendingBowTarget = FVector(TargetPoint);
    FinishBowShot(Epoch, Request);
}

void UGHRangedComponent::FinishBowShot(FGHActionEpoch Epoch, int32 Request)
{
    if (!Epoch.Matches(Character()) || !DrawingBow() || Request!=Bow.Request || !PendingBowTarget) return;
    // 等待期间角色可能移动或转向。发射前用最新出箭点重算射向并复核射界。
    const FVector Direction = ShotDirection(*PendingBowTarget);
    if (const auto Block = DrawBlock(Direction); Block != EGHBowBlock::None) return CancelBow(Block);
    if (const double Wait = BowDrawWait(); Wait > 0.)
    {
        const auto Fire = FTimerDelegate::CreateUObject(this,&UGHRangedComponent::FinishBowShot, Epoch, Request);
        GetWorld()->GetTimerManager().SetTimer(DrawWatch,Fire,float(Wait),false);
        return;
    }
    const bool bFired = Shoot(Direction);
    // 生成箭体会触发场景回调，回到当前栈时可能已换人或重新拉弓。
    if (!IsValid(this) || !Epoch.Matches(Character()) || Bow.Request != Request) return;
    if (!bFired) return CancelBow(EGHBowBlock::Busy);
    PendingBowTarget.Reset();
    Bow.Request = 0;
    GetOwner()->ForceNetUpdate();
}

void UGHRangedComponent::ClientRejectBow_Implementation(const FGHActionEpoch& Epoch, int32 Request, EGHBowBlock Block)
{
    if (!Epoch.Matches(Character()) || Request != LastRequest) return;
    if (Block != EGHBowBlock::None && (DrawingBow() || ReleasedAt >= 0.))
        NotifyBow(GH::Archery::Reason(Block));
    Bow.Request = 0;
    ReleasedAt = -1.;
    NextShot = 0.;
}

void UGHRangedComponent::OnRep_Bow(const FGHBowPose& Previous)
{
    DrawEpoch = {};
    if (Bow.FiredAt > Previous.FiredAt)
    {
        // 进入网络相关范围时，已经结束的松弦不再从头播放。
        const auto* Game = GetWorld()->GetGameState();
        const double Age = Game ? FMath::Max(0.,Game->GetServerWorldTimeSeconds()-Bow.FiredAt) : 0.;
        ReleasedAt = FPlatformTime::Seconds()-Age;
    }
    if (DrawingBow()) Character().Hands().InterruptGesture();
}

void UGHRangedComponent::SetArrowAvailability(bool bHasArrow)
{
    if (!GetOwner()->HasAuthority() || Bow.bHasArrow == bHasArrow) return;
    Bow.bHasArrow = bHasArrow;
    GetOwner()->ForceNetUpdate();
}

void UGHRangedComponent::ServerMakeArrows_Implementation(const FGHActionEpoch& Epoch, int32 ExpectedRevision)
{
    auto& Pawn = Character();
    if (GetNetMode() != NM_DedicatedServer)
        return ClientRefill(Epoch, INVTEXT("当前无法制箭"));
    if (!Pawn.HasAuthority())
        return ClientRefill(Epoch, INVTEXT("当前无法制箭"));
    if (!Epoch.Matches(Pawn))
        return ClientRefill(Epoch, INVTEXT("状态已变化，请重新制箭"));
    if (Pawn.HeldItem() != EGHHeldItem::Bow)
        return ClientRefill(Epoch, INVTEXT("请先装备弓"));
    auto* Bag = Inventory();
    const auto* Profile = RangedProfile();
    if (!Bag || !Profile) return ClientRefill(Epoch, INVTEXT("当前无法制箭"));
    const FGHActorAuthority Author(Pawn);
    const auto Entry = Pawn.Hands().HeldEntry();
    const auto CanMake = [&]
    {
        return IsValid(this) && Author.Player() == &Pawn && Inventory() == Bag &&
            Pawn.Hands().HeldEntry() == Entry && Pawn.Actions().Allows(EGHMotion::Interact);
    };
    if (!CanMake()) return ClientRefill(Epoch, INVTEXT("请在步行且未拉弓时制箭"));
    if (ExpectedRevision != Bag->GetSnapshot().Revision) return ClientRefill(Epoch, INVTEXT("背包已变化，请重新制箭"));
    const int32 Limit = int32(Profile->Capacity.Get(GetWorld()));
    if (Bag->ArrowCount() >= Limit) return ClientRefill(Epoch, INVTEXT("箭袋已满"));
    const int32 WoodCost = int32(GH::Debug::Read(GetWorld(), Profile->Wood));
    const int32 Bundle = int32(GH::Debug::Read(GetWorld(), Profile->Bundle));
    const int32 Added = Bag->MakeArrows(ExpectedRevision, WoodCost, Bundle, Limit, CanMake);
    if (!Added) return ClientRefill(Epoch, INVTEXT("制箭失败，请检查木材和背包"));
    ClientRefill(Epoch, FText::Format(INVTEXT("已补充 {0} 支箭"), FText::AsNumber(Added)));
}

void UGHRangedComponent::ClientRefill_Implementation(const FGHActionEpoch& Epoch, const FText& Message)
{
    if (Epoch.Matches(Character()) && Character().HeldItem() == EGHHeldItem::Bow) NotifyBow(Message);
}

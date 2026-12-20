#include "Action/GHActions.h"
#include "Abilities/GHAbilities.h"
#include "Abilities/GHSkillCatalog.h"
#include "AbilitySystemComponent.h"
#include "Combat/GHBeast.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Journey/GHJourney.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetMovement.h"
#include <gametools/action/action.hpp>

DEFINE_LOG_CATEGORY_STATIC(LogGHMelee, Log, All);

namespace GH::Actions
{
    using namespace gametools::action;
    using M = EGHMotion;
    constexpr Mask Fallen = 1, Riding = 2, Traversing = 4;
    constexpr Mask Evade = 1, Follow = 2, Release = 4;
    using namespace GH::Melee;
    using P = EGHParam;

    static FGHPressRules ReadPress(const AGHPlanetCharacter& Pawn)
    {
        const UWorld* World = Pawn.GetWorld();
        FGHPressRules Rules;
        if (!Rules.Melee.Read(World, Pack::EEntry(Pawn.Hands().HeldEntry()))) return Rules;
        Rules.Life = Pawn.Actions().Life();
        // 正式运行也读取同一份参数表的默认值。按压期间沿用本次快照。
        const auto* Store = World ? World->GetSubsystem<UGHDebugTuning>() : nullptr;
        const auto V = [&](P Id){ return int32(Store ? Store->Get(Id) : Debug::Read(nullptr, Id)); };
        Rules.Timing.LightMs = V(P::LightMs);
        Rules.Timing.HeavyMs = V(P::HeavyMs);
        Rules.Timing.FullMs = V(P::FullMs);
        Rules.Timing.TimeoutMs = V(P::TimeoutMs);
        Rules.BufferMs = V(P::BufferMs);
        Rules.StrikeMs = V(P::StrikeMs);
        Rules.StrikeEvadeMs = V(P::StrikeEvadeMs);
        Rules.ComboOpenMs = V(P::ComboOpenMs);
        Rules.ComboCloseMs = V(P::ComboCloseMs);
        Rules.HeavyDurationMs = V(P::HeavyDurationMs);
        Rules.HeavyEvadeMs = V(P::HeavyEvadeMs);
        Rules.Damage[0] = V(P::FirstPower);
        Rules.Damage[1] = V(P::SecondPower);
        Rules.Damage[2] = V(P::ThirdPower);
        Rules.ChargePower = V(P::ChargePower);
        Rules.ChargeStepMs = V(P::ChargeStepMs);
        return Rules;
    }

    // 全身、交互、装备三组。基础移动仍交给移动组件，只有全身动作能开打断窗口。
    static Spec Rule(M Move, int32 DurationMs = 0)
    {
        const uint32 Id = uint32(Move);
        constexpr Mask Stop = Fallen | Riding | Traversing;
        switch (Move)
        {
        case M::Guard: return {Id,0,10,DurationMs ? DurationMs : GetDefault<UGHTrainingRules>()->Guard.DurationMs,0,Stop};
        case M::MultiHit: return {Id,0,10,DurationMs ? DurationMs : GetDefault<UGHTrainingRules>()->MultiHit.DurationMs,0,Stop};
        case M::Strike: return {Id,0,10,DurationMs ? DurationMs : Defaults::StrikeMs,0,Stop,0,Follow};
        case M::Charge: return {Id,0,15,DurationMs ? DurationMs : TimeoutMs,0,Stop};
        case M::Heavy: return {Id,0,20,DurationMs ? DurationMs : Defaults::HeavyDurationMs,0,Stop,0,Release};
        // 准入查询仅需正时长，已启动的疾步一律取动作帧的技能时长。
        case M::Dash: return {Id,0,Defaults::DashPriority,DurationMs ? DurationMs : 1,0,Stop,0,Evade};
        case M::Roll: case M::Slide: return {Id,0,Defaults::EvadePriority,1,0,Stop,0,Evade};
        case M::Mount: return {Id,0,1,1,0,Stop};
        case M::Dismount: return {Id,0,1,1,Riding,Fallen | Traversing};
        case M::Jump: return {Id,0,1,1,0,Stop};
        case M::Tool: case M::Interact: case M::Pickup: return {Id,1,1,1,0,Stop};
        case M::Equip: return {Id,2,1,1,0,Stop};
        default: return {};
        }
    }

    static void ClearStrike(FGHActionFrame& Frame)
    {
        Frame.SkillId = 0;
        Frame.Tier = 0;
        Frame.SwordWind = 0;
        Frame.WeaponEntry = 0;
        Frame.bSword = false;
        Frame.BeginMs = Frame.EndMs = 0;
        Frame.StrikeUp = Frame.StrikeDirection = FVector::ZeroVector;
    }

    // 按下只开始准备，重击与轻击一样在实际出手时复核接招截止时间。
    static bool LinkHeavy(const FGHActionFrame& Frame, int64 Time)
    {
        return Frame.Motion == M::Heavy && Frame.bSword && Frame.Combo > 0 &&
            Frame.Combo < SwordSteps && Frame.PressId && Frame.PressedMs >= Frame.StartedMs &&
            Time - Frame.StartedMs < Frame.ComboCloseMs;
    }

    static uint8 SwordWind(const FGHActionFrame& Frame, int64 Time)
    {
        int64 Start = Frame.PressedMs + Frame.Timing.LightMs;
        if (Frame.Motion == M::Strike || Frame.Motion == M::Heavy)
        {
            // 跨过接招截止只改变出招段数，抬剑进度仍从最初让出动作的位置算起。
            const int32 Ready = LinkHeavy(Frame,Frame.PressedMs) ? Frame.ComboOpenMs : Frame.DurationMs;
            Start = FMath::Max(Start,Frame.StartedMs+Ready);
        }
        return uint8(FMath::Clamp<int64>(Time - Start,0,160) * 255 / 160);
    }

    // 蓄力与连段共用原始按下时间。剑重击在上一刀接触结束后才可接下一刀。
    static FGHActionFrame Effective(FGHActionFrame Frame, int64 Time)
    {
        if (!Frame.PressId) return Frame;
        const auto StageNow = Frame.Timing.Stage(Time - Frame.PressedMs);
        const bool bChain = LinkHeavy(Frame,Time);
        const int64 Ready = bChain ? Frame.ComboOpenMs : Rule(Frame.Motion, Frame.DurationMs).duration_ms;
        if (StageNow != EStage::Tap && Time - Frame.StartedMs >= Ready)
        {
            const uint8 Wind = SwordWind(Frame,Time);
            ClearStrike(Frame);
            Frame.SwordWind = Wind;
            Frame.Motion = M::Charge;
            Frame.StartedMs = Frame.PressedMs;
            // 与持续格挡相同，等待松手或明确的打断事件，蓄力上限只限制伤害。
            Frame.DurationMs = MAX_int32;
            Frame.Combo = bChain ? Frame.Combo + 1 : 1;
        }
        return Frame;
    }

    static void DropPress(FGHActionFrame& Frame)
    {
        Frame.PressId = 0;
        Frame.PressedMs = 0;
    }

    static float PhaseAt(const FGHActionFrame& Frame, int64 Age, int64 Duration)
    {
        if (Age >= Duration) return 0.f;
        if (Frame.Motion == M::Charge && Frame.PressId)
            return FMath::Min(1.f,float(Age) / Frame.Timing.FullMs);
        return float(Age) / float(Duration);
    }

    static void DropQueue(FGHActionFrame& Frame)
    {
        Frame.QueuedId = 0;
        Frame.ExpiresMs = 0;
    }

    // 只保留一招。连段窗口尚未开放时先等当前动作，窗口开放后才消耗缓存时长。
    static void QueueRelease(FGHActionFrame& Frame, M Move, int64 Time, int32 BufferWindowMs)
    {
        int64 Ready = Time;
        if (Frame.Motion == M::Strike || Frame.Motion == M::Heavy)
        {
            const bool bChain = Move == M::Strike ?
                Frame.Motion == M::Strike && Frame.Combo < LightSteps(Frame.bSword) : LinkHeavy(Frame,Time);
            Ready = FMath::Max(Time,Frame.StartedMs + (bChain ? Frame.ComboOpenMs : Frame.DurationMs));
        }
        Frame.QueuedId = Frame.PressId;
        Frame.ExpiresMs = Ready + BufferWindowMs;
        DropPress(Frame);
    }

    static Decision Check(const AGHPlanetCharacter& Pawn, const FGHActionFrame& Source,
                          int64 Now, M Request, bool bBuffer)
    {
        const auto Frame = Effective(Source, Now);
        auto Spec = Rule(Request);
        Mask Tags = Pawn.Health() <= 0 ? Fallen : 0;
        if (Pawn.Mount().IsMounted()) Tags |= Riding;
        if (Pawn.GetTraversal() != EGHTraversal::None) Tags |= Traversing;
        // 瞬时操作只做查询，不为装备或工具制造第二个计时器。
        Slot Slots[3]{};
        Slots[0].excludes = 6;
        Slots[1].excludes = Slots[2].excludes = 1;
        Window Windows[2]{};
        if (Frame.Motion != M::Idle)
        {
            const auto Old = Rule(Frame.Motion, Frame.DurationMs);
            const int64 Elapsed = FMath::Max<int64>(Now - Frame.StartedMs, 0);
            if (Elapsed < Old.duration_ms)
            {
                Slots[0].active = {Old.id, 1, Old.priority, Old.duration_ms, Elapsed};
                if (Frame.Motion == M::Strike)
                {
                    Windows[0] = {Frame.EvadeFromMs,Old.duration_ms,Evade};
                    if (Frame.Combo < LightSteps(Frame.bSword) && Request == M::Strike)
                    {
                        Windows[1] = {Frame.ComboOpenMs,Old.duration_ms,Follow};
                        ++Spec.priority;
                    }
                }
                else if (Frame.Motion == M::Guard || Frame.Motion == M::MultiHit || Frame.Motion == M::Heavy)
                    Windows[0] = {Frame.EvadeFromMs, Old.duration_ms, Evade};
                else if (Frame.Motion == M::Charge) Windows[0] = {0,Old.duration_ms,Evade | Release};
            }
        }
        if (Request == M::Heavy && Slots[0].active.id != uint32(M::Charge))
        {
            // 前招尚未让出动作槽，提前松手的重击只能排队，不能绕过 Charge 直接出招。
            const auto Active = Slots[0].active.id;
            if (bBuffer && (Active == uint32(M::Strike) || Active == uint32(M::Heavy))) return {Status::Buffered};
            return {Status::MissingTags};
        }
        return decide(Slots,Spec,Tags,Windows,bBuffer ? BufferMode::OnConflict : BufferMode::Never);
    }

    static FGHActionFrame StartFrame(M Move, int32 Serial, int64 Time)
    {
        FGHActionFrame Frame;
        Frame.Motion = Move;
        Frame.StartedMs = Time;
        Frame.Serial = Serial == MAX_int32 ? MAX_int32 : Serial + 1;
        Frame.Instance = Frame.Serial;
        return Frame;
    }

    static uint8 NextCombo(const FGHActionFrame& Frame, int64 Time, uint8 WeaponEntry)
    {
        const int64 Age = Time - Frame.StartedMs;
        if (Frame.Motion == M::Strike && Frame.WeaponEntry == WeaponEntry && Frame.Combo < LightSteps(Frame.bSword) &&
            Age >= Frame.ComboOpenMs && Age < Frame.ComboCloseMs)
            return Frame.Combo + 1;
        return 1;
    }

    static UGHJourney* Journal(AGHPlanetCharacter& Pawn)
    {
        auto* Controller = Pawn.GetController();
        return Controller ? Controller->FindComponentByClass<UGHJourney>() : nullptr;
    }
}

UGHActions::UGHActions()
{
    SetIsReplicatedByDefault(true);
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UGHActions::BeginPlay()
{
    Super::BeginPlay();
    if (!GetOwner()->HasAuthority()) return;
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    auto* System = Pawn->GetAbilitySystemComponent();
    System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(),float(GH::Debug::Read(GetWorld(),EGHParam::HealthLimit)));
    System->SetNumericAttributeBase(UGHVitals::GetStaminaAttribute(),float(GH::Debug::Read(GetWorld(),EGHParam::StaminaLimit)));
}

void UGHActions::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UGHActions, Authoritative);
    DOREPLIFETIME(UGHActions, LifeId);
    DOREPLIFETIME(UGHActions, Counter);
}

int64 UGHActions::Now() const
{
    const auto* Game = GetWorld()->GetGameState();
    return FMath::Max<int64>(0, FMath::FloorToInt64(1000. * (Game ?
        Game->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds())));
}

const FGHActionFrame& UGHActions::Visible() const
{
    if (PredictionId) return Predicted;
    return Confirmed.Serial > Authoritative.Serial ? Confirmed : Authoritative;
}

FGHActionFrame UGHActions::QueuedPress(int64 Time) const
{
    // 用松手时的实际按压时长复原本次输入。后一次按压和排队等待都不能改变分档。
    auto Frame = Authoritative;
    Frame.PressId = Frame.QueuedId;
    Frame.PressedMs = Time - QueuedHeldMs;
    Frame.Timing = QueuedRules.Timing;
    return Frame;
}

EGHMotion UGHActions::Current(float* Phase) const
{
    const int64 Time = Now();
    const auto State = GH::Actions::Effective(Visible(), Time);
    const int64 Age = FMath::Max<int64>(0, Time - State.StartedMs);
    const int64 Length = GH::Actions::Rule(State.Motion, State.DurationMs).duration_ms;
    if (Phase) *Phase = GH::Actions::PhaseAt(State,Age,Length);
    return Age < Length ? State.Motion : EGHMotion::Idle;
}

FGHActionView UGHActions::Describe(const FGHActionFrame& Frame, int64 Time)
{
    FGHActionView Result;
    Result.Frame = GH::Actions::Effective(Frame, Time);
    auto& Move = Result.Frame;
    Result.AgeMs = FMath::Max<int64>(0, Time - Move.StartedMs);
    if (Frame.PressId) Result.HeldMs = FMath::Max<int64>(0, Time - Frame.PressedMs);
    const int64 Length = GH::Actions::Rule(Move.Motion, Move.DurationMs).duration_ms;
    Result.Phase = GH::Actions::PhaseAt(Move,Result.AgeMs,Length);
    if (Result.AgeMs >= Length) Move.Motion = EGHMotion::Idle;
    if (Move.Motion == EGHMotion::Idle) GH::Actions::ClearStrike(Move);
    if (Move.Motion == EGHMotion::Idle && Result.HeldMs >= 0)
        Result.AgeMs = Result.HeldMs;
    if ((Move.Motion == EGHMotion::Charge || Move.Motion == EGHMotion::Idle) && Result.HeldMs >= 0)
        Move.OriginPress = Frame.PressId;
    return Result;
}

FGHActionView UGHActions::View() const
{
    const auto& Frame = Visible();
    const int64 Time = Now();
    auto Result = Describe(Frame, Time);
    if (Result.Frame.Motion == EGHMotion::Idle && Result.HeldMs >= 0)
    {
        // 预备姿势按本次按下和当前武器选段。真正出手时再检查接续窗口。
        const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
        Result.PrepareCombo = GH::Actions::NextCombo(Frame,Time,Pawn.Hands().HeldEntry());
    }
    Result.Life = LifeId;
    Result.bPredicted = IsPredicting();
    return Result;
}

uint8 UGHActions::Combo() const
{
    const auto Motion = Current();
    return Motion == EGHMotion::Strike || Motion == EGHMotion::Heavy ? Visible().Combo : 0;
}

bool UGHActions::CanSwitch(const FGHActionFrame& Frame, EGHMotion Move) const
{
    if (Frame.Serial == MAX_int32) return false;
    // 到达时长但尚未处理尾帧时，换装、上车或起新招都不能吞掉最后一段。
    // 闪避有独立的打断入口，会先结算切换左侧的接触。
    return !Swing.Serial || Move == EGHMotion::Roll || Move == EGHMotion::Slide || Move == EGHMotion::Dash;
}

bool UGHActions::Allows(EGHMotion Move) const
{
    const auto& Frame = Visible();
    if (!CanSwitch(Frame, Move)) return false;
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    // 拾取可打断拉弓。其余交互必须先结束拉弓，迟到的工作手势也走这条准入规则。
    if (Move == EGHMotion::Interact && Pawn.Hands().DrawingBow()) return false;
    // 换装可以放下剑，不能借换装打断其他全身动作。
    if (Move == EGHMotion::Equip && Frame.Motion == EGHMotion::Guard && Frame.bSword)
        return GH::Actions::Check(Pawn,{},Now(),Move,false).accepted();
    if (Move == EGHMotion::Equip && Frame.PressId)
    {
        // 换装可放弃尚未出手的按压，但仍要遵守上一招的收招时间。
        auto Before = Frame;
        GH::Actions::DropPress(Before);
        return GH::Actions::Check(Pawn,Before,Now(),Move,false).accepted();
    }
    return GH::Actions::Check(Pawn,Frame,Now(),Move,false).accepted();
}

UGHActions::EMeleePlan UGHActions::PlanMelee(const FMeleeRelease& Shot, bool bPredict) const
{
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const auto Decision = GH::Actions::Check(Pawn, Shot.Before, Shot.Time, Shot.Move, true);
    if (Decision.accepted() && CanSwitch(Shot.Before, Shot.Move)) return EMeleePlan::Start;
    // 客户端允许暂存未获准的轻点，最终以专服回执为准。
    if (Shot.Rules.BufferMs > 0 && (Decision.status == gametools::action::Status::Buffered ||
        (bPredict && Shot.Move == EGHMotion::Strike))) return EMeleePlan::Queue;
    return EMeleePlan::Drop;
}

int64 UGHActions::HeldMs() const
{
    const auto& State = Visible();
    if (!State.PressId) return -1;
    return FMath::Max<int64>(0, Now() - State.PressedMs);
}

int32 UGHActions::ChargePercent() const
{
    return int32(FMath::Clamp<int64>(100 * HeldMs() / ChargeTiming().FullMs, 0, 100));
}

int32 UGHActions::Power(bool bHeavy) const
{
    const auto& Rules = Visible().PressId || Visible().Motion == EGHMotion::Charge
        ? PressRules : GH::Actions::ReadPress(*CastChecked<AGHPlanetCharacter>(GetOwner()));
    if (!bHeavy) return Rules.TapPower(GH::Actions::NextCombo(Visible(),Now(),Rules.Melee.Shape.WeaponEntry));
    const int64 Time = Now();
    return Rules.Power(Time - GH::Actions::Effective(Visible(), Time).StartedMs);
}

FGHActionFrame UGHActions::Next(EGHMotion Move, const FGHSkillDefinition* Skill) const
{
    auto Frame = GH::Actions::StartFrame(Move, Visible().Serial, Now());
    if (Move == EGHMotion::Dash && Skill)
    {
        Frame.SkillId = Skill->Id;
        Frame.DurationMs = Skill->DurationMs;
    }
    else if (Move == EGHMotion::Charge)
    {
        Frame.WeaponEntry = PressRules.Melee.Shape.WeaponEntry;
        Frame.Timing = PressRules.Timing;
        Frame.DurationMs = PressRules.Timing.TimeoutMs;
    }
    return Frame;
}

FGHActionFrame UGHActions::NextMelee(const FMeleeRelease& Shot) const
{
    const auto& Before = Shot.Before;
    const auto& Rules = Shot.Rules;
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    auto Frame = GH::Actions::StartFrame(Shot.Move, Before.Serial, Shot.Time);
    Frame.OriginPress = Before.PressId;
    Frame.WeaponEntry = Rules.Melee.Shape.WeaponEntry;
    if (Shot.Move == EGHMotion::Strike)
    {
        Frame.Combo = GH::Actions::NextCombo(Before,Frame.StartedMs,Frame.WeaponEntry);
        Frame.DurationMs = Rules.StrikeMs;
        Frame.EvadeFromMs = Rules.StrikeEvadeMs;
        Frame.ComboOpenMs = Rules.ComboOpenMs;
        Frame.ComboCloseMs = Rules.ComboCloseMs;
    }
    else
    {
        Frame.DurationMs = Rules.HeavyDurationMs;
        Frame.EvadeFromMs = Rules.HeavyEvadeMs;
        if (Rules.Melee.Shape.bSword)
        {
            Frame.Combo = Before.WeaponEntry == Frame.WeaponEntry && GH::Actions::LinkHeavy(Before,Frame.StartedMs) ?
                Before.Combo + 1 : 1;
            Frame.SwordWind = GH::Actions::SwordWind(Before,Frame.StartedMs);
            Frame.ComboCloseMs = Frame.DurationMs + Rules.ComboCloseMs - Rules.StrikeMs;
        }
    }
    Frame.Tier = uint8(Shot.Tier);
    Frame.bSword = Rules.Melee.Shape.bSword;
    const FIntPoint Contact = Rules.Melee.Window(Frame.Tier, Frame.Combo);
    Frame.BeginMs = Contact.X;
    Frame.EndMs = Contact.Y;
    if (Frame.bSword)
    {
        const auto Cut = GH::Melee::SwordCut(Shot.Move == EGHMotion::Heavy,Frame.Combo);
        // 扩大判定时段不能挤占下一刀的接招时间，也不改变重击原本的接招起点。
        const int32 Limit = Shot.Move == EGHMotion::Strike ? Frame.ComboOpenMs : FMath::Max(Frame.EndMs,Frame.EvadeFromMs);
        Frame.EndMs = FMath::Min(Frame.EndMs + Cut.FollowMs,Limit);
    }
    if (Frame.bSword && Shot.Move == EGHMotion::Heavy)
        Frame.ComboOpenMs = FMath::Max(Frame.EndMs,Frame.EvadeFromMs);
    Frame.StrikeUp = (Pawn.GetActorLocation() - GH::Planet::HomeCenter).GetSafeNormal();
    Frame.StrikeDirection = GH::Melee::Facing(Pawn, Frame.StrikeUp);
    return Frame;
}

void UGHActions::RefreshTickEnabled()
{
    const bool bServerWork = Swing.Serial || Active.Instance || Authoritative.PressId || Authoritative.QueuedId ||
        Authoritative.bGuardQueued;
    SetComponentTickEnabled(GetOwner()->HasAuthority() ? bServerWork : Buffered != EGHMotion::Idle);
}

void UGHActions::Publish(const FGHActionFrame& Frame)
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const int32 Serial = Authoritative.Serial;
    // 打断只停止剩余位移，已提交的消耗和冷却仍归 GAS 管理。
    if (Authoritative.Motion == EGHMotion::Dash && Frame.Motion != EGHMotion::Dash)
        Pawn.GetCharacterMovement()->RemoveRootMotionSource(GH::Skills::DashRootMotion);
    Authoritative = Frame;
    if (Serial < MAX_int32) Authoritative.Serial = Serial + 1;
    if (Swing.Serial) Swing = {};
    RefreshTickEnabled();
    Pawn.ForceNetUpdate();
}

void UGHActions::ServerSwordGuard_Implementation(bool bRaised, int32 ExpectedLife)
{
    if (ExpectedLife != LifeId) return;
    if (!bRaised)
    {
        CancelQueuedGuard();
        if (Authoritative.Motion == EGHMotion::Guard && Authoritative.bSword) Commit(EGHMotion::Idle);
        return;
    }
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Authoritative.bGuardQueued || !Pawn.IsPlayerControlled() || Pawn.Health() <= 0 ||
        Pawn.HeldItem() != EGHHeldItem::Sword || Pawn.Mount().IsMounted() ||
        Pawn.GetTraversal() != EGHTraversal::None) return;

    // 挥剑判定结束后仍要等本刀完整收招才能格挡。
    if (Authoritative.bSword && (Authoritative.Motion == EGHMotion::Strike || Authoritative.Motion == EGHMotion::Heavy) &&
        (Active.Instance || Now() - Authoritative.StartedMs < Authoritative.DurationMs))
    {
        if (Authoritative.WeaponEntry != Pawn.Hands().HeldEntry()) return;
        auto Frame = Authoritative;
        // 防御优先于尚未出手的下一刀，不改变本刀的实例、命中窗口或朝向。
        GH::Actions::DropPress(Frame);
        GH::Actions::DropQueue(Frame);
        Frame.bGuardQueued = true;
        Publish(Frame);
        return;
    }
    RaiseSwordGuard();
}

void UGHActions::CancelQueuedGuard()
{
    if (!Authoritative.bGuardQueued) return;
    auto Frame = Authoritative;
    Frame.bGuardQueued = false;
    Publish(Frame);
}

void UGHActions::RaiseSwordGuard()
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.IsPlayerControlled() || Pawn.HeldItem() != EGHHeldItem::Sword || Active.Instance ||
        Authoritative.PressId || Authoritative.QueuedId || !Allows(EGHMotion::Guard)) return;

    const auto Rules = FGHTrainingSnapshot(GetWorld()).Guard;
    if (!Rules.Valid()) return;
    Guard = Rules;
    auto Frame = Next(EGHMotion::Guard);
    // 持续格挡由松键、破防、闪避或换装结束。连续点按不能反复刷新招架窗口。
    Frame.bSword = true;
    Frame.WeaponEntry = Pawn.Hands().HeldEntry();
    Frame.DurationMs = MAX_int32;
    Frame.ParryMs = Frame.StartedMs >= NextSwordParryMs ? Guard.ParryMs : 0;
    NextSwordParryMs = Frame.StartedMs + Guard.DurationMs;
    Publish(Frame);
    Pawn.Hands().StopUse();
}

void UGHActions::Commit(EGHMotion Move, const FGHSkillDefinition* Skill)
{
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn->HasAuthority() || (Move == EGHMotion::Dash && !Skill)) return;
    // 普通出手只经 TryStartMelee，其他动作不能绕过按压编号和目标授权。
    if (Move == EGHMotion::Strike || Move == EGHMotion::Heavy) return;
    if (Move == EGHMotion::Dash && Swing.Serial) AdvanceSwing();
    if (Move == EGHMotion::Idle) CancelMelee(EGHMissReason::Interrupted);
    else if (Active.Instance) AdvanceMelee(Now(), true);
    if (Move == EGHMotion::Charge) PressRules = GH::Actions::ReadPress(*Pawn);
    Publish(Next(Move,Skill));
    Pawn->Hands().StopUse();
}

bool UGHActions::Press(int32 Id, AGHBeast* Beast)
{
    using namespace GH::Actions;
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.HasAuthority() || Id <= 0 || (Beast && !Beast->Health()) || HeldMs() >= 0 ||
        !GH::Planet::CanMelee(Pawn.HeldItem()) || Authoritative.Serial == MAX_int32) return false;
    const int64 Time = Now();
    // 练习动作结算和持剑等待格挡期间都不接受下一次攻击按压。
    if (Swing.Serial || Authoritative.bGuardQueued || (Authoritative.Motion == M::Guard && Current() == M::Guard))
        return false;
    const auto Result = Check(Pawn, Authoritative, Time, M::Charge, true);
    if (!Result.accepted() && Result.status != Status::Buffered) return false;
    auto Frame = Authoritative;
    Frame.PressId = Id;
    Frame.PressedMs = Time;
    PressRules = ReadPress(Pawn);
    if (!PressRules.Life) return false;
    Frame.Timing = PressRules.Timing;
    PressBeast = Beast;
    PressEncounter = Beast ? Beast->Encounter() : 0;
    Publish(Frame);
    return true;
}

bool UGHActions::CancelPress(int32 Id)
{
    if (!GetOwner()->HasAuthority() || Id <= 0) return false;
    auto Frame = Authoritative;
    if (Frame.PressId == Id) GH::Actions::DropPress(Frame);
    else if (Frame.QueuedId != Id) return false;
    GH::Actions::DropQueue(Frame);
    UE_LOG(LogGHMelee, Verbose, TEXT("Melee cancel id=%d ms=%lld"), Id,
        Authoritative.PressId == Id ? Now() - Authoritative.PressedMs : 0LL);
    Publish(Frame);
    return true;
}

bool UGHActions::Release(int32 Id, int32 Encounter, AGHBeast* Beast)
{
    using namespace GH::Actions;
    if (!GetOwner()->HasAuthority() || Id <= 0 || Authoritative.PressId != Id) return false;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const int64 Time = Now();
    if (Active.Instance) AdvanceMelee(Time);
    if (Authoritative.PressId != Id) return false;
    const FMeleeRelease Shot{Authoritative, PressRules, Time};
    UE_LOG(LogGHMelee, Verbose, TEXT("Melee server id=%d ms=%lld stage=%d"), Id, Shot.HeldMs, int32(Shot.Tier));
    if (PressBeast.Get() == Beast && Encounter == PressEncounter &&
        PressRules.Life == LifeId && PressRules.Melee.Shape.Matches(Pawn) &&
        (Beast ? Beast->Encounter() == Encounter && Beast->Health() && Beast->CanReach(Pawn) : Encounter == 0))
    {
        if (Shot.YieldsToQueue())
        {
            // 可靠请求可能先于本帧的组件更新。避免新轻点抢占同一个窗口。
            const int32 First = Authoritative.QueuedId;
            AdvanceMeleeInputs(Time);
            if (Authoritative.PressId != Id) return false;
            if (Authoritative.OriginPress == First || Authoritative.QueuedId == First)
            {
                auto Frame = Authoritative;
                DropPress(Frame);
                Publish(Frame);
                return true;
            }
        }
        const auto Plan = PlanMelee(Shot);
        if (Plan == EMeleePlan::Start && TryStartMelee(Beast, Shot)) return true;
        if (Plan == EMeleePlan::Queue)
        {
            auto Frame = Authoritative;
            QueueRelease(Frame, Shot.Move, Time, Shot.Rules.BufferMs);
            QueuedRules = Shot.Rules;
            QueuedHeldMs = int32(Shot.HeldMs);
            QueuedEncounter = Encounter;
            QueuedBeast = Beast;
            Publish(Frame);
            return true;
        }
    }
    CancelPress(Id);
    return false;
}

// 先推进已出手攻击。到期先于执行，排队时间不参与蓄力。
void UGHActions::TickMelee()
{
    const int64 Time = Now();
    if (Active.Instance) AdvanceMelee(Time);
    AdvanceMeleeInputs(Time);
}

void UGHActions::AdvanceMeleeInputs(int64 Time)
{
    using namespace GH::Actions;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Authoritative.bGuardQueued)
    {
        // 先结算跨帧的最后一次接触，再在收招当帧按当前角色状态复核格挡。
        if (Time - Authoritative.StartedMs < Authoritative.DurationMs) return;
        if (Authoritative.WeaponEntry == Pawn.Hands().HeldEntry()) RaiseSwordGuard();
        CancelQueuedGuard();
        return;
    }
    if (!Authoritative.PressId && !Authoritative.QueuedId) return;
    const auto* Session = Journal(Pawn);
    auto Frame = Authoritative;
    const bool Valid = Session && Pawn.Health() > 0 && GH::Planet::CanMelee(Pawn.HeldItem()) &&
        !Pawn.Mount().IsMounted() && Pawn.GetTraversal() == EGHTraversal::None;
    // 预输入与下一次按压可以指向不同的兽，分别核对实体与代次。
    const auto Live = [&](const AGHBeast* Target, const FGHPressRules& Rules) -> int32
    {
        if (!Valid || Rules.Life != LifeId || !Rules.Melee.Shape.Matches(Pawn))
            return INDEX_NONE;
        if (!Target) return 0;
        return Target->Health() ? Target->Encounter() : INDEX_NONE;
    };
    if (Frame.PressId)
    {
        const int32 Encounter = Live(PressBeast.Get(), PressRules);
        if (Encounter != PressEncounter)
        {
            UE_LOG(LogGHMelee, Verbose, TEXT("Melee stop id=%d ms=%lld encounter=%d"), Frame.PressId,
                Time - Frame.PressedMs, Encounter);
            DropPress(Frame);
        }
    }
    if (Frame.QueuedId)
    {
        auto* Beast = QueuedBeast.Get();
        if (Time >= Frame.ExpiresMs || Live(Beast, QueuedRules) != QueuedEncounter ||
            (Frame.PressId && Time - Frame.PressedMs >= Frame.Timing.LightMs)) DropQueue(Frame);
        else
        {
            const auto Before = QueuedPress(Time);
            const FMeleeRelease Shot{Before, QueuedRules, Time};
            if (PlanMelee(Shot) == EMeleePlan::Start)
            {
                // 出招窗口开放后才验距离，已消费的松键不会等目标回到范围再补发。
                DropQueue(Frame);
                if ((!Beast || Beast->CanReach(Pawn)) && TryStartMelee(Beast, Shot))
                {
                    // 等待接招期间，玩家可能又按下了左键。
                    if (Frame.PressId)
                    {
                        auto Started = Authoritative;
                        Started.PressId = Frame.PressId;
                        Started.PressedMs = Frame.PressedMs;
                        Started.Timing = Frame.Timing;
                        Publish(Started);
                    }
                    return;
                }
            }
        }
    }
    if (Frame.PressId != Authoritative.PressId || Frame.QueuedId != Authoritative.QueuedId)
        Publish(Frame);
}

void UGHActions::OnRep_Action()
{
    if (Current() != EGHMotion::Idle) CastChecked<AGHPlanetCharacter>(GetOwner())->Hands().StopUse();
}

void UGHActions::Predict(EGHAction Command, int32 Request, int32 PressId, int32 SkillId)
{
    using A = EGHAction;
    using M = EGHMotion;
    using namespace GH::Actions;
    const auto Frame = Visible();
    // 旧松手/取消仍交给专服拒绝，不能提前抹掉新的本地按压。
    if (Command == A::ReleaseCharge && Frame.PressId != PressId) return;
    if (Command == A::CancelCharge && (!PressId || (Frame.PressId ? Frame.PressId : Frame.QueuedId) != PressId)) return;
    const int64 Time = Now();
    switch (Command)
    {
    case A::Charge:
        Predicted = Frame;
        Predicted.PressId = Request;
        Predicted.PressedMs = Time;
        PressRules = ReadPress(*CastChecked<AGHPlanetCharacter>(GetOwner()));
        if (!PressRules.Life) return;
        Predicted.Timing = PressRules.Timing;
        break;
    case A::ReleaseCharge:
    {
        if (!Frame.PressId) return;
        const FMeleeRelease Shot{Frame, PressRules, Time};
        UE_LOG(LogGHMelee, Verbose, TEXT("Melee client id=%d ms=%lld stage=%d"),
            Frame.PressId, Shot.HeldMs, int32(Shot.Tier));
        if (Shot.YieldsToQueue())
        {
            Predicted = Frame;
            DropPress(Predicted);
            break;
        }
        const auto Plan = PlanMelee(Shot, true);
        if (Plan == EMeleePlan::Start) Predicted = NextMelee(Shot);
        else
        {
            Predicted = Frame;
            DropQueue(Predicted);
            if (Plan == EMeleePlan::Queue)
                QueueRelease(Predicted, Shot.Move, Time, Shot.Rules.BufferMs);
            else DropPress(Predicted);
        }
        break;
    }
    case A::CancelCharge:
        Predicted = Frame;
        DropPress(Predicted);
        DropQueue(Predicted);
        break;
    case A::Dash:
    {
        if (!Allows(M::Dash)) return;
        // 正在蓄力时保留原按压直到疾步获准，避免拒绝回执前松键或失焦丢失编号。
        if (Frame.PressId) return;
        const auto* Skill = GH::Skills::Resolve(GetWorld(),SkillId ? SkillId : GH::Skills::DefaultDash);
        if (!Skill) return;
        Predicted = Next(M::Dash,Skill);
        break;
    }
    default: return;
    }
    PredictionId = Request;
}

void UGHActions::OnHeldChange()
{
    if (!GetOwner()->HasAuthority())
    {
        CancelLocalMelee();
        return;
    }
    // 当场注销接触检测。即使同一帧内又切回原剑，旧攻击也不会恢复。
    CancelQueuedGuard();
    CancelMelee(EGHMissReason::Invalid);
    if (Authoritative.Motion == EGHMotion::Guard && Authoritative.bSword)
        Commit(EGHMotion::Idle);
    else if (Authoritative.PressId || Authoritative.QueuedId)
        CancelPress(Authoritative.PressId ? Authoritative.PressId : Authoritative.QueuedId);
}

void UGHActions::CancelLocalMelee()
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (GetNetMode() != NM_Client || !Pawn.IsLocallyControlled()) return;
    const auto Frame = Visible();
    if (Frame.PressId || Frame.QueuedId)
        if (auto* Session = GH::Actions::Journal(Pawn))
            Session->Send(EGHAction::CancelCharge, Frame.PressId ? Frame.PressId : Frame.QueuedId);
}

bool UGHActions::HasBuffer() const
{
    const auto& Frame = Visible();
    return Buffered != EGHMotion::Idle || Frame.bGuardQueued || (Frame.QueuedId && Now() < Frame.ExpiresMs &&
        (!Frame.PressId || Now() - Frame.PressedMs < Frame.Timing.LightMs));
}

void UGHActions::Resolve(int32 Request, const FGHActionFrame& Frame)
{
    // 回执和角色属性分属不同通道。旧回执不能覆盖更晚的预测或服务器帧。
    if (Frame.Serial > Confirmed.Serial) Confirmed = Frame;
    if (PredictionId == Request)
    {
        UE_LOG(LogGHMelee, Verbose, TEXT("resolve request=%d predicted=%d/%d server=%d/%d origin=%d queued=%d"),
            Request, int32(Predicted.Motion), Predicted.Combo, int32(Frame.Motion), Frame.Combo,
            Frame.OriginPress, Frame.QueuedId);
        PredictionId = 0;
    }
}

void UGHActions::ClearBuffer()
{
    Buffered = EGHMotion::Idle;
    Expires = 0;
    RefreshTickEnabled();
}

void UGHActions::Clear()
{
    ClearBuffer();
    PredictionId = 0;
    if (GetOwner()->HasAuthority() && (Authoritative.Motion != EGHMotion::Idle ||
        Authoritative.PressId || Authoritative.QueuedId)) Commit(EGHMotion::Idle);
}

void UGHActions::Dispatch(EGHMotion Move)
{
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (Move == EGHMotion::Roll) Pawn->RequestRoll(true);
    else if (auto* Session = GH::Actions::Journal(*Pawn))
        Session->Send(EGHAction::Dash);
}

void UGHActions::Input(EGHMotion Move)
{
    using namespace GH::Actions;
    auto* Pawn = CastChecked<AGHPlanetCharacter>(GetOwner());
    if (GetNetMode() != NM_Client || !Pawn->IsLocallyControlled() ||
        (Move != M::Dash && Move != M::Roll)) return;
    const int64 Time = Now();
    const auto Result = Check(*Pawn,Visible(),Time,Move,true);
    if (Result.accepted())
    {
        ClearBuffer();
        Dispatch(Move);
        return;
    }
    if (Result.status != Status::Buffered || Current() == M::Charge) return;
    const int64 Local = FMath::FloorToInt64(GetWorld()->GetTimeSeconds()*1000.);
    auto Spec = Rule(Move);
    Spec.priority = int32(GH::Debug::Read(GetWorld(),Move == M::Roll ? P::EvadePriority : P::DashPriority));
    Slot SlotData[1]{};
    if (Buffered != M::Idle) SlotData[0].pending = {uint32(Buffered), BufferedPriority, Expires};
    const auto* Session = Journal(*Pawn);
    if (!Session) return;
    const int64 WindowMs = int64(GH::Debug::Read(GetWorld(),P::BufferMs));
    if (offer(SlotData,0,{Spec.id, Spec.priority, Local + WindowMs},Local) != Status::Success) return;
    Buffered = Move;
    BufferedPriority = Spec.priority;
    Expires = SlotData[0].pending.expires_ms;
    RefreshTickEnabled();
}

void UGHActions::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta,Type,Tick);
    if (GetOwner()->HasAuthority())
    {
        if (Swing.Serial) AdvanceSwing();
        if (Active.Instance || Authoritative.PressId || Authoritative.QueuedId || Authoritative.bGuardQueued) TickMelee();
        return;
    }
    using namespace GH::Actions;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    auto* Session = Journal(Pawn);
    const int64 Local = FMath::FloorToInt64(GetWorld()->GetTimeSeconds()*1000.);
    Slot SlotData[1]{};
    SlotData[0].pending = {uint32(Buffered), BufferedPriority, Expires};
    if (!Session || !Pawn.IsLocallyControlled() || peek(SlotData,0,Local).status != Status::Success)
    {
        ClearBuffer();
        return;
    }
    if (PredictionId || !Allows(Buffered)) return;
    const auto Intent = Buffered;
    ClearBuffer();
    Dispatch(Intent);
}

void AGHPlanetCharacter::CancelActions()
{
    Actions().Clear();
    Mount().ForceDismount();
    Hands().StopUse();
    auto* Movement = CastChecked<UGHPlanetMovement>(GetCharacterMovement());
    Movement->Step = {};
    Movement->bRoll = false;
    Traversal = {};
}

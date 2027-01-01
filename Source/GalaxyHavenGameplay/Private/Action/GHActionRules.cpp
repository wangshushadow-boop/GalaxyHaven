#include "Action/GHActionRules.h"
#include "Abilities/GHSkillCatalog.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Planet/GHPlanetFrame.h"
#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHPlanetCharacter.h"

GH::Melee::EStage FGHChargeTiming::Stage(int64 Age) const
{
    using GH::Melee::EStage;
    using gametools::action::ChargeStage;
    switch (gametools::action::charge_stage(Age, LightMs, HeavyMs, FullMs))
    {
    case ChargeStage::Light: return EStage::Light;
    case ChargeStage::Heavy: return EStage::Heavy;
    case ChargeStage::Full: return EStage::Full;
    case ChargeStage::Tap: return EStage::Tap;
    }
    checkNoEntry();
    return EStage::Tap;
}

int32 FGHPressRules::Power(int64 Age) const
{
    return gametools::action::charged_power(Age, Timing.FullMs, ChargePower, ChargeStepMs);
}

namespace GH::Actions
{
    using namespace gametools::action;
    using M = EGHMotion;
    // 规则库只保留 0 表示空槽，其余动作编号由游戏分配。
    static_assert(uint32(M::Idle) == 0);
    constexpr Mask Fallen = 1, Riding = 2, Traversing = 4, HasSeat = 8;
    constexpr Mask Stop = Fallen | Riding | Traversing;
    constexpr Mask Evade = 1, Follow = 2, Release = 4;

    static Mask BodyTags(const AGHPlanetCharacter& Pawn)
    {
        Mask Tags = Pawn.Health() <= 0 ? Fallen : 0;
        if (const auto* Vehicle = Pawn.Mount())
        {
            if (Vehicle->HasSeat()) Tags |= HasSeat;
            if (Vehicle->IsMounted()) Tags |= Riding;
        }
        if (Pawn.GetTraversal() != EGHTraversal::None || Pawn.IsPiloting() || Pawn.IsUsingAntiGravity())
            Tags |= Traversing;
        return Tags;
    }

    using namespace GH::Melee;
    using P = EGHParam;

    FGHPressRules ReadPress(const AGHPlanetCharacter& Pawn)
    {
        const UWorld* World = Pawn.GetWorld();
        FGHPressRules Rules;
        if (!Rules.Melee.Read(World, Pack::EEntry(Pawn.Hands().HeldEntry()))) return Rules;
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
        case M::Mount: return {Id,0,1,1,HasSeat,Stop};
        case M::Jump: return {Id,0,1,1,0,Stop};
        case M::Dismount: return {Id,0,1,1,Riding,Fallen | Traversing};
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

    static ComboPlan ComboAt(const FGHActionFrame& Frame, int64 Time, uint8 Step, TOptional<uint8> Weapon)
    {
        const auto Plan = plan_combo({Frame.StartedMs, Rule(Frame.Motion, Frame.DurationMs).duration_ms,
            Frame.ComboOpenMs, Frame.ComboCloseMs, Step, LightSteps(Frame.bSword)}, Time);
        // 换武器重开首段，收招时刻仍按上一刀计算。
        if (Weapon && *Weapon != Frame.WeaponEntry) return {Plan.ready_ms};
        return Plan;
    }

    ComboPlan FollowUp(const FGHActionFrame& Frame, M Move, int64 Time, TOptional<uint8> Weapon)
    {
        // 重击只允许持剑接续，而且必须在上一刀出手后重新按下。
        const bool bSame = Frame.Motion == Move && (Move == M::Strike ||
            (Frame.bSword && Frame.PressId && Frame.PressedMs >= Frame.StartedMs));
        return ComboAt(Frame, Time, bSame ? Frame.Combo : 0, Weapon);
    }

    static uint8 SwordWind(const FGHActionFrame& Frame, int64 Time)
    {
        int64 Start = Frame.PressedMs + Frame.Timing.LightMs;
        if (Frame.Motion == M::Strike || Frame.Motion == M::Heavy)
        {
            // 跨过接招截止只改变出招段数，抬剑进度仍从最初让出动作的位置算起。
            Start = FMath::Max<int64>(Start, FollowUp(Frame, M::Heavy, Frame.PressedMs).ready_ms);
        }
        return uint8(FMath::Clamp<int64>(Time - Start,0,160) * 255 / 160);
    }

    // 蓄力与连段共用原始按下时间。剑重击在上一刀接触结束后才可接下一刀。
    static void AdvanceCharge(FGHActionFrame& Frame, int64 Time, const ComboPlan* Heavy = nullptr)
    {
        const auto Plan = Heavy ? *Heavy : FollowUp(Frame, M::Heavy, Time);
        if (Time >= Plan.ready_ms)
        {
            // 松手准入只查询动作槽。起手进度由实际出手帧写入。
            const uint8 Wind = Heavy ? 0 : SwordWind(Frame, Time);
            ClearStrike(Frame);
            Frame.SwordWind = Wind;
            Frame.Motion = M::Charge;
            Frame.StartedMs = Frame.PressedMs;
            // 与持续格挡相同，等待松手或明确的打断事件，蓄力上限只限制伤害。
            Frame.DurationMs = MAX_int32;
            Frame.Combo = Plan.next_step;
        }
    }

    static float PhaseAt(const FGHActionFrame& Frame, int64 Age, int64 Duration)
    {
        if (Age >= Duration) return 0.f;
        if (Frame.Motion == M::Charge && Frame.PressId)
            return FMath::Min(1.f,float(Age) / Frame.Timing.FullMs);
        return float(Age) / float(Duration);
    }

    Decision Check(const AGHPlanetCharacter& Pawn, FGHActionFrame Frame, int64 Now, M Request, bool bBuffer,
                   const ComboPlan* ReleasePlan)
    {
        if (Request == M::Equip)
        {
            // 换装可放下剑或放弃按压，仍要遵守上一招的收招时间。
            if (SwordGuard(Frame)) Frame = {};
            else if (Frame.PressId) DropPress(Frame);
        }
        if (ReleasePlan ? Request == M::Heavy : IsCharging(Frame, Now))
            AdvanceCharge(Frame, Now, ReleasePlan);
        auto Spec = Rule(Request);
        const Mask Tags = BodyTags(Pawn);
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
                if (Frame.Motion == M::Strike || Frame.Motion == M::Guard ||
                    Frame.Motion == M::MultiHit || Frame.Motion == M::Heavy)
                    Windows[0] = {Frame.EvadeFromMs, Old.duration_ms, Evade};
                else if (Frame.Motion == M::Charge) Windows[0] = {0, Old.duration_ms, Evade | Release};
                if (Request == M::Strike && Frame.Motion == M::Strike)
                {
                    const auto Plan = ReleasePlan ? *ReleasePlan : FollowUp(Frame, Request, Now);
                    Windows[1] = {Plan.ready_ms - Frame.StartedMs, Old.duration_ms, Follow};
                    ++Spec.priority;
                }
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
}

bool GH::Melee::CanEngage(const AGHPlanetCharacter& Pawn)
{
    return Pawn.IsCombatant() && Planet::CanMelee(Pawn.HeldItem()) && !Pawn.IsDrawingBow() &&
        !(Actions::BodyTags(Pawn) & Actions::Stop) && !Planet::Protected(*Pawn.GetWorld(), Pawn.GetActorLocation());
}

bool UGHActions::CapturePress(FGHActionFrame& Frame, const AGHPlanetCharacter& Pawn, int32 Id, int64 Time)
{
    Frame.PressId = Id;
    Frame.PressedMs = Time;
    PressRules = GH::Actions::ReadPress(Pawn);
    if (!PressRules.Melee.Shape.Matches(Pawn)) return false;
    Frame.Timing = PressRules.Timing;
    return true;
}

// 连段窗口尚未开放时先等当前动作，窗口开放后才消耗缓存时长。
FGHActionFrame UGHActions::FMeleeRelease::Queue() const
{
    using namespace GH::Actions;
    const auto Timing = Before.Motion == M::Strike || Before.Motion == M::Heavy ?
        Plan : gametools::action::ComboPlan{};
    auto Frame = Before;
    Frame.QueuedId = Before.PressId;
    Frame.ExpiresMs = Timing.expires_at(Time, Rules.BufferMs);
    DropPress(Frame);
    return Frame;
}

EGHMotion UGHActions::Current(float* Phase) const
{
    const int64 Time = Now();
    const auto State = Describe(Visible(), Time);
    if (Phase) *Phase = State.Phase;
    return State.Frame.Motion;
}

FGHActionView UGHActions::Describe(const FGHActionFrame& Frame, int64 Time)
{
    FGHActionView Result;
    Result.Frame = Frame;
    Result.bCharging = GH::Actions::IsCharging(Frame, Time);
    if (Result.bCharging) GH::Actions::AdvanceCharge(Result.Frame, Time);
    Result.bHasBuffer = Frame.bGuardQueued || (Frame.QueuedId && Time < Frame.ExpiresMs && !Result.bCharging);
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
    Result.bHasBuffer |= Buffered.Move != EGHMotion::Idle;
    // 轻击收招后仍可接段。按原始出手帧判定，不能用已切回空闲的表现帧。
    if (Frame.Combo && (Frame.Motion == EGHMotion::Strike || Frame.Motion == EGHMotion::Heavy) &&
        Result.Frame.Motion != EGHMotion::Charge)
    {
        const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
        const auto Plan = GH::Actions::ComboAt(Frame, Time, Frame.Combo, Pawn.Hands().HeldEntry());
        Result.bComboWindow = Plan.has_window && (Result.Frame.Motion != EGHMotion::Idle || Result.HeldMs < 0);
        if (Frame.Motion == EGHMotion::Strike && !Result.bCharging) Result.NextLightStep = Plan.next_step;
    }
    Result.Life = LifeId;
    Result.bPredicted = IsPredicting();
    return Result;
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
    if (Move == EGHMotion::Interact && Pawn.IsDrawingBow()) return false;
    return GH::Actions::Check(Pawn,Frame,Now(),Move,false).accepted();
}

UGHActions::EMeleePlan UGHActions::PlanMelee(const FMeleeRelease& Shot, bool bPredict) const
{
    const auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const auto Decision = GH::Actions::Check(Pawn, Shot.Before, Shot.Time, Shot.Move, true, &Shot.Plan);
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
    const auto& Frame = Visible();
    const auto& Rules = Frame.PressId || Frame.Motion == EGHMotion::Charge
        ? PressRules : GH::Actions::ReadPress(*CastChecked<AGHPlanetCharacter>(GetOwner()));
    const int64 Time = Now();
    if (bHeavy) return Rules.Power(Time - (Frame.PressId ? Frame.PressedMs : Frame.StartedMs));
    return Rules.TapPower(GH::Actions::FollowUp(Frame, EGHMotion::Strike, Time, Rules.Melee.Shape.WeaponEntry).next_step);
}

FGHActionFrame UGHActions::Next(EGHMotion Move, const FGHSkillDefinition* Skill) const
{
    auto Frame = GH::Actions::StartFrame(Move, Visible().Serial, Now());
    if (Move == EGHMotion::Dash && Skill)
    {
        Frame.SkillId = Skill->Id;
        Frame.DurationMs = Skill->DurationMs;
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
    if (Shot.Move == EGHMotion::Strike || Rules.Melee.Shape.bSword)
        Frame.Combo = Shot.Plan.next_step;
    if (Shot.Move == EGHMotion::Strike)
    {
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
            // 等待出队的时间不增加松手时的抬剑进度。
            Frame.SwordWind = GH::Actions::SwordWind(Before, Before.PressedMs + Shot.HeldMs);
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
    Frame.StrikeUp = GH::Planet::FrameFor(Pawn.GetWorld()).UpAt(Pawn.GetActorLocation());
    Frame.StrikeDirection = GH::Melee::Facing(Pawn, Frame.StrikeUp);
    return Frame;
}

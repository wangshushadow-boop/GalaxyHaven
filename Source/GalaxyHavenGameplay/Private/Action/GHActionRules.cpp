#include "Action/GHActionRules.h"
#include "Abilities/GHSkillCatalog.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Actions
{
    using namespace gametools::action;
    using M = EGHMotion;
    constexpr Mask Fallen = 1, Riding = 2, Traversing = 4;
    constexpr Mask Evade = 1, Follow = 2, Release = 4;
    using namespace GH::Melee;
    using P = EGHParam;

    FGHPressRules ReadPress(const AGHPlanetCharacter& Pawn)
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
        case M::Mount: case M::Jump: return {Id,0,1,1,0,Stop};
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

    static bool CanFollowLight(const FGHActionFrame& Frame)
    {
        return Frame.Motion == M::Strike && Frame.Combo < LightSteps(Frame.bSword);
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
    static void AdvanceFrame(FGHActionFrame& Frame, int64 Time)
    {
        if (!Frame.PressId) return;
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
    }

    static float PhaseAt(const FGHActionFrame& Frame, int64 Age, int64 Duration)
    {
        if (Age >= Duration) return 0.f;
        if (Frame.Motion == M::Charge && Frame.PressId)
            return FMath::Min(1.f,float(Age) / Frame.Timing.FullMs);
        return float(Age) / float(Duration);
    }

    Decision Check(const AGHPlanetCharacter& Pawn, FGHActionFrame Frame, int64 Now, M Request, bool bBuffer)
    {
        if (Request == M::Equip)
        {
            // 换装可放下剑或放弃按压，仍要遵守上一招的收招时间。
            if (SwordGuard(Frame)) Frame = {};
            else if (Frame.PressId) DropPress(Frame);
        }
        AdvanceFrame(Frame, Now);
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
                if (Frame.Motion == M::Strike || Frame.Motion == M::Guard ||
                    Frame.Motion == M::MultiHit || Frame.Motion == M::Heavy)
                    Windows[0] = {Frame.EvadeFromMs, Old.duration_ms, Evade};
                else if (Frame.Motion == M::Charge) Windows[0] = {0, Old.duration_ms, Evade | Release};
                if (Request == M::Strike && CanFollowLight(Frame))
                {
                    Windows[1] = {Frame.ComboOpenMs, Old.duration_ms, Follow};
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

    static uint8 NextCombo(const FGHActionFrame& Frame, int64 Time, uint8 WeaponEntry)
    {
        const int64 Age = Time - Frame.StartedMs;
        if (CanFollowLight(Frame) && Frame.WeaponEntry == WeaponEntry &&
            Age >= Frame.ComboOpenMs && Age < Frame.ComboCloseMs)
            return Frame.Combo + 1;
        return 1;
    }
}

bool UGHActions::CapturePress(FGHActionFrame& Frame, const AGHPlanetCharacter& Pawn, int32 Id, int64 Time)
{
    Frame.PressId = Id;
    Frame.PressedMs = Time;
    PressRules = GH::Actions::ReadPress(Pawn);
    if (!PressRules.Life) return false;
    Frame.Timing = PressRules.Timing;
    return true;
}

// 连段窗口尚未开放时先等当前动作，窗口开放后才消耗缓存时长。
FGHActionFrame UGHActions::FMeleeRelease::Queue() const
{
    using namespace GH::Actions;
    int64 Ready = Time;
    if (Before.Motion == M::Strike || Before.Motion == M::Heavy)
    {
        const bool bChain = Move == M::Strike ? CanFollowLight(Before) : LinkHeavy(Before, Time);
        Ready = FMath::Max(Time, Before.StartedMs + (bChain ? Before.ComboOpenMs : Before.DurationMs));
    }
    auto Frame = Before;
    Frame.QueuedId = Before.PressId;
    Frame.ExpiresMs = Ready + Rules.BufferMs;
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
    GH::Actions::AdvanceFrame(Result.Frame, Time);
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
    auto Frame = Visible();
    const auto& Rules = Frame.PressId || Frame.Motion == EGHMotion::Charge
        ? PressRules : GH::Actions::ReadPress(*CastChecked<AGHPlanetCharacter>(GetOwner()));
    if (!bHeavy) return Rules.TapPower(GH::Actions::NextCombo(Frame, Now(), Rules.Melee.Shape.WeaponEntry));
    const int64 Time = Now();
    GH::Actions::AdvanceFrame(Frame, Time);
    return Rules.Power(Time - Frame.StartedMs);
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

#include "Combat/GHMeleeContact.h"
#include "Abilities/GHAbilities.h"
#include "Combat/GHHitProfile.h"
#include "Action/GHActionRules.h"
#include "Combat/GHTrainingBeast.h"
#include "Combat/GHWeaponProfiles.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Inventory/GHItemCatalog.h"
#include "Planet/GHPlanetFrame.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetMovement.h"
#include "Planet/GHWildBeast.h"
#include <gametools/combat/hit_window.hpp>

bool FGHMeleeShape::Matches(const AGHPlanetCharacter& Pawn) const
{
    return WeaponEntry == Pawn.Hands().HeldEntry() &&
        Pawn.HeldItem() == (bSword ? EGHHeldItem::Sword : EGHHeldItem::Empty);
}

bool FGHMeleeRules::Read(const UWorld* World, GH::Pack::EEntry Entry)
{
    using P = EGHParam;
    const GH::Melee::FWeaponProfile* Profile = nullptr;
    if (Entry != GH::Pack::EEntry::Empty)
    {
        const auto* Item = GH::Pack::FindItem(Entry);
        if (!Item || Item->Hand != EGHHeldItem::Sword) return false;
        Profile = GH::Melee::FindWeaponProfile(Item->Attack);
        if (!Profile) return false;
    }
    const auto* Store = World ? World->GetSubsystem<UGHDebugTuning>() : nullptr;
    const auto V = [&](P Id) { return Store ? Store->Get(Id) : GH::Debug::Read(nullptr, Id); };
    DrainBp = Profile ? Profile->DrainBp : 0;
    Shape.Revision = Store ? Store->Revision(P::TapContactBeginMs) : 0;
    Shape.WeaponEntry = uint8(Entry);
    Shape.bSword = Profile != nullptr;
    Shape.ReachCm = Profile ? Profile->ReachCm.Get(V(P::SwordReachCm)) : V(P::FistReachCm);
    Shape.HalfAngleDeg = Profile ? Profile->HalfAngleDeg.Get(V(P::SwordHalfAngleDeg)) : V(P::FistHalfAngleDeg);
    Shape.OriginHeightCm = V(P::OriginHeightCm);
    Shape.HeightToleranceCm = V(P::HeightToleranceCm);
    Shape.TrainingRadiusCm = V(P::TrainingRadiusCm);
    Shape.WildRadiusCm = V(P::WildRadiusCm);

    const int32 Offset = Profile ? int32(Profile->OffsetMs.Get(V(P::SwordOffsetMs))) : 0;
    const auto Range = [&](P Begin, P End) { return FIntPoint(int32(V(Begin)) + Offset, int32(V(End)) + Offset); };
    Tap = Range(P::TapContactBeginMs, P::TapContactEndMs);
    Third = Range(P::ThirdContactBeginMs, P::ThirdContactEndMs);
    Light = Range(P::LightContactBeginMs, P::LightContactEndMs);
    Heavy = Range(P::HeavyContactBeginMs, P::HeavyContactEndMs);
    Full = Range(P::FullContactBeginMs, P::FullContactEndMs);

    const int32 GuardMs = int32(V(P::ControlGuardMs));
    const int32 StepCm = int32(V(P::PushStepCm));
    Weak = {int32(V(P::WeakStaggerMs)), int32(V(P::WeakPushCm)), GuardMs, StepCm, false};
    Mid = {int32(V(P::MidStaggerMs)), int32(V(P::MidPushCm)), GuardMs, StepCm, false};
    Strong = {int32(V(P::StrongStaggerMs)), int32(V(P::StrongPushCm)), GuardMs, StepCm, true};
    return true;
}

FIntPoint FGHMeleeRules::Window(uint8 Tier, uint8 Combo) const
{
    using GH::Melee::EStage;
    switch (EStage(Tier))
    {
    case EStage::Tap: return Combo == GH::Melee::LightSteps(Shape.bSword) ? Third : Tap;
    case EStage::Light: return Light;
    case EStage::Heavy: return Heavy;
    case EStage::Full: return Full;
    default: return FIntPoint::ZeroValue;
    }
}

FGHMeleeControl FGHMeleeRules::Control(uint8 Tier, uint8 Combo) const
{
    using GH::Melee::EStage;
    if (Tier >= uint8(EStage::Heavy)) return Strong;
    if (Tier == uint8(EStage::Light)) return Mid;
    if (Combo != GH::Melee::LightSteps(Shape.bSword)) return Weak;
    auto Result = Mid;
    Result.bInterrupt = true;
    return Result;
}

namespace GH::Melee
{
    FSwordCut SwordCut(bool Heavy, uint8 Combo)
    {
        // 对应两套原片的四段动作。横扫多留侧向空间，前劈多留纵向距离。
        static constexpr FSwordCut LightCuts[] = {
            {65,0.,0.}, {80,0.,10.}, {70,10.,5.}, {95,10.,15.}
        };
        static constexpr FSwordCut HeavyCuts[] = {
            {75,10.,5.}, {90,5.,15.}, {80,10.,10.}, {105,20.,0.}
        };
        static_assert(UE_ARRAY_COUNT(LightCuts)==SwordSteps && UE_ARRAY_COUNT(HeavyCuts)==SwordSteps);
        const int32 Index = FMath::Clamp(int32(Combo),1,int32(SwordSteps))-1;
        return Heavy ? HeavyCuts[Index] : LightCuts[Index];
    }

    FVector Facing(const AGHPlanetCharacter& Pawn, const FVector& Up)
    {
        if (!Up.IsNormalized()) return FVector::ZeroVector;
        // 近战自由出手跟随身体。索敌时移动组件同步的控制朝向才指向锁定目标。
        const auto* Movement = CastChecked<UGHPlanetMovement>(Pawn.GetCharacterMovement());
        if (Movement->bAiming)
        {
            const FVector Aim = FVector::VectorPlaneProject(Pawn.GetControlRotation().Vector(), Up).GetSafeNormal();
            if (Aim.IsNormalized()) return Aim;
        }
        return FVector::VectorPlaneProject(Pawn.GetActorForwardVector(), Up).GetSafeNormal();
    }

    AGHBeast* SelectTarget(const AGHPlanetCharacter& Pawn, AGHTrainingBeast* Training)
    {
        const FVector Center = Pawn.GetActorLocation();
        const FVector Up = Planet::FrameFor(Pawn.GetWorld()).UpAt(Center);
        const FVector Aim = Facing(Pawn, Up);
        FGHMeleeRules Rules;
        if (!Rules.Read(Pawn.GetWorld(), Pack::EEntry(Pawn.Hands().HeldEntry()))) return nullptr;
        const double Cos = FMath::Cos(FMath::DegreesToRadians(Rules.Shape.HalfAngleDeg));
        AGHWildBeast* Front = nullptr;
        AGHWildBeast* Rear = nullptr;
        for (auto* Beast : TActorRange<AGHWildBeast>(Pawn.GetWorld()))
        {
            if (!Beast->CanReach(Pawn)) continue;
            const FVector Delta = Beast->GetActorLocation() - Center;
            const FVector To = FVector::VectorPlaneProject(Delta, Up);
            auto*& Best = (To.IsNearlyZero() || (To.GetSafeNormal() | Aim) >= Cos) ? Front : Rear;
            if (Best)
            {
                const double Previous = FVector::DistSquared(Best->GetActorLocation(), Center);
                if (Delta.SizeSquared() > Previous || (Delta.SizeSquared() == Previous &&
                    Beast->GetNumber() >= Best->GetNumber())) continue;
            }
            Best = Beast;
        }
        if (Front) return Front;
        if (IsValid(Training) && Training->Health() > 0 && Training->CanReach(Pawn)) return Training;
        return Rear;
    }

    // 授权距离用于选中目标，命中另算攻击原点到代理球表面的距离。这里不查询世界。
    FGHMeleeContact Probe(const FGHMeleeShape& Shape, const FVector& Center, const FVector& Up,
        const FVector& Forward, const FVector& Target, double Radius)
    {
        FGHMeleeContact Result;
        if (Center.ContainsNaN() || Target.ContainsNaN() || !Up.IsNormalized() || !Forward.IsNormalized() ||
            !FMath::IsFinite(Radius) || Radius <= 0.) return Result;
        const FVector Offset = Target - (Center + Up * Shape.OriginHeightCm);
        const double H = Offset | Up;
        const FVector Tangent = Offset - H * Up;
        const double Distance = Tangent.Size();
        const double Cos = Distance > UE_SMALL_NUMBER ? (Tangent | Forward) / Distance : 1.;
        Result.HeightCm = float(H);
        Result.DistanceCm = float(Distance);
        Result.AngleDeg = float(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Cos, -1., 1.))));
        Result.Normal = (-Offset).GetSafeNormal(UE_SMALL_NUMBER, -Forward);
        // 贴身重叠时将接触点截到出手原点，避免把射线延伸到玩家背后。
        Result.Point = Target + Result.Normal * (Shape.bSword ? FMath::Min(Radius,Offset.Size()) : Radius);
        // 斜坡上可能同时超距和超高。先提示玩家靠近，进入水平范围后再诊断高差。
        if (Distance > Shape.ReachCm + Radius) Result.Reason = EGHMissReason::Range;
        else if (FMath::Abs(H) > Shape.HeightToleranceCm) Result.Reason = EGHMissReason::Height;
        else
        {
            double Angle = Shape.HalfAngleDeg;
            if (Shape.bSword)
            {
                // 按兽体近缘到人物的距离逐渐放宽，贴身允许扫到两侧，不打正后方。
                const double Gap = Distance-Radius;
                const double Close = 1.-FMath::SmoothStep(50.,110.,Gap);
                Angle = FMath::Lerp(Angle,100.,Close);
            }
            Result.Reason = Cos + UE_DOUBLE_SMALL_NUMBER < FMath::Cos(FMath::DegreesToRadians(Angle)) ?
                EGHMissReason::Angle : EGHMissReason::None;
        }
        return Result;
    }

    static FGHMeleeContact Query(const AGHPlanetCharacter& Pawn, const AGHBeast& Beast,
        const FGHActionFrame& Frame, const FGHMeleeShape& Shape)
    {
        const FVector Center = Pawn.GetActorLocation();
        const FVector Up = Planet::FrameFor(Pawn.GetWorld()).UpAt(Center);
        if (!Up.IsNormalized()) return {};
        const FVector Forward = Frame.StrikeForward(Up);
        const double Radius = Beast.IsA<AGHWildBeast>() ? Shape.WildRadiusCm : Shape.TrainingRadiusCm;
        auto Result = Probe(Shape, Center, Up, Forward, Beast.GetActorLocation(), Radius);
        if (Result.Reason != EGHMissReason::None) return Result;
        FCollisionQueryParams Params(SCENE_QUERY_STAT(MeleeContact), true, &Pawn);
        Params.AddIgnoredActor(&Beast);
        // 剑击再从出手原点查到兽心，防止扩大贴身扇区后打穿薄墙。
        const FVector End = Shape.bSword ? Beast.GetActorLocation() : Result.Point;
        if (!Beast.CanReach(Pawn) || Pawn.GetWorld()->LineTraceTestByChannel(
            Center + Up * Shape.OriginHeightCm, End, ECC_Visibility, Params))
            Result.Reason = EGHMissReason::Blocked;
        return Result;
    }
}

bool UGHActions::TryStartMelee(AGHBeast* Beast, const FMeleeRelease& Shot)
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    // 松手和出队入口已在同一时刻核对生命、武器、目标、距离和动作资格。
    if (!Pawn.HasAuthority() || !Pawn.IsPlayerControlled() || bCommittingMelee || Active.Instance) return false;
    const auto& Rules = Shot.Rules;
    const bool bHeavy = Shot.Move == EGHMotion::Heavy;
    const auto Frame = NextMelee(Shot);
    if (!Frame.OriginPress || Frame.BeginMs <= 0 || Frame.BeginMs >= Frame.EndMs || Frame.EndMs > Frame.DurationMs ||
        !Frame.StrikeDirection.IsNormalized() || !Frame.StrikeUp.IsNormalized()) return false;

    // 剑击即使起手时前方无人，也要给后续进入剑路的敌人保留整个接触窗。
    if (Beast || Frame.bSword)
    {
        Active.Instance = Frame.Instance;
        Active.Life = LifeId;
        Active.Encounter = Beast ? Beast->Encounter() : 0;
        Active.Target = Beast;
        Active.Power = bHeavy ? Rules.Power(Shot.HeldMs) : Rules.TapPower(Frame.Combo);
        Active.Shape = Rules.Melee.Shape;
        if (Frame.bSword)
        {
            Active.Training = FGHTrainingEncounter(Pawn);
            // 真正起招时消费一次。空挥也消费，同一刀的所有目标共用威力。
            Active.Power = GH::Combat::ConsumeRiposte(Pawn, Active.Power);
            Active.DrainBp = Rules.Melee.DrainBp;
            const auto Cut = GH::Melee::SwordCut(bHeavy,Frame.Combo);
            Active.Shape.ReachCm += Cut.ExtraReachCm;
            Active.Shape.HalfAngleDeg = FMath::Min(85.,Active.Shape.HalfAngleDeg+Cut.ExtraAngleDeg);
        }
        Active.Control = Rules.Melee.Control(Frame.Tier, Frame.Combo);
    }
    Publish(Frame);
    Pawn.Hands().StopUse();
    return true;
}

void UGHActions::CancelMelee(EGHMissReason Reason)
{
    if (!Active.Instance) return;
    if (Active.Shape.bSword && (!Active.Target.IsValid() || !Active.HitBeasts.IsEmpty()))
    {
        Active = {};
        RefreshTickEnabled();
        return;
    }
    FGHImpactEvent Event;
    Event.Life = Active.Life;
    Event.Instance = Active.Instance;
    Event.Encounter = Active.Encounter;
    Event.Beast = Active.Target.Get();
    Event.OriginPress = Authoritative.OriginPress;
    Event.Tier = Authoritative.Tier;
    Event.Combo = Authoritative.Combo;
    Event.bSword = Active.Shape.bSword;
    Event.RuleRevision = Active.Shape.Revision;
    Event.Outcome = EGHImpactOutcome::Cancelled;
    Event.Reason = Reason;
    Active = {};
    RefreshTickEnabled();
    PublishImpact(Event);
}

void UGHActions::AdvanceMelee(int64 Time, bool bInterrupt)
{
    using namespace gametools::combat;
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    if (!Pawn.HasAuthority() || !Active.Instance || bCommittingMelee) return;
    GH::Hit::FSample Sample(TEXT("AdvanceMelee"));
    const int32 Instance = Active.Instance;
    auto* Beast = Active.Target.Get();
    const auto& Frame = Authoritative;
    const auto CheckAttack = [&]
    {
        if (!IsValid(this) || !IsValid(&Pawn) || Active.Instance != Instance) return false;
        const bool bTargetValid = Active.Shape.bSword || (Beast && Active.Target.Get() == Beast &&
            Beast->GetWorld() == GetWorld() && Beast->Health() && Beast->Encounter() == Active.Encounter);
        if (bTargetValid && Frame.Instance == Instance && LifeId == Active.Life && Pawn.IsPlayerControlled() &&
            Pawn.Health() > 0 && !Pawn.Mount().IsMounted() && Pawn.GetTraversal() == EGHTraversal::None &&
            Active.Shape.Matches(Pawn)) return true;
        CancelMelee(EGHMissReason::Invalid);
        return false;
    };
    if (!CheckAttack()) return;

    const int64 End = FMath::Clamp<int64>(Time - Frame.StartedMs, Active.ProgressMs, Frame.DurationMs);
    const HitWindow Window[]{{Frame.BeginMs, Frame.EndMs}};
    HitSlice Slice[1];
    const auto Result = collect_hit_slices(Window, Frame.DurationMs, Active.ProgressMs, End, Slice);
    if (Result.status != WindowStatus::Success)
    {
        CancelMelee(EGHMissReason::Invalid);
        return;
    }
    Active.ProgressMs = End;
    if (!Result.count)
    {
        if (bInterrupt) CancelMelee(EGHMissReason::Interrupted);
        return;
    }

    // 一次横扫共用补算后的遮挡。构件脱落可能同步中断动作，先复核再查询接触。
    TGuardValue<bool> Committing(bCommittingMelee, true);
    if (GH::Combat::PrepareSight(*GetWorld()) && !CheckAttack()) return;
    const auto ResolveContact = [&](AGHBeast& Target, const FGHMeleeContact& Contact)
    {
        if (Contact.Reason == EGHMissReason::None && !Target.SettlePoison())
        {
            if (Active.Instance == Instance && !Active.Shape.bSword) CancelMelee(EGHMissReason::Invalid);
            return;
        }
        auto Event = FGHImpactEvent::Contact(Pawn,Target,EGHImpactSource::Melee,Contact.Point,Contact.Normal);
        Event.RuleRevision = Active.Shape.Revision;
        Event.DistanceCm = Contact.DistanceCm;
        Event.HeightCm = Contact.HeightCm;
        Event.AngleDeg = Contact.AngleDeg;
        Event.Reason = Contact.Reason;
        const int32 Power = Active.Power;
        const int32 DrainBp = Active.DrainBp;
        const auto Control = Active.Control;
        // 击败广播可重入 Clear。先登记本刀已命中的实体，提交过程中只使用本地快照。
        if (Active.Shape.bSword && Contact.Reason == EGHMissReason::None)
            Active.HitBeasts.Add(&Target);
        else
        {
            Active = {};
            RefreshTickEnabled();
        }
        if (Contact.Reason != EGHMissReason::None) Event.Outcome = EGHImpactOutcome::Miss;
        else if (!Target.Strike(Pawn, Power, Event, DrainBp))
        {
            // 拒绝未写入任何状态，也不占用该目标本刀的命中机会。
            if (Event.bSword) Active.HitBeasts.Pop(EAllowShrinking::No);
            Event.Outcome = EGHImpactOutcome::Cancelled;
            Event.Reason = EGHMissReason::Invalid;
        }
        else if (Event.Applied > 0 && !Event.bDowned)
        {
            if (auto* Wild = Cast<AGHWildBeast>(&Target)) Wild->TryApplyMeleeReaction(Pawn, Control);
        }
        if (IsValid(&Pawn)) PublishImpact(Event);
    };

    if (!Active.Shape.bSword)
    {
        const auto Contact = GH::Melee::Query(Pawn,*Beast,Frame,Active.Shape);
        if (Contact.Reason == EGHMissReason::None || End >= Frame.EndMs) ResolveContact(*Beast,Contact);
        else if (bInterrupt) CancelMelee(EGHMissReason::Interrupted);
        return;
    }

    // 兽没有服务端碰撞体。只在有效窗内遍历野怪，先按距离粗筛，再逐个验证剑路和遮挡。
    const auto Sweep = [&](AGHBeast& Target, double Radius)
    {
        if (!Target.Health() || Active.HitBeasts.Contains(&Target)) return;
        const auto& Shape = Active.Shape;
        const double MaxHeight = FMath::Abs(Shape.OriginHeightCm)+Shape.HeightToleranceCm;
        if (FVector::DistSquared(Pawn.GetActorLocation(),Target.GetActorLocation()) >
            FMath::Square(Shape.ReachCm+Radius)+FMath::Square(MaxHeight)) return;
        const auto Contact = GH::Melee::Query(Pawn,Target,Frame,Shape);
        if (Contact.Reason == EGHMissReason::None) ResolveContact(Target,Contact);
    };
    for (auto* Wild : TActorRange<AGHWildBeast>(GetWorld()))
    {
        Sweep(*Wild,Active.Shape.WildRadiusCm);
        if (Active.Instance != Instance) return;
    }
    // 换种和复活都会复用实体。命中和落空提示都只认起招时的那一代训练兽。
    auto* Training = Active.Training.Resolve(Pawn);
    if (Training) Sweep(*Training,Active.Shape.TrainingRadiusCm);
    if (Active.Instance != Instance) return;

    if (End >= Frame.EndMs)
    {
        // 整刀都未命中时最多反馈一次，避免同时显示命中与距离不足。
        if (Active.HitBeasts.IsEmpty())
        {
            if (auto* Miss = GH::Melee::SelectTarget(Pawn,Training))
            {
                const auto Contact = GH::Melee::Query(Pawn,*Miss,Frame,Active.Shape);
                if (Contact.Reason != EGHMissReason::None)
                {
                    ResolveContact(*Miss,Contact);
                    return;
                }
            }
        }
        Active = {};
        RefreshTickEnabled();
    }
    else if (bInterrupt) CancelMelee(EGHMissReason::Interrupted);
}

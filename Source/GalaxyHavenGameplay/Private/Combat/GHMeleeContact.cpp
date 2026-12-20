#include "Combat/GHMeleeContact.h"
#include "Combat/GHHitProfile.h"
#include "Action/GHActions.h"
#include "Combat/GHTrainingBeast.h"
#include "Combat/GHWeaponProfiles.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Inventory/GHItemCatalog.h"
#include "Planet/GHHomeScene.h"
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
        const FVector Up = (Center - Planet::HomeCenter).GetSafeNormal();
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
        Result.Point = Target + Result.Normal * Radius;
        // 斜坡上可能同时超距和超高。先提示玩家靠近，进入水平范围后再诊断高差。
        if (Distance > Shape.ReachCm + Radius) Result.Reason = EGHMissReason::Range;
        else if (FMath::Abs(H) > Shape.HeightToleranceCm) Result.Reason = EGHMissReason::Height;
        else if (Cos + UE_DOUBLE_SMALL_NUMBER < FMath::Cos(FMath::DegreesToRadians(Shape.HalfAngleDeg)))
            Result.Reason = EGHMissReason::Angle;
        else Result.Reason = EGHMissReason::None;
        return Result;
    }

    static FGHMeleeContact Query(const AGHPlanetCharacter& Pawn, const AGHBeast& Beast,
        const FGHActionFrame& Frame, const FGHMeleeShape& Shape)
    {
        const FVector Center = Pawn.GetActorLocation();
        const FVector Up = (Center - Planet::HomeCenter).GetSafeNormal();
        if (!Up.IsNormalized()) return {};
        const FVector Forward = Frame.StrikeForward(Up);
        const double Radius = Beast.IsA<AGHWildBeast>() ? Shape.WildRadiusCm : Shape.TrainingRadiusCm;
        auto Result = Probe(Shape, Center, Up, Forward, Beast.GetActorLocation(), Radius);
        if (Result.Reason != EGHMissReason::None) return Result;
        FCollisionQueryParams Params(SCENE_QUERY_STAT(MeleeContact), true, &Pawn);
        Params.AddIgnoredActor(&Beast);
        // CanReach 检查眼睛到兽中心的可见性，再检查出手原点到实际接触点。
        if (!Beast.CanReach(Pawn) || Pawn.GetWorld()->LineTraceTestByChannel(
            Center + Up * Shape.OriginHeightCm, Result.Point, ECC_Visibility, Params))
            Result.Reason = EGHMissReason::Blocked;
        return Result;
    }
}

bool UGHActions::TryStartMelee(AGHBeast* Beast, EGHMotion Move)
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const auto& Rules = bExecutingQueued ? QueuedRules : PressRules;
    const bool bHeavy = Move == EGHMotion::Heavy;
    if (!Pawn.HasAuthority() || !Pawn.IsPlayerControlled() || bCommittingMelee || Active.Instance ||
        Rules.Life != LifeId || !Rules.Melee.Shape.Matches(Pawn) ||
        !Allows(Move) || (Beast && (!Beast->Health() || !Beast->CanReach(Pawn)))) return false;
    const auto Frame = Next(Move);
    if (!Frame.OriginPress || Frame.BeginMs <= 0 || Frame.BeginMs >= Frame.EndMs || Frame.EndMs > Frame.DurationMs ||
        !Frame.StrikeDirection.IsNormalized() || !Frame.StrikeUp.IsNormalized()) return false;

    // 空挥同样发布出招、朝向和连段窗口，只给有目标的攻击安排接触检测。
    if (Beast)
    {
        Active.Instance = Frame.Instance;
        Active.Life = LifeId;
        Active.Encounter = Beast->Encounter();
        Active.Target = Beast;
        const int64 Held = bExecutingQueued ? QueuedHeldMs : Frame.StartedMs - Authoritative.PressedMs;
        Active.Power = bHeavy ? Rules.Power(Held) : Rules.TapPower(Frame.Combo);
        Active.Shape = Rules.Melee.Shape;
        Active.Control = Rules.Melee.Control(Frame.Tier, Frame.Combo);
    }
    Publish(Frame);
    Pawn.Hands().StopUse();
    return true;
}

void UGHActions::CancelMelee(EGHMissReason Reason)
{
    if (!Active.Instance) return;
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
    auto* Beast = Active.Target.Get();
    const auto& Frame = Authoritative;
    if (Active.Instance != Frame.Instance || LifeId != Active.Life || !Pawn.IsPlayerControlled() ||
        Pawn.Health() <= 0 || Pawn.Mount().IsMounted() || Pawn.GetTraversal() != EGHTraversal::None ||
        !Active.Shape.Matches(Pawn) ||
        !Beast || Beast->GetWorld() != GetWorld() || !Beast->Health() || Beast->Encounter() != Active.Encounter)
    {
        CancelMelee(EGHMissReason::Invalid);
        return;
    }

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
    if (Result.count)
    {
        const auto Contact = GH::Melee::Query(Pawn, *Beast, Frame, Active.Shape);
        if (Contact.Reason == EGHMissReason::None || End >= Frame.EndMs)
        {
            // 封存后再写生命，避免击败广播重入时重新处理本次切片或清空下一招。
            const auto Strike = Active;
            Active = {};
            RefreshTickEnabled();
            TGuardValue<bool> Committing(bCommittingMelee, true);
            auto Event = FGHImpactEvent::Contact(Pawn, *Beast, EGHImpactSource::Melee, Contact.Point, Contact.Normal);
            Event.RuleRevision = Strike.Shape.Revision;
            Event.DistanceCm = Contact.DistanceCm;
            Event.HeightCm = Contact.HeightCm;
            Event.AngleDeg = Contact.AngleDeg;
            Event.Reason = Contact.Reason;
            if (Contact.Reason != EGHMissReason::None) Event.Outcome = EGHImpactOutcome::Miss;
            else if (!Pawn.CommitMelee(*Beast, Strike.Power, Event, Strike.Control))
            {
                Event.Outcome = EGHImpactOutcome::Cancelled;
                Event.Reason = EGHMissReason::Invalid;
            }
            PublishImpact(Event);
            return;
        }
    }
    if (bInterrupt) CancelMelee(EGHMissReason::Interrupted);
}

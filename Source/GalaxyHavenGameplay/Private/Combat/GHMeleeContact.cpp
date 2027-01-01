#include "Combat/GHMeleeContact.h"
#include "Planet/GHPlanetCatalog.h"
#include "Abilities/GHAbilities.h"
#include "Combat/GHHitProfile.h"
#include "Action/GHActionRules.h"
#include "Combat/GHCombatTarget.h"
#include "Combat/GHWeaponProfiles.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Inventory/GHItemCatalog.h"
#include "Planet/GHPlanetFrame.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetMovement.h"
#include <gametools/combat/target.hpp>
#include <gametools/combat/hit_window.hpp>

bool FGHMeleeShape::Matches(const AGHPlanetCharacter& Pawn) const
{
    return WeaponEntry == Pawn.Hands().HeldEntry() &&
        Pawn.HeldItem() == (bSword ? EGHHeldItem::Sword : EGHHeldItem::Empty);
}

static const GH::Melee::FWeaponProfile* SwordProfile(GH::Pack::EEntry Entry)
{
    if (Entry == GH::Pack::EEntry::Empty) return nullptr;
    const auto* Item = GH::Pack::FindItem(Entry);
    return Item && Item->Hand == EGHHeldItem::Sword ? GH::Melee::FindWeaponProfile(Item->Attack) : nullptr;
}

static double MeleeHalfAngle(const UWorld* World, const GH::Melee::FWeaponProfile* Profile)
{
    return Profile ? Profile->HalfAngleDeg.Get(GH::Debug::Read(World, EGHParam::SwordHalfAngleDeg)) :
        GH::Debug::Read(World, EGHParam::FistHalfAngleDeg);
}

namespace GH::Melee
{
    bool FitsWindows(double Offset, TFunctionRef<double(EGHParam)> V)
    {
        for (const auto& W : WindowKeys)
        {
            const double Begin = V(W.Begin), End = V(W.End);
            if (!(Begin + Offset > 0. && Begin < End && End + Offset <= V(W.Stop))) return false;
        }
        return true;
    }
}

bool FGHMeleeRules::Read(const UWorld* World, GH::Pack::EEntry Entry)
{
    using P = EGHParam;
    const auto* Profile = SwordProfile(Entry);
    if (!Profile && Entry != GH::Pack::EEntry::Empty) return false;
    const auto* Store = World ? World->GetSubsystem<UGHDebugTuning>() : nullptr;
    const auto V = [&](P Id) { return Store ? Store->Get(Id) : GH::Debug::Read(nullptr, Id); };
    DrainBp = Profile ? Profile->DrainBp : 0;
    Shape.Revision = Store ? Store->Revision(P::TapContactBeginMs) : 0;
    Shape.WeaponEntry = uint8(Entry);
    Shape.bSword = Profile != nullptr;
    Shape.ReachCm = Profile ? Profile->ReachCm.Get(V(P::SwordReachCm)) : V(P::FistReachCm);
    Shape.HalfAngleDeg = MeleeHalfAngle(World, Profile);
    Shape.OriginHeightCm = V(P::OriginHeightCm);
    Shape.HeightToleranceCm = V(P::HeightToleranceCm);
    Shape.TrainingRadiusCm = V(P::TrainingRadiusCm);
    Shape.WildRadiusCm = V(P::WildRadiusCm);

    const int32 Offset = Profile ? int32(Profile->OffsetMs.Get(V(P::SwordOffsetMs))) : 0;
    int32 Index = 0;
    for (const auto& W : GH::Melee::WindowKeys)
        Windows[Index++] = FIntPoint(int32(V(W.Begin)) + Offset, int32(V(W.End)) + Offset);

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
    static_assert(UE_ARRAY_COUNT(Windows) == uint8(EStage::Full) + 2);
    if (Tier > uint8(EStage::Full)) return FIntPoint::ZeroValue;
    if (Tier == uint8(EStage::Tap)) return Windows[Combo == GH::Melee::LightSteps(Shape.bSword) ? 1 : 0];
    return Windows[Tier + 1];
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

    void FaceTarget(AGHPlanetCharacter& Pawn, const AActor& Target)
    {
        const FVector Here = Pawn.GetActorLocation();
        const FVector Up = Planet::FrameFor(Pawn.GetWorld()).UpAt(Here);
        const FVector To = FVector::VectorPlaneProject(Target.GetActorLocation() - Here, Up);
        if (Up.IsNormalized() && !To.IsNearlyZero())
            Pawn.SetActorRotation(FRotationMatrix::MakeFromZX(Up, To).ToQuat());
    }

    AActor* SelectTarget(const AGHPlanetCharacter& Pawn, const FGHTargetScope* Scope)
    {
        const FVector Center = Pawn.GetActorLocation();
        const FVector Up = Planet::FrameFor(Pawn.GetWorld()).UpAt(Center);
        const FVector Aim = Facing(Pawn, Up);
        const bool bCanTurn = Pawn.IsCombatAI();
        // HUD 与按压选同一目标。持工具时预览收起工具后的拳击方向。
        const auto* Profile = SwordProfile(Pack::EEntry(Pawn.Hands().HeldEntry()));
        if (!Profile && Pawn.HeldItem() == EGHHeldItem::Sword) return nullptr;
        const double Cos = FMath::Cos(FMath::DegreesToRadians(MeleeHalfAngle(Pawn.GetWorld(),Profile)));
        AActor* Best = nullptr;
        std::optional<gametools::combat::TargetRank> Rank;
        Combat::VisitEligible(Pawn,Scope,[&](AActor& Actor, IGHCombatTarget& Target)
        {
            const FVector Delta = Actor.GetActorLocation() - Center;
            const FVector To = FVector::VectorPlaneProject(Delta, Up);
            const bool bFront = bCanTurn || To.IsNearlyZero() || (To.GetSafeNormal() | Aim) >= Cos;
            const gametools::combat::TargetRank Next{Target.TargetPriority(bFront), Delta.SizeSquared(), Target.TargetId()};
            if (gametools::combat::prefer_target(Next, Rank) && Target.CanReach(Pawn))
            {
                Best = &Actor;
                Rank = Next;
            }
        });
        return Best;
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
        // 按目标近缘放宽剑击角度，判定和回看共用同一次计算。
        const double Angle = Shape.bSword ? FMath::Lerp(Shape.HalfAngleDeg,100.,
            1.-FMath::SmoothStep(50.,110.,Distance-Radius)) : Shape.HalfAngleDeg;
        Result.Sector = FVector(Shape.ReachCm, Angle, Radius);
        // 斜坡上可能同时超距和超高。先提示玩家靠近，进入水平范围后再诊断高差。
        if (Distance > Shape.ReachCm + Radius) Result.Reason = EGHMissReason::Range;
        else if (FMath::Abs(H) > Shape.HeightToleranceCm) Result.Reason = EGHMissReason::Height;
        else Result.Reason = Cos + UE_DOUBLE_SMALL_NUMBER < FMath::Cos(FMath::DegreesToRadians(Angle)) ?
            EGHMissReason::Angle : EGHMissReason::None;
        return Result;
    }

    static FGHMeleeContact Query(const AGHPlanetCharacter& Pawn, const AActor& Actor, const IGHCombatTarget& Target,
        const FGHActionFrame& Frame, const FGHMeleeShape& Shape)
    {
        const FVector Center = Pawn.GetActorLocation();
        const FVector Up = Planet::FrameFor(Pawn.GetWorld()).UpAt(Center);
        if (!Up.IsNormalized()) return {};
        const FVector Forward = Frame.StrikeForward(Up);
        const double Radius = Target.MeleeRadius(Shape);
        auto Result = Probe(Shape, Center, Up, Forward, Actor.GetActorLocation(), Radius);
        if (Result.Reason != EGHMissReason::None) return Result;
        FCollisionQueryParams Params(SCENE_QUERY_STAT(MeleeContact), true, &Pawn);
        Params.AddIgnoredActor(&Actor);
        // 剑击再从出手原点查到目标中心，防止扩大贴身扇区后打穿薄墙。
        const FVector End = Shape.bSword ? Actor.GetActorLocation() : Result.Point;
        if (!Target.CanReach(Pawn) || !GH::Combat::HasSightLine(*Pawn.GetWorld(),
            Center + Up * Shape.OriginHeightCm, End, Params))
            Result.Reason = EGHMissReason::Blocked;
        return Result;
    }
}

bool UGHActions::TryStartMelee(AActor* Target, const FMeleeRelease& Shot)
{
    auto& Pawn = *CastChecked<AGHPlanetCharacter>(GetOwner());
    const auto& Rules = Shot.Rules;
    if (!Pawn.HasAuthority() || bCommittingMelee || Active.Instance || Rules.Source.Current() != &Pawn ||
        !Rules.Melee.Shape.Matches(Pawn) || GH::Planet::Protected(*GetWorld(), Pawn.GetActorLocation()))
        return false;
    const bool bHeavy = Shot.Move == EGHMotion::Heavy;
    const auto Frame = NextMelee(Shot);
    if (Frame.BeginMs <= 0 || Frame.BeginMs >= Frame.EndMs || Frame.EndMs > Frame.DurationMs ||
        !Frame.StrikeDirection.IsNormalized() || !Frame.StrikeUp.IsNormalized()) return false;

    auto Shape = Rules.Melee.Shape;
    if (Frame.bSword)
    {
        const auto Cut = GH::Melee::SwordCut(bHeavy, Frame.Combo);
        Shape.ReachCm += Cut.ExtraReachCm;
        Shape.HalfAngleDeg = FMath::Min(85., Shape.HalfAngleDeg + Cut.ExtraAngleDeg);
    }
    // 守卫只在本招可触及时起手。接触窗仍按当时的位置和遮挡重新结算。
    if (Pawn.IsCombatAI())
    {
        const auto* Receiver = GH::Combat::Eligible(Target, Pawn);
        if (!Receiver || GH::Melee::Query(Pawn, *Target, *Receiver, Frame, Shape).Reason != EGHMissReason::None)
            return false;
    }

    // 玩家剑击即使起手时前方无人，也要给后续进入剑路的敌人保留整个接触窗。
    if (Target || Frame.bSword)
    {
        Active.Instance = Frame.Instance;
        Active.Source = Rules.Source;
        Active.Encounter = GH::Combat::Generation(Target);
        Active.Target = Target;
        Active.Power = bHeavy ? Rules.Power(Shot.HeldMs) : Rules.TapPower(Frame.Combo);
        Active.Shape = Shape;
        if (Frame.bSword)
        {
            Active.Scope = FGHTargetScope(Pawn);
            // 真正起招时消费一次。空挥也消费，同一刀的所有目标共用威力。
            Active.Power = GH::Combat::ConsumeRiposte(Pawn, Active.Power);
            Active.DrainBp = Rules.Melee.DrainBp;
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
    if (Active.Shape.bSword && (!Active.Target.IsValid() || !Active.HitTargets.IsEmpty()))
    {
        Active = {};
        RefreshTickEnabled();
        return;
    }
    FGHImpactEvent Event(Active.Source.Actor);
    Event.Instance = Active.Instance;
    Event.Encounter = Active.Encounter;
    Event.Other = Active.Target.Get();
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
    auto* Locked = Active.Target.Get();
    auto* Receiver = Cast<IGHCombatTarget>(Locked);
    const auto& Frame = Authoritative;
    const auto CheckAttack = [&]
    {
        if (!IsValid(this) || !IsValid(&Pawn) || Active.Instance != Instance) return false;
        const bool bTargetValid = Active.Shape.bSword || (Receiver && Active.Target.Get() == Locked &&
            Receiver->Encounter() == Active.Encounter && GH::Combat::Eligible(Locked, Pawn));
        if (bTargetValid && Frame.Instance == Instance && Active.Source.Current() == &Pawn && Pawn.IsCombatant() &&
            !GH::Planet::Protected(*GetWorld(), Pawn.GetActorLocation()) &&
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
    const auto ResolveContact = [&](AActor& Actor, IGHCombatTarget& Target, const FGHMeleeContact& Contact)
    {
        const int32 Generation = Target.Encounter();
        if (Contact.Reason == EGHMissReason::None && (!Target.SettleContact(Actor, Generation) || !CheckAttack() ||
            (Active.Shape.bSword && !GH::Combat::Eligible(&Actor, Pawn, &Active.Scope))))
        {
            if (Active.Instance == Instance && !Active.Shape.bSword) CancelMelee(EGHMissReason::Invalid);
            return;
        }
        auto Event = FGHImpactEvent::Contact(Pawn,Actor,EGHImpactSource::Melee,Contact.Point,Contact.Normal);
        Event.RuleRevision = Active.Shape.Revision;
        Event.DistanceCm = Contact.DistanceCm;
        Event.HeightCm = Contact.HeightCm;
        Event.AngleDeg = Contact.AngleDeg;
        Event.MeleeSector = Contact.Sector;
        Event.Reason = Contact.Reason;
        const int32 Power = Active.Power;
        const int32 DrainBp = Active.DrainBp;
        const auto Control = Active.Control;
        // 击败广播可重入 Clear。先登记本刀已命中的实体，提交过程中只使用本地快照。
        if (Active.Shape.bSword && Contact.Reason == EGHMissReason::None)
            Active.HitTargets.Add(&Actor);
        else
        {
            Active = {};
            RefreshTickEnabled();
        }
        if (Contact.Reason != EGHMissReason::None) Event.Outcome = EGHImpactOutcome::Miss;
        else if (!Target.Strike(Pawn, Power, Event, DrainBp))
        {
            // 拒绝未写入任何状态，也不占用该目标本刀的命中机会。
            if (Event.bSword && Active.Instance == Instance) Active.HitTargets.Pop(EAllowShrinking::No);
            Event.Outcome = EGHImpactOutcome::Cancelled;
            Event.Reason = EGHMissReason::Invalid;
        }
        else if (Event.Applied > 0 && !Event.bDowned)
        {
            if (IsValid(&Actor) && Target.Encounter() == Generation) Target.TryApplyMeleeReaction(Pawn, Control);
        }
        if (IsValid(&Pawn)) PublishImpact(Event);
    };

    if (!Active.Shape.bSword)
    {
        const auto Contact = GH::Melee::Query(Pawn,*Locked,*Receiver,Frame,Active.Shape);
        if (Contact.Reason == EGHMissReason::None || End >= Frame.EndMs) ResolveContact(*Locked,*Receiver,Contact);
        else if (bInterrupt) CancelMelee(EGHMissReason::Interrupted);
        return;
    }

    // 受击回调可重新进入角色动作，后续候选只认原来这一刀。
    GH::Combat::VisitEligible(Pawn,&Active.Scope,[&](AActor& Actor, IGHCombatTarget& Target)
    {
        if (Active.Instance != Instance || Active.HitTargets.Contains(&Actor)) return;
        const auto& Shape = Active.Shape;
        const double MaxHeight = FMath::Abs(Shape.OriginHeightCm)+Shape.HeightToleranceCm;
        if (FVector::DistSquared(Pawn.GetActorLocation(),Actor.GetActorLocation()) >
            FMath::Square(Shape.ReachCm+Target.MeleeRadius(Shape))+FMath::Square(MaxHeight)) return;
        const auto Contact = GH::Melee::Query(Pawn,Actor,Target,Frame,Shape);
        if (Contact.Reason == EGHMissReason::None) ResolveContact(Actor,Target,Contact);
    });
    if (Active.Instance != Instance) return;

    if (End >= Frame.EndMs)
    {
        // 整刀都未命中时最多反馈一次，避免同时显示命中与距离不足。
        if (Active.HitTargets.IsEmpty())
        {
            if (auto* Miss = GH::Melee::SelectTarget(Pawn,&Active.Scope))
            {
                auto& Target = *CastChecked<IGHCombatTarget>(Miss);
                const auto Contact = GH::Melee::Query(Pawn,*Miss,Target,Frame,Active.Shape);
                if (Contact.Reason != EGHMissReason::None)
                {
                    ResolveContact(*Miss,Target,Contact);
                    return;
                }
            }
        }
        Active = {};
        RefreshTickEnabled();
    }
    else if (bInterrupt) CancelMelee(EGHMissReason::Interrupted);
}

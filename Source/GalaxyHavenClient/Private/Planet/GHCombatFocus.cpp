#include "Planet/GHCombat.h"
#include "UI/Surface/SGHPlanetView.h"

#include "Combat/GHCombatTarget.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Combat/GHSwordGuard.h"
#include "Planet/GHPlanetCharacter.h"

using GH::Planet::FCombat;

namespace
{
    // 索敌沿用近处威胁的显示范围，不扩大近战授权距离。
    constexpr double FocusRangeCm = 1600.;

    bool FocusVisible(const AGHPlanetCharacter& Pawn, const AActor& Actor)
    {
        const auto Position = Actor.GetActorLocation();
        if (FVector::DistSquared(Position,Pawn.GetActorLocation()) > FMath::Square(FocusRangeCm)) return false;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(CombatFocus),true,&Pawn);
        Query.AddIgnoredActor(&Actor);
        const auto Eye = GH::Combat::PlayerEye(Pawn.GetActorLocation(),Pawn.GetActorUpVector());
        return GH::Combat::HasSightLine(*Pawn.GetWorld(),Eye,Position,Query);
    }

    bool CanLockOn(const AGHPlanetCharacter& Pawn)
    {
        return Pawn.IsLocallyControlled() && Pawn.Health() > 0 && !Pawn.Mount().IsMounted() &&
            (GH::Planet::CanMelee(Pawn.HeldItem()) || GH::Planet::IsRanged(Pawn.HeldItem()));
    }
}

void FCombat::SetSwordGuard(bool bRaised)
{
    if (bRaised == (GuardActor.Control != 0)) return;
    if (bRaised)
    {
        if (!Walker() || !CanLockOn(*Walker()) || Walker()->HeldItem() != EGHHeldItem::Sword ||
            Walker()->GetTraversal() != EGHTraversal::None) return;
        GuardActor.Capture(*Walker());
        GuardEntry = Walker()->Hands().HeldEntry();
        UpdateSwordGuard();
        return;
    }
    if (Walker() && GuardPress)
    {
        if (auto* Guard = Player() ? Player()->FindComponentByClass<UGHSwordGuard>() : nullptr)
            Guard->EndSwordGuard(GuardActor, GuardPress, GuardEntry);
    }
    ClearSwordGuard();
}

void FCombat::ClearSwordGuard()
{
    if (GuardPress && Walker()) Walker()->SetAiming(bAiming || LockedTarget.IsValid());
    GuardActor = {};
    GuardPress = 0;
    bGuardConfirmed = false;
}

void FCombat::UpdateSwordGuard()
{
    auto& Moves = Walker()->Actions();
    auto* Guard = Player() ? Player()->FindComponentByClass<UGHSwordGuard>() : nullptr;
    if (!Guard) return ClearSwordGuard();
    if (GuardPress)
    {
        // 回执和角色帧独立复制。旧回执、旧动作和排队都不能确认本轮举剑。
        const auto& Ack = Guard->LastGuard();
        if (Ack.Press < GuardPress) return;
        if (Ack.Press != GuardPress || !Ack.Serial) return ClearSwordGuard();
        const auto& Frame = Moves.AuthorityFrame();
        if (Frame.Serial < Ack.Serial || Frame.bGuardQueued) return;
        if (Frame.Motion != EGHMotion::Guard || !Frame.bSword) return ClearSwordGuard();
        if (!bGuardConfirmed) Walker()->SetAiming(true);
        bGuardConfirmed = true;
        return;
    }
    // 同帧的闪避和松键优先，等按压处理完再决定是否在当前一刀后举剑。
    if (Melee.PendingRelease() || Moves.IsPredicting()) return;
    const auto Frame = Moves.View().Frame;
    // 再次举剑可能早于上一轮松防同步，专服会按输入顺序复核。
    const bool bPreviousGuard = Frame.bSword && Frame.Motion == EGHMotion::Guard;
    const bool bAttacking = Frame.bSword && (Frame.Motion == EGHMotion::Strike || Frame.Motion == EGHMotion::Heavy);
    // 长按左键还在蓄力时，保留右键意图，松手出刀后再交给专服。
    if (!bAttacking)
    {
        if (Melee.HasRequest()) return;
        if (Melee.IsHeld() || (!bPreviousGuard && !Moves.Allows(EGHMotion::Guard))) return ClearSwordGuard();
    }
    GuardPress = Guard->BeginSwordGuard(*Walker());
    if (!GuardPress) return ClearSwordGuard();
    if (!bAttacking) Walker()->SetAiming(true);
}

void FCombat::SetTarget(AActor* Target)
{
    LockedTarget = Target;
    LockedEncounter = GH::Combat::Generation(Target);
    if (!Walker()) return;
    // 只借用移动组件已有的朝向同步和侧移，不触发右键变焦。
    Walker()->SetAiming(bAiming || bGuardConfirmed || Target != nullptr);
    View.Camera.SyncFacing(CombatForward());
}

FVector FCombat::CombatForward() const
{
    const auto* Target = LockedTarget.Get();
    if (!Target || !Walker()) return View.Camera.Forward();
    const FVector Up = -Walker()->GetCharacterMovement()->GetGravityDirection();
    return FVector::VectorPlaneProject(Target->GetActorLocation()-Walker()->GetActorLocation(),Up)
        .GetSafeNormal(UE_SMALL_NUMBER,View.Camera.Forward());
}

bool FCombat::CycleTarget()
{
    if (!Walker() || !Player() || !View.IsMouseLook() ||
        View.Modes.Building() || View.BlueprintControlsInput() || !CanLockOn(*Walker())) return false;
    TArray<AActor*,TInlineAllocator<8>> Candidates;
    GH::Combat::VisitEligible(*Walker(),nullptr,[&](AActor& Actor, IGHCombatTarget&)
    {
        if (FocusVisible(*Walker(),Actor)) Candidates.Add(&Actor);
    });
    if (Candidates.IsEmpty()) return false;

    // 首次选取视线前方的近敌。切换顺序按存活对象固定，镜头转动和敌人交错不会反复选回同一只。
    Candidates.Sort([](const AActor& A, const AActor& B){ return A.GetUniqueID() < B.GetUniqueID(); });
    const int32 Index = Candidates.IndexOfByKey(LockedTarget.Get());
    if (Index != INDEX_NONE)
    {
        SetTarget(Candidates.Num() == 1 ? nullptr : Candidates[(Index+1)%Candidates.Num()]);
        return true;
    }
    AActor* Best = nullptr;
    double BestScore = TNumericLimits<double>::Lowest();
    for (auto* Actor : Candidates)
    {
        const FVector Offset = Actor->GetActorLocation() - Walker()->GetActorLocation();
        const double Distance = Offset.Size();
        const double Score = View.Camera.Forward().Dot(Offset.GetSafeNormal()) - Distance/FocusRangeCm;
        if (Score > BestScore)
        {
            BestScore = Score;
            Best = Actor;
        }
    }
    SetTarget(Best);
    return true;
}

void FCombat::UpdateFocus()
{
    if (!GuardActor.Control && !LockedEncounter) return;
    const bool bCombat = Walker() && View.UsesLookCamera() && !View.Modes.Building() && !View.BlueprintControlsInput() &&
        CanLockOn(*Walker());
    if (GuardActor.Control)
    {
        if (!bCombat || Walker()->Hands().HeldEntry() != GuardEntry ||
            !GuardActor.Matches(*Walker()) || Walker()->GetTraversal() != EGHTraversal::None ||
            (Walker()->Actions().IsPredicting() && Walker()->Actions().Current() == EGHMotion::Dash))
            SetSwordGuard(false);
        else UpdateSwordGuard();
    }

    if (!LockedEncounter) return;
    auto* Actor = LockedTarget.Get();
    const auto* Target = bCombat ? GH::Combat::Eligible(Actor,*Walker()) : nullptr;
    if (!Target || Target->Encounter() != LockedEncounter || !FocusVisible(*Walker(),*Actor))
        SetTarget(nullptr);
}

#pragma once

#include "Action/GHActorIntent.h"
#include "Camera/GHCamera.h"
#include "Input/Reply.h"
#include "Planet/GHPlanetInput.h"

class AActor;
class AGHPlanetCharacter;
class APlayerController;
class SGHPlanetView;

namespace GH::Planet
{
    // 地表战斗输入：近战按压、弓、剑格挡、锁定目标和瞄准。只通过视图查询镜头、模式与指针状态。
    struct FCombat
    {
        static constexpr double FocusRangeCm = 1600.;
        explicit FCombat(SGHPlanetView& InView) : View(InView) {}
        ~FCombat();
        FCombat(const FCombat&) = delete;
        FCombat& operator=(const FCombat&) = delete;

        bool CanAttackWithPointer() const;
        void BeginAttack();
        void EndAttack(bool bValidAim);
        FReply ReloadWeapon();
        void CancelAttacks(EInputLoss Reason);
        void SetSwordGuard(bool bRaised);
        void UpdateSwordGuard();
        void ClearSwordGuard();
        void SetTarget(AActor* Target);
        bool CycleTarget();
        void UpdateFocus();
        void Update();
        void UpdateAimFeedback(float DeltaSeconds);
        FVector Forward() const;
        void UpdateQueuedBow();
        void ReleaseArrow(FVector TargetPoint);
        void CancelBow();
        enum class EBowSound : uint8 { Draw, Release, Hit };
        void BowSound(EBowSound Cue) const;
        void CancelMelee();
        void UpdateMelee();
        void Notify(const FText& Notice);
        bool HasAimWeapon() const;
        bool UsingBlockGun() const;
        TOptional<FVector> RangedAimPoint(AActor** OutHit = nullptr) const;
        bool HasRangedAimPoint() const;
        void SetAim(bool bEnable);
        bool IsAttackHeld() const { return Bow.Held() || Melee.IsHeld(); }
        void ResetFlash() { RangedFlash = RangedFlashDuration = 0.f; }

        TWeakObjectPtr<AActor> LockedTarget;
        int32 LockedEncounter = 0;
        FGHActorIntent GuardActor;
        uint8 GuardEntry = 0;
        int32 GuardPress = 0;
        bool bGuardConfirmed = false;
        FMeleeInput Melee;
        FDelegateHandle ReleaseTick;
        FText MeleeNotice;
        double MeleeNoticeUntil = 0.;
        FBowInput Bow;
        bool bOutsideBowSeat = false;
        float RangedFlash = 0.f, RangedFlashDuration = 0.f;
        bool bAiming = false;
        TWeakObjectPtr<AActor> RangedTarget;

    private:
        AGHPlanetCharacter* Walker() const;
        APlayerController* Player() const;
        SGHPlanetView& View;
    };
}

#pragma once

#include "InputCoreTypes.h"
#include "HAL/PlatformTime.h"
#include "GenericPlatform/GenericApplication.h"

class UGHPlayerSettings;

namespace GH::Planet
{
    enum class EBindingContext { World, Tool, Bag };

    struct FLogicalKey
    {
        FKey Key;
        bool bDown;
    };

    class FInputBindings
    {
    public:
        // 空结果表示已消费。未绑定的按键保留 Invalid，交由 Slate 继续路由。
        TOptional<FLogicalKey> Resolve(const UGHPlayerSettings& Settings, FKey Physical,
            const FModifierKeysState& Mods, bool bDown, bool bRepeat, EBindingContext Context = EBindingContext::World);
        void ReleasePointer(TFunctionRef<void(FKey)> Release);
        void ConsumeShift()
        {
            PendingModifiers.Remove(EKeys::LeftShift);
            PendingModifiers.Remove(EKeys::RightShift);
        }
        bool IsDown(FKey Key) const { return Pressed.FindKey(Key) != nullptr; }
        void Reset() { Pressed.Reset(); PendingModifiers.Reset(); }

    private:
        TMap<FKey, FKey> Pressed;
        TMap<FKey, FKey> PendingModifiers;
    };

    struct FWalkInput
    {
        TSet<FKey> HeldKeys;
        bool bRunLocked = false, bSprintLocked = false;
        double LastForward = -1.;
        uint64 SlideInputFrame = MAX_uint64;
        bool bClimbJumpQueued = false;
        bool bRollHeld = false;

        bool Sprinting() const
        {
            return bRunLocked || bSprintLocked || HeldKeys.Contains(EKeys::LeftShift) || HeldKeys.Contains(EKeys::RightShift);
        }

        bool Shift(FKey Key, bool bToggle, bool bRepeat)
        {
            if (!bToggle) HeldKeys.Add(Key);
            else if (!bRepeat) bSprintLocked = !bSprintLocked;
            return Sprinting();
        }

        void Forward(bool bForward, bool bAutoRun)
        {
            const double Now = FPlatformTime::Seconds();
            bRunLocked = bForward && bAutoRun && !bRunLocked && Now - LastForward < .32;
            LastForward = bForward && !bRunLocked ? Now : -1.;
        }

        FVector Axes(bool bFlying) const
        {
            const auto Held = [this](FKey Key, FKey Arrow) { return HeldKeys.Contains(Key) || HeldKeys.Contains(Arrow); };
            return FVector((bRunLocked || Held(EKeys::W,EKeys::Up)) - Held(EKeys::S,EKeys::Down),
                Held(EKeys::D,EKeys::Right) - Held(EKeys::A,EKeys::Left),
                bFlying ? HeldKeys.Contains(EKeys::SpaceBar) - HeldKeys.Contains(EKeys::C) : 0);
        }
    };

    // 拖出容差或取消单击后，即使光标回到起点，本次按压也不能再触发单击。
    class FPointerInput
    {
    public:
        FVector2D PressPoint = FVector2D::ZeroVector;
        bool IsPressed() const { return State != EState::Idle; }
        bool IsDragging() const { return State == EState::Drag; }
        bool CanClick(double DistanceSquared) const { return State == EState::Press && DistanceSquared <= ClickToleranceSquared; }
        void Press() { State = EState::Press; }
        void Move(double DistanceSquared) { if (DistanceSquared > ClickToleranceSquared) CancelClick(); }
        void CancelClick() { if (IsPressed()) State = EState::Drag; }
        void Reset() { State = EState::Idle; }

    private:
        static constexpr double ClickToleranceSquared = 16.;
        enum class EState { Idle, Press, Drag };
        EState State = EState::Idle;
    };

    // 请求可能提前失效，物理按键仍须等到松开。反过来，松开后也可能还在等同帧的闪避输入。
    class FMeleeInput
    {
    public:
        bool IsHeld() const { return bHeld; }
        bool HasRequest() const { return RequestId != 0; }
        bool PendingRelease() const { return HasRequest() && !bHeld; }

        void Press(TFunctionRef<int32()> Send)
        {
            bHeld = true;
            RequestId = Send();
        }

        bool Release()
        {
            if (!bHeld) return false;
            bHeld = false;
            return true;
        }

        bool QueueDash()
        {
            if (!HasRequest()) return false;
            bDash = true;
            return true;
        }

        bool Reconcile(int32 VisibleId, int64 HeldMs)
        {
            if (HasRequest() && VisibleId == RequestId && HeldMs >= 0) return true;
            RequestId = 0;
            bDash = false;
            return false;
        }

        // 让移动先处理翻滚和滑铲。可以发包后，疾步与松键依次走同一可靠通道。
        void Flush(TFunctionRef<void()> Dash, TFunctionRef<void(int32)> ReleaseCharge)
        {
            if (bDash)
            {
                bDash = false;
                Dash();
            }
            if (PendingRelease())
            {
                ReleaseCharge(RequestId);
                RequestId = 0;
            }
        }

        void Reset() { *this = {}; }

    private:
        int32 RequestId = 0;
        bool bHeld = false;
        bool bDash = false;
    };

    class FBowInput
    {
    public:
        struct FShot
        {
            int32 Life, Seat;
            bool bLook;
            // 松手后只保留世界坐标，移动和后续转镜不改变这次选点。
            TOptional<FVector> ReleasedPoint;
            int32 Request = 0;
        };

        bool Held() const { return bHeld; }
        bool ReleasedFreeArrow() const { return Queued && !Queued->bLook && Queued->ReleasedPoint; }
        const TOptional<FShot>& Pending() const { return Queued; }
        void Press() { bHeld = true; }
        void Queue(FShot Shot) { Queued = Shot; }
        void Release(FVector Point)
        {
            bHeld = false;
            if (Queued) Queued->ReleasedPoint = Point;
        }
        TOptional<FVector> Take()
        {
            const auto Point = Queued->ReleasedPoint;
            Queued.Reset();
            return Point;
        }
        void Reset() { *this = {}; }
    private:
        bool bHeld = false;
        TOptional<FShot> Queued;
    };

    enum class EInputLoss { OpenBag, BagCapture, WorldCapture, SwitchMode, Focus };

    struct FAttackInput
    {
        bool bMeleeHeld = false;
        bool bBowHeld = false;
        bool bReleasedFreeArrow = false;

        bool CancelMelee(EInputLoss Reason) const
        {
            return Reason == EInputLoss::OpenBag ? bMeleeHeld : Reason != EInputLoss::BagCapture;
        }

        bool CancelBow(EInputLoss Reason) const
        {
            if (Reason == EInputLoss::OpenBag) return bBowHeld;
            // 自由光标松手会立即归还捕获，已排队的箭仍需按松手时的瞄准点发出。
            if (Reason == EInputLoss::WorldCapture) return !bReleasedFreeArrow;
            return Reason == EInputLoss::Focus || Reason == EInputLoss::SwitchMode;
        }
    };
}

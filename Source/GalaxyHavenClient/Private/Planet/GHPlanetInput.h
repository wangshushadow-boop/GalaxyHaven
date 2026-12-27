#pragma once

#include "InputCoreTypes.h"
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
        bool IsDown(FKey Key) const { return Pressed.FindKey(Key) != nullptr; }
        void Reset() { Pressed.Reset(); }

    private:
        TMap<FKey, FKey> Pressed;
    };

    // 只记录视图捕获的用途，实际捕获归属始终由 Slate 提供。
    class FPointerCapture
    {
    public:
        bool IsLook(bool bCaptured) const { return bCaptured && Mode == EMode::Idle; }
        bool IsOrbiting() const { return Mode == EMode::Orbit; }
        bool IsPressed() const { return Mode == EMode::Press || IsDragging(); }
        bool IsDragging() const { return Mode == EMode::Drag; }
        bool CanClick(double DistanceSquared) const { return Mode == EMode::Press && DistanceSquared <= ClickToleranceSquared; }
        void Press() { Mode = EMode::Press; }
        void Orbit() { Mode = EMode::Orbit; }
        void Move(double DistanceSquared) { if (DistanceSquared > ClickToleranceSquared) CancelClick(); }
        void CancelClick() { if (IsPressed()) Mode = EMode::Drag; }
        void Reset() { Mode = EMode::Idle; }

    private:
        static constexpr double ClickToleranceSquared = 16.;
        enum class EMode { Idle, Press, Drag, Orbit };
        EMode Mode = EMode::Idle;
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

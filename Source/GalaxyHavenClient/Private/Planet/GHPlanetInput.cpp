#include "Planet/GHPlanetInput.h"
#include "Settings/GHPlayerSettings.h"

// 背包直接接收指针事件，开包前的鼠标绑定不会再经由 Dispatch 收到松键。
void GH::Planet::FInputBindings::ReleasePointer(TFunctionRef<void(FKey)> Release)
{
    for (auto It = Pressed.CreateIterator(); It; ++It)
    {
        const FKey Key = It.Value();
        if (!It.Key().IsMouseButton() && !Key.IsMouseButton()) continue;
        It.RemoveCurrent();
        if (!Key.IsMouseButton() && !Pressed.FindKey(Key)) Release(Key);
    }
}

TOptional<GH::Planet::FLogicalKey> GH::Planet::FInputBindings::Resolve(const UGHPlayerSettings& Settings,
    FKey Physical, const FModifierKeysState& Mods, bool bDown, bool bRepeat, EBindingContext Context)
{
    const FKey Mapped = Settings.Resolve(Physical, Mods);
    // 已取消的绑定不能交给新工具，未绑定键仍交回 Slate。
    if (!bDown || bRepeat)
    {
        const auto* Active = Pressed.Find(Physical);
        if (!Active)
        {
            if (Mapped.IsValid()) return {};
            return FLogicalKey{Mapped, bDown};
        }
        const FKey Key = *Active;
        if (bDown)
        {
            if (!Key.IsValid() || Key.IsMouseButton()) return {};
            return FLogicalKey{Key, true};
        }
        Pressed.Remove(Physical);
        if (!Key.IsValid()) return FLogicalKey{EKeys::LeftControl, true};
        if (Pressed.FindKey(Key)) return {};
        return FLogicalKey{Key, false};
    }

    if (Context == EBindingContext::Bag && Mapped.IsMouseButton()) return {};
    // 注册了 Ctrl 组合键时，先记下待定的单键翻滚。命中组合键后不再触发翻滚。
    const bool bCtrl = Physical == EKeys::LeftControl || Physical == EKeys::RightControl;
    if (bCtrl && Mapped == EKeys::LeftControl && Context == EBindingContext::World)
    {
        for (int32 I = 0; I < GH::Options::Actions().Num() * 2; ++I)
            if (Settings.Binding(I).bCtrl)
            {
                Pressed.Add(Physical, EKeys::Invalid);
                return {};
            }
    }
    else if (!bCtrl && Mods.IsControlDown() && Settings.Conflict(
        FInputChord(Physical, Mods.IsShiftDown(), true, Mods.IsAltDown(), Mods.IsCommandDown())) != INDEX_NONE)
    {
        for (const auto& Ctrl : {EKeys::LeftControl, EKeys::RightControl})
            if (Pressed.FindRef(Ctrl) == EKeys::Invalid) Pressed.Remove(Ctrl);
    }

    if (Mapped.IsValid()) Pressed.Add(Physical, Mapped);
    return FLogicalKey{Mapped, true};
}

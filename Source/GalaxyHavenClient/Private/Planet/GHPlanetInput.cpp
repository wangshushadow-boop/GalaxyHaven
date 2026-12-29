#include "Planet/GHPlanetInput.h"
#include "Settings/GHPlayerSettings.h"

// 切到背包时结束先前的指针动作和待定单键，键盘移动仍保留。
void GH::Planet::FInputBindings::ReleasePointer(TFunctionRef<void(FKey)> Release)
{
    PendingModifiers.Reset();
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
        FKey Tap;
        if (!bDown && PendingModifiers.RemoveAndCopyValue(Physical, Tap)) return FLogicalKey{Tap, true};
        const auto* Active = Pressed.Find(Physical);
        if (!Active)
        {
            if (Mapped.IsValid()) return {};
            return FLogicalKey{Mapped, bDown};
        }
        const FKey Key = *Active;
        if (bDown)
        {
            if (Key.IsMouseButton()) return {};
            return FLogicalKey{Key, true};
        }
        Pressed.Remove(Physical);
        if (Pressed.FindKey(Key)) return {};
        return FLogicalKey{Key, false};
    }

    if (Context == EBindingContext::Bag && Mapped.IsMouseButton()) return {};
    // 组合键用到的瞬时动作等松键再触发。按住快跑仍须在按下时生效。
    if (Physical.IsModifierKey())
    {
        const bool bTap = (Mapped == EKeys::LeftControl && Context == EBindingContext::World) ||
            (Mapped == EKeys::LeftAlt && Context == EBindingContext::Tool) ||
            (Mapped == EKeys::LeftShift && Settings.On(GH::Options::EId::SprintToggle));
        if (bTap && Settings.UsesModifier(Physical))
        {
            PendingModifiers.Add(Physical, Mapped);
            return {};
        }
    }
    else if (!PendingModifiers.IsEmpty())
    {
        const auto Chord = UGHPlayerSettings::MakeChord(Physical, Mods);
        if (Chord.HasAnyModifierKeys() && Settings.Conflict(Chord) != INDEX_NONE) PendingModifiers.Reset();
    }

    if (Mapped.IsValid()) Pressed.Add(Physical, Mapped);
    return FLogicalKey{Mapped, true};
}

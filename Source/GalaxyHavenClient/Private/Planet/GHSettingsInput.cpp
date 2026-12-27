#include "Planet/SGHPlanetView.h"
#include "Planet/GHPlanetCharacter.h"
#include "Settings/SGHSettingsMenu.h"

FReply SGHPlanetView::ResumeGame()
{
    const bool bCursor=Preferences->On(GH::Options::EId::Cursor);
    return MouseLook(bWalking && Modes.ResumeSettings(bCursor));
}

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

FReply SGHPlanetView::Dispatch(FKey Physical, const FInputEvent& Event, bool bDown, const FPointerEvent* Mouse)
{
    if (Menu->Active()) return FReply::Handled();
    if (Mouse && Modes.PanelOpen()) return bDown ? PointerDown(*Mouse) : PointerUp(*Mouse);
    const auto Context = Modes.Bindings(BlueprintControlsInput());
    const auto Logical = InputBindings.Resolve(*Preferences, Physical, Event.GetModifierKeys(), bDown, Event.IsRepeat(), Context);
    if (!Logical) return FReply::Handled();
    const FKey Key = Logical->Key;
    if (!Key.IsValid()) return FReply::Unhandled();
    if (Key.IsMouseButton())
    {
        if (Mouse && Key == Physical) return bDown ? PointerDown(*Mouse) : PointerUp(*Mouse);
        const FVector2D Point = Mouse ? FVector2D(Mouse->GetScreenSpacePosition()) : AimPoint();
        TSet<FKey> Buttons;
        if (bDown) Buttons.Add(Key);
        const FPointerEvent MouseEvent(0, Point, Point, Buttons, Key, 0, Event.GetModifierKeys());
        return bDown ? PointerDown(MouseEvent) : PointerUp(MouseEvent);
    }
    if (!Logical->bDown) return KeyUp(Key);
    return KeyDown(FKeyEvent(Key, Event.GetModifierKeys(), Event.GetUserIndex(), bDown && Event.IsRepeat(), 0, 0));
}

FReply SGHPlanetView::OnKeyDown(const FGeometry&,const FKeyEvent& Event)
{
    // 方向键默认也是 WASD 的别名，锁定时先按物理键处理，保留 WASD 行走。
    if (!Menu->Active() && NudgePlacement(Event)) return FReply::Handled();
    return Dispatch(Event.GetKey(),Event,true);
}

FReply SGHPlanetView::OnKeyUp(const FGeometry&,const FKeyEvent& Event)
{
    return Dispatch(Event.GetKey(),Event,false);
}

FReply SGHPlanetView::OnMouseButtonDown(const FGeometry&,const FPointerEvent& Mouse)
{
    return Dispatch(Mouse.GetEffectingButton(),Mouse,true,&Mouse);
}

FReply SGHPlanetView::OnMouseButtonUp(const FGeometry&,const FPointerEvent& Mouse)
{
    return Dispatch(Mouse.GetEffectingButton(),Mouse,false,&Mouse);
}

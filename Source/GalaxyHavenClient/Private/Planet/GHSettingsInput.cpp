#include "Planet/SGHPlanetView.h"
#include "Planet/GHPlanetCharacter.h"
#include "Settings/SGHSettingsMenu.h"

FReply SGHPlanetView::ResumeGame()
{
    const bool bCursor=Preferences->On(GH::Options::EId::Cursor);
    return MouseLook(bWalking && (bCursor!=bInitialCursor ? !bCursor : bMenuLook));
}

int32 SGHPlanetView::TurnStep(GH::Building::EPart Kind) const
{
    using namespace GH::Building;
    if (Kind == EPart::Module) return 90;
    const int32 Step=TurnDegrees(*Walker->GetWorld(),Kind);
    return Kind==EPart::Foundation || Kind==EPart::Wall ? Preferences->Rotation(Kind==EPart::Wall,Step) : Step;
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
    FKey Key = Settings.Resolve(Physical, Mods);
    // 键盘映射的攻击或瞄准不能模拟背包点击。已按下的移动键仍按原映射松开。
    if (Context == EBindingContext::Bag && Key.IsMouseButton() && !Pressed.Contains(Physical)) return {};

    // 注册了 Ctrl 组合键时，先记下待定的单键翻滚。命中组合键后不再触发翻滚。
    if (Physical == EKeys::LeftControl || Physical == EKeys::RightControl)
    {
        const auto* Ctrl = Pressed.Find(Physical);
        if (!bDown && Ctrl && !Ctrl->IsValid())
        {
            Pressed.Remove(Physical);
            return FLogicalKey{EKeys::LeftControl, true};
        }
        if (bDown && Key == EKeys::LeftControl && Context == EBindingContext::World)
        {
            for (int32 I = 0; I < GH::Options::Actions().Num() * 2; ++I)
                if (Settings.Binding(I).bCtrl)
                {
                    if (!bRepeat) Pressed.Add(Physical, EKeys::Invalid);
                    return {};
                }
        }
    }
    else if (bDown && Mods.IsControlDown() && Settings.Conflict(
        FInputChord(Physical, Mods.IsShiftDown(), true, Mods.IsAltDown(), Mods.IsCommandDown())) != INDEX_NONE)
    {
        for (const auto& Ctrl : {EKeys::LeftControl, EKeys::RightControl})
            if (Pressed.FindRef(Ctrl) == EKeys::Invalid) Pressed.Remove(Ctrl);
    }

    // 先松修饰键时，重复和松键仍沿用按下时的映射。最后一个别名松开才结束动作。
    const auto* Active = Pressed.Find(Physical);
    if (!bDown)
    {
        if (Active) Key = *Active;
        Pressed.Remove(Physical);
        if (Pressed.FindKey(Key)) return {};
    }
    else if (bRepeat && Active) Key = *Active;
    else if (Key.IsValid()) Pressed.Add(Physical, Key);
    if (bDown && bRepeat && Key.IsMouseButton()) return {};
    return FLogicalKey{Key, bDown};
}

FReply SGHPlanetView::Dispatch(FKey Physical, const FInputEvent& Event, bool bDown, const FPointerEvent* Mouse)
{
    if (Menu->Active()) return FReply::Handled();
    using GH::Planet::EBindingContext;
    const auto Context = bBagOpen ? EBindingContext::Bag :
        (bBuilding || BlueprintActive() ? EBindingContext::Tool : EBindingContext::World);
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
    return Dispatch(Event.GetKey(),Event,true);
}

FReply SGHPlanetView::OnKeyUp(const FGeometry&,const FKeyEvent& Event)
{
    return Dispatch(Event.GetKey(),Event,false);
}

FReply SGHPlanetView::OnMouseButtonDown(const FGeometry&,const FPointerEvent& Mouse)
{
    if (Menu->Active()) return FReply::Handled();
    if (bBagOpen || bCampOpen) return PointerDown(Mouse);
    return Dispatch(Mouse.GetEffectingButton(),Mouse,true,&Mouse);
}

FReply SGHPlanetView::OnMouseButtonUp(const FGeometry&,const FPointerEvent& Mouse)
{
    if (Menu->Active()) return FReply::Handled();
    if (bBagOpen || bCampOpen) return PointerUp(Mouse);
    return Dispatch(Mouse.GetEffectingButton(),Mouse,false,&Mouse);
}

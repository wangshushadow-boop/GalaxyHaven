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
    const int32 Step=TurnDegrees(*Walker->GetWorld(),Kind);
    return Kind==EPart::Foundation || Kind==EPart::Wall ? Preferences->Rotation(Kind==EPart::Wall,Step) : Step;
}

bool SGHPlanetView::ConfirmRemoval(const FGHBuildRequest& Request)
{
    if (!Preferences->On(GH::Options::EId::Confirm)) return true;
    const auto Now=FPlatformTime::Seconds();
    if (ConfirmTarget && ConfirmTarget->TargetId==Request.TargetId && ConfirmTarget->GroupId==Request.GroupId &&
        ConfirmTarget->Revision==Request.Revision && Now<=ConfirmUntil)
    {
        ConfirmTarget.Reset();
        return true;
    }
    ConfirmTarget=Request;
    ConfirmUntil=Now+2.5;
    BrushHint=INVTEXT("再次点击确认拆除");
    return false;
}

// 按下时记录逻辑键，先松组合键中的修饰键也能正确结束原来的动作。
FReply SGHPlanetView::Dispatch(FKey Physical,const FInputEvent& Event,bool bDown,const FPointerEvent* Mouse)
{
    if (Menu->Active()) return FReply::Handled();
    const auto& Mods = Event.GetModifierKeys();
    FKey Key = Preferences->Resolve(Physical,Mods);
    // 注册了 Ctrl 组合键时，单击 Ctrl 在松手时翻滚。命中组合键则不再同时翻滚。
    // 未使用 Ctrl 组合键的玩家仍在按下时立即翻滚。
    if (Physical==EKeys::LeftControl || Physical==EKeys::RightControl)
    {
        if (!bDown && PressedActions.FindRef(Physical)==EKeys::Invalid && PressedActions.Contains(Physical))
        {
            PressedActions.Remove(Physical);
            return KeyDown(FKeyEvent(EKeys::LeftControl,Mods,Event.GetUserIndex(),false,0,0));
        }
        if (bDown && Key==EKeys::LeftControl && !bBuilding && !bBagOpen && !BlueprintActive())
        {
            for (int32 I=0; I<GH::Options::Actions().Num()*2; ++I)
                if (Preferences->Binding(I).bCtrl)
                {
                    if (!Event.IsRepeat()) PressedActions.Add(Physical,EKeys::Invalid);
                    return FReply::Handled();
                }
        }
    }
    else if (bDown && Mods.IsControlDown() && Preferences->Conflict(
        FInputChord(Physical,Mods.IsShiftDown(),true,Mods.IsAltDown(),Mods.IsCommandDown()))!=INDEX_NONE)
    {
        for (const auto& Ctrl : {EKeys::LeftControl,EKeys::RightControl})
            if (PressedActions.FindRef(Ctrl)==EKeys::Invalid) PressedActions.Remove(Ctrl);
    }
    if (!bDown)
    {
        if (const auto* Active=PressedActions.Find(Physical)) Key=*Active;
        PressedActions.Remove(Physical);
        if (PressedActions.FindKey(Key)) return FReply::Handled();
    }
    else if (Event.IsRepeat() && PressedActions.Contains(Physical)) Key=PressedActions.FindChecked(Physical);
    else if (Key.IsValid()) PressedActions.Add(Physical,Key);
    if (!Key.IsValid()) return FReply::Unhandled();
    if (Key.IsMouseButton())
    {
        if (bDown && Event.IsRepeat()) return FReply::Handled();
        if (Mouse && Key==Physical) return bDown ? PointerDown(*Mouse) : PointerUp(*Mouse);
        const FVector2D Point=Mouse ? FVector2D(Mouse->GetScreenSpacePosition()) : AimPoint();
        TSet<FKey> Buttons;
        if (bDown) Buttons.Add(Key);
        const FPointerEvent Pointer(0,Point,Point,Buttons,Key,0,Event.GetModifierKeys());
        return bDown ? PointerDown(Pointer) : PointerUp(Pointer);
    }
    const FKeyEvent Input(Key,Event.GetModifierKeys(),Event.GetUserIndex(),Event.IsRepeat(),0,0);
    return bDown ? KeyDown(Input) : KeyUp(Input);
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

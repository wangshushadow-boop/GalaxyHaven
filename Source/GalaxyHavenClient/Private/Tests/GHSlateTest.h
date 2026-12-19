#pragma once

#include "Planet/SGHPlanetView.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"

// 自动化沿真实 Slate 路由操作控件，避免按固定分辨率猜测坐标。
namespace GH::SlateTests
{
    inline TSharedPtr<SWidget> FindWidget(const TSharedRef<SWidget>& Widget, FName Name)
    {
        if (Widget->GetType() == Name || Widget->GetTag() == Name)
        {
            return Widget;
        }
        auto* Children = Widget->GetChildren();
        for (int32 I = 0; I < Children->Num(); ++I)
        {
            if (auto Found = FindWidget(Children->GetChildAt(I), Name)) return Found;
        }
        return nullptr;
    }

    inline TSharedPtr<SGHPlanetView> PlanetView()
    {
        return StaticCastSharedPtr<SGHPlanetView>(FindWidget(
            FSlateApplication::Get().GetGameViewport().ToSharedRef(), TEXT("SGHPlanetView")));
    }

    inline bool ClickButton(FName Tag)
    {
        auto& Slate = FSlateApplication::Get();
        if (const auto View = PlanetView(); View && View->IsMouseLook())
        {
            const FKeyEvent TogglePointer(EKeys::P, FModifierKeysState(), 0, false, 0, 0);
            Slate.ProcessKeyDownEvent(TogglePointer);
            Slate.ProcessKeyUpEvent(TogglePointer);
        }
        auto Button = FindWidget(Slate.GetGameViewport().ToSharedRef(), Tag);
        if (!Button || !Button->GetVisibility().IsVisible()) return false;
        auto Window = Slate.FindWidgetWindow(Button.ToSharedRef());
        if (!Window) return false;
        const auto& Geo = Button->GetCachedGeometry();
        const auto P = Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f);
        auto Path = Slate.LocateWindowUnderMouse(P, {Window.ToSharedRef()});
        if (!Path.ContainsWidget(Button.Get())) return false;
        const auto Left = EKeys::LeftMouseButton;
        const auto Event = [&](TSet<FKey> Keys)
        {
            return FPointerEvent(FSlateApplication::CursorPointerIndex, P, P, Keys, Left, 0, FModifierKeysState());
        };
        Slate.RoutePointerMoveEvent(Path, Event({}), false);
        if (!Button->IsHovered()) return false;
        Slate.RoutePointerDownEvent(Path, Event({Left}));
        Slate.RoutePointerUpEvent(Path, Event({}));
        return true;
    }

    inline void SendWalkKey(FKey Key, bool bPressed)
    {
        const FKeyEvent Event(Key, FModifierKeysState(), 0, false, 0, 0);
        if (bPressed) FSlateApplication::Get().ProcessKeyDownEvent(Event);
        else FSlateApplication::Get().ProcessKeyUpEvent(Event);
    }

}

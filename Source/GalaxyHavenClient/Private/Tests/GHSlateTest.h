#pragma once

#include "UI/Surface/SGHPlanetView.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"
#include "Widgets/Text/STextBlock.h"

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

    inline FText BagNotice()
    {
        const auto View = PlanetView();
        if (!View) return FText::GetEmpty();
        const auto Banner = FindWidget(View.ToSharedRef(), "BagNotice");
        if (!Banner || !Banner->GetVisibility().IsVisible()) return FText::GetEmpty();
        const auto Label = StaticCastSharedPtr<STextBlock>(FindWidget(Banner.ToSharedRef(), "STextBlock"));
        return Label ? Label->GetText() : FText::GetEmpty();
    }

    inline bool ClickButton(FName Tag, FKey MouseButton = EKeys::LeftMouseButton)
    {
        auto& Slate = FSlateApplication::Get();
        if (const auto View = PlanetView(); View && View->IsMouseLook())
        {
            const FKeyEvent ReleasePointer(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0);
            Slate.ProcessKeyDownEvent(ReleasePointer);
            Slate.ProcessKeyUpEvent(ReleasePointer);
        }
        auto Button = FindWidget(Slate.GetGameViewport().ToSharedRef(), Tag);
        if (!Button || !Button->GetVisibility().IsVisible()) return false;
        auto Window = Slate.FindWidgetWindow(Button.ToSharedRef());
        if (!Window) return false;
        const auto& Geo = Button->GetCachedGeometry();
        const auto P = Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f);
        auto Path = Slate.LocateWindowUnderMouse(P, {Window.ToSharedRef()});
        if (!Path.ContainsWidget(Button.Get())) return false;
        const auto Event = [&](TSet<FKey> Keys)
        {
            return FPointerEvent(FSlateApplication::CursorPointerIndex, P, P, Keys, MouseButton, 0, FModifierKeysState());
        };
        Slate.RoutePointerMoveEvent(Path, Event({}), false);
        if (!Button->IsHovered()) return false;
        Slate.RoutePointerDownEvent(Path, Event({MouseButton}));
        Slate.RoutePointerUpEvent(Path, Event({}));
        return true;
    }

    // 只路由按下和移动，不更新 Slate 的全局按键表，模拟左键已抬起、背包却没收到松键。
    inline bool SimulateMissedRelease(FName Tag, FVector2D Target)
    {
        auto& Slate = FSlateApplication::Get();
        const auto Tile = FindWidget(Slate.GetGameViewport().ToSharedRef(),Tag);
        if (!Tile || Target.IsZero()) return false;
        const auto Window = Slate.FindWidgetWindow(Tile.ToSharedRef());
        if (!Window) return false;
        const auto& Geo = Tile->GetCachedGeometry();
        const FVector2D Start = Geo.LocalToAbsolute(Geo.GetLocalSize()*.5f);
        auto From = Slate.LocateWindowUnderMouse(Start,{Window.ToSharedRef()});
        if (!From.ContainsWidget(Tile.Get())) return false;
        auto To = Slate.LocateWindowUnderMouse(Target,{Window.ToSharedRef()});
        const auto Left = EKeys::LeftMouseButton;
        const uint32 Cursor = FSlateApplication::CursorPointerIndex;
        Slate.RoutePointerDownEvent(From,FPointerEvent(Cursor,Start,Start,{Left},Left,0,FModifierKeysState()));
        Slate.RoutePointerMoveEvent(To,FPointerEvent(Cursor,Target,Start,{Left},EKeys::Invalid,0,FModifierKeysState()),false);
        return true;
    }

    // 右键打开物品菜单，下一帧命中网格更新后再点主操作。调用方保持在当前步骤直到完成。
    inline bool UsePackItem(FName Tag)
    {
        const auto View = PlanetView();
        if (!View) return false;
        if (FindWidget(View.ToSharedRef(), "BagUse")) return ClickButton("BagUse");
        ClickButton(Tag,EKeys::RightMouseButton);
        return false;
    }

    inline void SendWalkKey(FKey Key, bool bPressed)
    {
        const FKeyEvent Event(Key, FModifierKeysState(), 0, false, 0, 0);
        if (bPressed) FSlateApplication::Get().ProcessKeyDownEvent(Event);
        else FSlateApplication::Get().ProcessKeyUpEvent(Event);
    }

    // 需要在场景中操作的用例，换装后主动关包。
    inline bool EquipAndClosePack(FName Tag)
    {
        if (!UsePackItem(Tag)) return false;
        SendWalkKey(EKeys::Tab,true);
        SendWalkKey(EKeys::Tab,false);
        return true;
    }

}

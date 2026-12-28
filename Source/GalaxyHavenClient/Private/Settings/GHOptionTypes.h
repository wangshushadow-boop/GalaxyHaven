#pragma once

#include "Debug/GHDebug.h"
#include "Framework/Commands/InputChord.h"

namespace GH::Options
{
    enum class EPage : uint8 { Game, Controls, Keys, Build, HUD, Count };
    enum class EId : uint8
    {
#define GH_OPTION(Id, ...) Id,
#include "Settings/GHOptions.inl"
#undef GH_OPTION
        Count
    };
    struct FOption
    {
        EId Id;
        EPage Page;
        const TCHAR *Key, *Label, *English;
        double Min, Max, Step;
        TOptional<double> Initial;
        EGHParam Source;
        const TCHAR* Choices = nullptr;
        const TCHAR* EnglishChoices = nullptr;
        bool Toggle() const { return !Choices && Min==0 && Max==1 && Step==1; }
    };
    struct FAction
    {
        FKey Key;
        const TCHAR *Label, *English;
        FKey Alternate;
    };
    struct FWindowLayout
    {
        static constexpr float MinScale=.5f, MaxScale=1.5f;
        // 窗口左上角在可移动范围内的比例，分辨率变化时仍能贴住原来的边。
        FVector2D Position = FVector2D::ZeroVector;
        float Scale = 1.f;

        bool Valid() const
        {
            return Position.X>=0 && Position.X<=1 && Position.Y>=0 && Position.Y<=1 &&
                Scale>=MinScale && Scale<=MaxScale;
        }
    };
    TConstArrayView<FOption> Registry();
    TConstArrayView<FAction> Actions();
    // 按快捷栏从左到右排列，键位设置、输入分派和按键提示共用。
    TConstArrayView<FAction> HotbarActions();
    FLinearColor Swatch(int32 Index);
}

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
    TConstArrayView<FOption> Registry();
    TConstArrayView<FAction> Actions();
    FLinearColor Swatch(int32 Index);
}

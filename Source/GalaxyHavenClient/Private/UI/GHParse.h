#pragma once

#include "Framework/Commands/InputChord.h"

namespace GH::UI
{
    template<typename T>
    bool ParseNumber(const FString& Text, T& Out)
    {
        return Text.IsNumeric() && LexTryParseString(Out, *Text);
    }

    inline FString FormatChord(const FInputChord& Chord)
    {
        const int32 Mask = Chord.bShift + 2 * Chord.bCtrl + 4 * Chord.bAlt + 8 * Chord.bCmd;
        return Chord.Key.ToString() + TEXT("|") + FString::FromInt(Mask);
    }

    inline bool ParseChord(const FString& Text, FInputChord& Out)
    {
        FString Key, Mask;
        int32 M = 0;
        if (!Text.Split(TEXT("|"), &Key, &Mask) || !ParseNumber(Mask, M) || M < 0 || M > 15) return false;
        Out = FInputChord(FKey(FName(*Key)), M & 1, M & 2, M & 4, M & 8);
        return Out.Key.IsValid();
    }
}

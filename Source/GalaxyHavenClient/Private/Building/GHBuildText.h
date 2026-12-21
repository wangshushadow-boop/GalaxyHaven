#pragma once

#include "Building/GHPartShape.h"

class UGHPlayerSettings;

namespace GH::Building::BuildText
{
    bool English();
    FText Label(const TCHAR* Chinese, const TCHAR* EnglishText);
    FText Shape(const Module::FShapeDefinition& Def);
    FText Material(uint8 Code);
    const TCHAR* Ingredient(int32 Index);
    FText Snap(const UGHPlayerSettings& Settings);
    FText Reason(EPlacement Result);
}

#pragma once

#include "Building/GHPartShape.h"
#include "Building/GHConstruction.h"

namespace GH::Building::BuildText
{
    bool English();
    FText Label(const TCHAR* Chinese, const TCHAR* EnglishText);
    FText Shape(const Module::FShapeDefinition& Def);
    FText Material(uint8 Code);
    const TCHAR* Ingredient(int32 Index);
    FString Loss(const FConstructionCost& Cost,double UsedCm);
    FText Reason(EPlacement Result);
}

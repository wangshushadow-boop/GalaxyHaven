#pragma once

#include "Building/GHPartShape.h"
#include "Building/GHConstruction.h"

struct FGHInventorySnapshot;

namespace GH::Building::BuildText
{
    bool English();
    FString String(const TCHAR* Chinese, const TCHAR* EnglishText);
    FText Label(const TCHAR* Chinese, const TCHAR* EnglishText);
    FString Tilt(double Degrees);
    FText Shape(const Module::FShapeDefinition& Def);
    FText Material(uint8 Code);
    const TCHAR* Ingredient(int32 Index);
    FString Quote(const FConstructionCost& Cost, double UsedCm = 0., const FGHInventorySnapshot* Bag = nullptr);
    FText Reason(EPlacement Result);
    FText Feedback(EGHBuildAction Action, EPlacement Result);
}

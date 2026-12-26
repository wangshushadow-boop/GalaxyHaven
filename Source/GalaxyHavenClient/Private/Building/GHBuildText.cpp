#include "Building/GHBuildText.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"

namespace GH::Building::BuildText
{
    bool English()
    {
        return FInternationalization::Get().GetCurrentLanguage()->GetTwoLetterISOLanguageName() == TEXT("en");
    }

    FText Label(const TCHAR* Chinese, const TCHAR* EnglishText)
    {
        return FText::FromString(English() ? EnglishText : Chinese);
    }

    FText Shape(const Module::FShapeDefinition& Def)
    {
        return FText::FromString(FString::Printf(TEXT("%g m"), double(Def.Size.Z) / 100.));
    }

    FText Material(uint8 Code)
    {
        static const TCHAR* Names[] = {TEXT(""),TEXT("Wood"),TEXT("Stone"),TEXT("Iron ore"),TEXT("Copper ore"),
            TEXT("Planks"),TEXT("Metal"),TEXT("Brick"),TEXT("Glass"),TEXT("Alloy")};
        return English() && Code < UE_ARRAY_COUNT(Names) ? FText::FromString(Names[Code]) : Module::MaterialName(Code);
    }

    const TCHAR* Ingredient(int32 Index)
    {
        static const TCHAR* Names[] = {TEXT("Wood"),TEXT("Soil"),TEXT("Stone"),TEXT("Iron ore"),
            TEXT("Copper ore"),TEXT("Planks"),TEXT("Metal"),TEXT("Brick")};
        static_assert(UE_ARRAY_COUNT(Names) == Inventory::ResourceCount);
        return English() ? Names[Index] : Inventory::MaterialName(Index);
    }

    FString Loss(const FConstructionCost& Cost,double UsedCm)
    {
        double StockCm = 0.;
        for (uint8 M=1; M<=Stock::MaterialCount; ++M)
            for (const auto& Def : Module::Catalog())
                StockCm += Module::StockCm(Def.Shape) * Cost.Required(Stock::Index(M,Def.Shape));
        if (StockCm-UsedCm < .001) return {};
        return FText::Format(Label(TEXT("   损耗 {0} cm"),TEXT("   Offcuts {0} cm")),StockCm-UsedCm).ToString();
    }

    FText Reason(EPlacement Result)
    {
        if (!English()) return PlacementMessage(Result);
        switch (Result)
        {
        case EPlacement::BrokenJoint: return INVTEXT("Joint already broken");
        case EPlacement::NeedPost: return INVTEXT("Aim at a piece with a joint");
        case EPlacement::NeedFloor: return INVTEXT("Aim at level ground or a solid surface");
        case EPlacement::NeedSupport: return INVTEXT("Add support under the new piece");
        case EPlacement::Miss: return INVTEXT("Aim at a visible surface");
        case EPlacement::Blocked: return INVTEXT("Clear the obstruction");
        case EPlacement::Occupied: return INVTEXT("Occupied. Shift one grid step or select another face");
        case EPlacement::TooFar: return INVTEXT("Outside the build area");
        case EPlacement::Shortage: return INVTEXT("Insufficient materials");
        case EPlacement::Stale: return INVTEXT("The site changed. Check the preview again");
        case EPlacement::Buried: return INVTEXT("Piece is completely buried in terrain");
        case EPlacement::NoChange: return INVTEXT("Already built");
        case EPlacement::Undamaged: return INVTEXT("No repair needed");
        case EPlacement::Overload: return INVTEXT("Load limit exceeded. Add more support.");
        case EPlacement::Limit: return INVTEXT("Try a shorter drag");
        case EPlacement::Invalid: return INVTEXT("Choose a valid face");
        default: return PlacementMessage(Result);
        }
    }
}

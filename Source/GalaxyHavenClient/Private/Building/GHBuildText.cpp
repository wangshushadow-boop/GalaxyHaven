#include "Building/GHBuildText.h"
#include "Settings/GHPlayerSettings.h"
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
        if (!English()) return Def.Label;
        static const TCHAR* Names[] = {
            TEXT("Block"), TEXT("Plate 1 m"), TEXT("Plate 2 m"), TEXT("Half plate"), TEXT("Plate 4 m"),
            TEXT("Wall 1 m"), TEXT("Wall 2 m"), TEXT("Wall 4 m"), TEXT("Half wall"),
            TEXT("Post 1 m"), TEXT("Post 2 m"), TEXT("Post 4 m"), TEXT("Bar 1 m"), TEXT("Bar 2 m"), TEXT("Bar 4 m"),
            TEXT("Brace 3 × 2 m"), TEXT("Triangle"), TEXT("Ramp"), TEXT("Step"), TEXT("Landing"),
            TEXT("Arc wall R2"), TEXT("Sector R2"), TEXT("Cone R2"), TEXT("Arc wall R4"), TEXT("Sector R4"),
            TEXT("Cone R4"), TEXT("Window"), TEXT("Rail"), TEXT("Ridge"), TEXT("Cube 20 cm")
        };
        static_assert(UE_ARRAY_COUNT(Names) == int32(EGHShape::Cube)+1);
        return uint8(Def.Shape) < UE_ARRAY_COUNT(Names) ? FText::FromString(Names[uint8(Def.Shape)]) : Def.Label;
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

    // 绑定、吸附偏好、当前手势各自提供原始信息，不对最终显示的句子做关键词替换。
    FText Snap(const UGHPlayerSettings& Settings)
    {
        switch (int32(Settings.Get(Options::EId::Snap)))
        {
        case 0: return FText::Format(Label(TEXT("按住 {0} 吸附"),TEXT("Hold {0} to snap")), Settings.Label(EKeys::LeftAlt));
        case 1: return FText::Format(Label(TEXT("按住 {0} 关闭吸附"),TEXT("Hold {0} to unsnap")), Settings.Label(EKeys::LeftAlt));
        case 2: return Label(TEXT("始终吸附"),TEXT("Snap on"));
        default: return Label(TEXT("吸附已关闭"),TEXT("Snap off"));
        }
    }

    FText Reason(EPlacement Result)
    {
        if (!English()) return PlacementMessage(Result);
        switch (Result)
        {
        case EPlacement::NeedFloor: return INVTEXT("Aim at a foundation or a connected piece");
        case EPlacement::NeedSupport: return INVTEXT("Add support under the new piece");
        case EPlacement::Miss: return INVTEXT("Aim at a visible surface");
        case EPlacement::Blocked: return INVTEXT("Clear the obstruction");
        case EPlacement::Occupied: return INVTEXT("Space already occupied");
        case EPlacement::TooFar: return INVTEXT("Move closer");
        case EPlacement::Shortage: return INVTEXT("Insufficient materials");
        case EPlacement::Stale: return INVTEXT("The site changed. Check the preview again");
        case EPlacement::Uneven: return INVTEXT("Check ground height");
        case EPlacement::NoChange: return INVTEXT("Already built");
        case EPlacement::Overload: return INVTEXT("Add support to distribute the load");
        case EPlacement::Limit: return INVTEXT("Try a shorter drag");
        case EPlacement::NeedOpening: return INVTEXT("Add a stair opening first");
        case EPlacement::Clearance: return INVTEXT("Leave room for the stairs");
        case EPlacement::Invalid: return INVTEXT("Choose a valid face");
        default: return PlacementMessage(Result);
        }
    }
}

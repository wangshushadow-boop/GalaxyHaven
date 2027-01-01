#include "UI/Building/GHBuildText.h"
#include "Inventory/GHInventoryComponent.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"

namespace GH::Building::BuildText
{
    bool English()
    {
        return FInternationalization::Get().GetCurrentLanguage()->GetTwoLetterISOLanguageName() == TEXT("en");
    }

    FString String(const TCHAR* Chinese, const TCHAR* EnglishText)
    {
        return English() ? EnglishText : Chinese;
    }

    FText Label(const TCHAR* Chinese, const TCHAR* EnglishText)
    {
        return FText::FromString(String(Chinese,EnglishText));
    }

    FString Tilt(double Degrees)
    {
        return String(TEXT("倾角 "),TEXT("Tilt ")) + FString::Printf(TEXT("%.1f°"),Degrees);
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
        static_assert(UE_ARRAY_COUNT(Names) == Inventory::BaseResourceCount);
        return English() && Index >= 0 && Index < Inventory::BaseResourceCount ? Names[Index] : Inventory::MaterialName(Index);
    }

    FString Quote(const FConstructionCost& Cost, double UsedCm, const FGHInventorySnapshot* Bag)
    {
        if (!Cost.HasCharge()) return String(TEXT("无需建材"),TEXT("No materials required"));
        FString Text;
        double StockCm = 0.;
        for (uint8 M=1; M<=Stock::MaterialCount; ++M)
            for (const auto& Def : Module::Catalog())
            {
                const int32 Index = Stock::Index(M,Def.Shape);
                const int32 Count = Index == INDEX_NONE ? 0 : Cost.Required(Index);
                if (!Count) continue;
                StockCm += Module::StockCm(Def.Shape) * Count;
                if (!Text.IsEmpty()) Text += TEXT("   ");
                Text += FString::Printf(TEXT("%s %s ×%d"),*Material(M).ToString(),*Shape(Def).ToString(),Count);
                if (Bag && Bag->StockCount(M,Def.Shape) < Count)
                    Text += String(TEXT(" (缺料)"),TEXT(" (short)"));
            }
        for (int32 I=0; I<int32(Cost.Returns.size()); ++I)
        {
            if (!Cost.Returns[I]) continue;
            if (!Text.IsEmpty()) Text += TEXT("   ");
            Text += String(TEXT("返还 "),TEXT("Refund ")) + FString::Printf(TEXT("%s × %g"),
                Ingredient(I),double(Cost.Returns[I])/Stock::UnitsPerItem);
        }
        if (StockCm-UsedCm >= .001)
            Text += FText::Format(Label(TEXT("   损耗 {0} cm"),TEXT("   Offcuts {0} cm")),StockCm-UsedCm).ToString();
        return Text;
    }

    FText Reason(EPlacement Result, EGHBuildAction Action)
    {
        using A = EGHBuildAction;
        if (Result == EPlacement::Ready)
        {
            switch (Action)
            {
            case A::Blueprint: return Label(TEXT("已放置组合"), TEXT("Design placed"));
            case A::Block: return Label(TEXT("编辑完成"), TEXT("Edit complete"));
            case A::Dismantle: return Label(TEXT("已拆除"), TEXT("Dismantled"));
            case A::Clear: return Label(TEXT("已清理残件"), TEXT("Debris cleared"));
            case A::StrikeJoint: return Label(TEXT("已命中接头"), TEXT("Joint hit"));
            case A::Shorten: return Label(TEXT("已截短"), TEXT("Trimmed"));
            case A::Blast: return Label(TEXT("已爆破"), TEXT("Detonated"));
            case A::Winch: return Label(TEXT("已固定挂点"), TEXT("Anchor attached"));
            case A::Reel: return Label(TEXT("已切换收绳状态"), TEXT("Reeling toggled"));
            case A::Release: return Label(TEXT("已解除绞盘"), TEXT("Winch released"));
            default: return Label(TEXT("已放置"), TEXT("Placed"));
            }
        }
        if (Result == EPlacement::NoChange && Action == A::Blueprint)
            return Label(TEXT("组合已完全重合，无需重复放置"), TEXT("This design is already in place"));
        if (Result == EPlacement::Shortage && (Action == A::Dismantle || Action == A::Clear))
            return Label(TEXT("原料背包空间不足"), TEXT("No space for returned materials"));
        if (!English()) return PlacementMessage(Result);
        switch (Result)
        {
        case EPlacement::BrokenJoint: return INVTEXT("Joint already broken");
        case EPlacement::NeedPost: return INVTEXT("Aim at a piece with a joint");
        case EPlacement::NeedFloor: return INVTEXT("Aim at level ground or a solid surface");
        case EPlacement::NeedSupport: return INVTEXT("Add support under the new piece");
        case EPlacement::Miss: return INVTEXT("Aim at a visible surface");
        case EPlacement::Obstructed: return INVTEXT("Move to a position with a clear line of sight");
        case EPlacement::PlanetRestricted: return INVTEXT("Private construction is unavailable on public planets");
        case EPlacement::BuildDenied: return INVTEXT("You need permission to build on this home planet");
        case EPlacement::DismantleDenied: return INVTEXT("You need permission to modify or dismantle structures here");
        case EPlacement::ActionLocked: return INVTEXT("Finish your current action or dismount before building");
        case EPlacement::ProtectedZone: return INVTEXT("Build outside the spaceport protection zone");
        case EPlacement::BurntDebris: return INVTEXT("The winch cannot attach to burnt debris");
        case EPlacement::MillInUse: return INVTEXT("Collect the work order before modifying its support");
        case EPlacement::Conflict: return INVTEXT("The site changed. Check the conflicting pieces");
        case EPlacement::Cooldown: return INVTEXT("Wait before firing again");
        case EPlacement::Occupied: return INVTEXT("Occupied. Shift one grid step or select another face");
        case EPlacement::TooFar: return INVTEXT("Outside the build area");
        case EPlacement::Shortage: return INVTEXT("Insufficient materials");
        case EPlacement::Stale: return INVTEXT("The site changed. Check the preview again");
        case EPlacement::Pending: return INVTEXT("The build area is loading. Try again shortly.");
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

#include "UI/Building/GHBuildText.h"
#include "Building/GHBuildRequest.h"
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

    FText Reason(EPlacement Result)
    {
        switch (Result)
        {
        case EPlacement::Ready: return Label(TEXT("已建造"), TEXT("Built"));
        case EPlacement::NoChange: return Label(TEXT("没有需要修改的方材"), TEXT("Already built"));
        case EPlacement::MillInUse: return Label(TEXT("锯木厂工单尚未领取，暂时无法修改支撑"), TEXT("Finish the mill order before changing its support"));
        case EPlacement::Conflict: return Label(TEXT("现场已改变，请检查冲突构件"), TEXT("The site changed. Check the conflicting pieces"));
        case EPlacement::Limit: return Label(TEXT("组合或批量数量超过上限"), TEXT("Try a shorter drag"));
        case EPlacement::Miss: return Label(TEXT("请瞄准地表或已有构件"), TEXT("Aim at a visible surface"));
        case EPlacement::TooFar: return Label(TEXT("超出施工范围，请调整位置"), TEXT("Outside the build area"));
        case EPlacement::Blocked: return Label(TEXT("视线被挡住了"), TEXT("Clear the obstruction"));
        case EPlacement::Denied: return Label(TEXT("当前动作无法施工，请先停止动作或下车"), TEXT("Stop the current action or dismount before building"));
        case EPlacement::Protected: return Label(TEXT("请在星港保护区外建造"), TEXT("Build outside the port protection zone"));
        case EPlacement::Burning: return Label(TEXT("燃烧中的残件不能挂绞盘"), TEXT("Burning debris cannot take a winch"));
        case EPlacement::NeedFloor: return Label(TEXT("请选择有效接面"), TEXT("Aim at level ground or a solid surface"));
        case EPlacement::NeedSupport: return Label(TEXT("缺少可承重的支点"), TEXT("Add support under the new piece"));
        case EPlacement::Buried: return Label(TEXT("方材完全埋入地形，请调整位置"), TEXT("Piece is completely buried in terrain"));
        case EPlacement::Occupied: return Label(TEXT("位置已被玩家或物体占用"), TEXT("Occupied. Shift one grid step or select another face"));
        case EPlacement::Overload: return Label(TEXT("超出承重上限，请增加支撑"), TEXT("Load limit exceeded. Add more support."));
        case EPlacement::Shortage: return Label(TEXT("随身建材仓库存不足"), TEXT("Insufficient materials"));
        case EPlacement::Undamaged: return Label(TEXT("方材完好，无需修复"), TEXT("No repair needed"));
        case EPlacement::Cooldown: return Label(TEXT("请稍后再试射"), TEXT("Wait before firing again"));
        case EPlacement::NeedPost: return Label(TEXT("请瞄准固定方材的连接处"), TEXT("Aim at a piece with a joint"));
        case EPlacement::BrokenJoint: return Label(TEXT("该接头已断开，请切换接头"), TEXT("Joint already broken"));
        case EPlacement::Stale: return Label(TEXT("现场已变化，请重新瞄准"), TEXT("The site changed. Check the preview again"));
        case EPlacement::Pending: return Label(TEXT("施工区域正在加载，请稍后再试"), TEXT("The build area is loading. Try again shortly."));
        default: return Label(TEXT("无效的建造请求"), TEXT("Choose a valid face"));
        }
    }

    FText Feedback(EGHBuildAction Action, EPlacement Result)
    {
        if (Result == EPlacement::NoChange && Action == EGHBuildAction::Blueprint)
            return Label(TEXT("组合已完全重合，无需重复放置"), TEXT("The assembly already matches"));
        if (Result == EPlacement::Shortage && (Action == EGHBuildAction::Dismantle || Action == EGHBuildAction::Clear))
            return Label(TEXT("原料背包空间不足"), TEXT("Not enough bag space for the refund"));
        if (Result != EPlacement::Ready) return Reason(Result);
        switch (Action)
        {
        case EGHBuildAction::Blueprint: return Label(TEXT("已放置组合"), TEXT("Assembly placed"));
        case EGHBuildAction::Block: return Label(TEXT("编辑完成"), TEXT("Edit complete"));
        case EGHBuildAction::Dismantle: return Label(TEXT("已拆除"), TEXT("Removed"));
        case EGHBuildAction::Clear: return Label(TEXT("已清理残件"), TEXT("Debris cleared"));
        case EGHBuildAction::StrikeJoint: return Label(TEXT("已命中接头"), TEXT("Joint hit"));
        case EGHBuildAction::Shorten: return Label(TEXT("已截短"), TEXT("Shortened"));
        case EGHBuildAction::Blast: return Label(TEXT("已爆破"), TEXT("Blasted"));
        case EGHBuildAction::Winch: return Label(TEXT("已固定挂点"), TEXT("Winch attached"));
        case EGHBuildAction::Reel: return Label(TEXT("已切换收绳状态"), TEXT("Reel toggled"));
        case EGHBuildAction::Release: return Label(TEXT("已解除绞盘"), TEXT("Winch released"));
        default: return Reason(Result);
        }
    }
}

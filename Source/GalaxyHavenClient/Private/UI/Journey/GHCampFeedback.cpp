#include "UI/Journey/GHCampWidgets.h"
#include "Abilities/GHSkillCatalog.h"
#include "Data/GHOfferCatalog.h"
#include "Resource/GHHarvest.h"
#include "Engine/World.h"
#include "Inventory/GHItemCatalog.h"
#include "UI/Inventory/GHFieldPack.h"
#include "Production/GHProductionPlans.h"

namespace GH::Camp
{
    using A = EGHAction;

    const TCHAR* ResultName(EGHResult Result, A Command)
    {
        switch (Result)
        {
        case EGHResult::Success: return TEXT("已完成");
        case EGHResult::Invalid:
            if (Command == A::Wear || Command == A::Remove) return TEXT("装备位置无效，请重新选择");
            return TEXT("操作无效");
        case EGHResult::Stale: return TEXT("状态已更新，请重新确认");
        case EGHResult::TooFar: return TEXT("请靠近对应站点并避开遮挡");
        case EGHResult::JournalLimit: return TEXT("本局日志剩余次数不足，无法保证委托结算");
        case EGHResult::InventoryLimit:
            if (Command == A::Accept) return TEXT("本局剩余库存操作次数不足，无法完成这份委托");
            return TEXT("本局可用库存操作次数不足");
        case EGHResult::DeliveryBlocked: return TEXT("请先移出材料，为工单成品或退料留出空间");
        case EGHResult::NoRoom:
            if (Command == A::StockCraft) return TEXT("随身建材仓已满");
            if (Command == A::Wear) return TEXT("换装后格位不足，请先整理背包");
            if (Command == A::Remove) return TEXT("卸下后格位不足，请先整理背包");
            if (Command == A::CraftRecipe) return TEXT("无法放入成品，请先腾出背包格位");
            return TEXT("请先整理背包或腾出空间");
        case EGHResult::Missing:
            if (Command == A::CraftRecipe || Command == A::StockCraft) return TEXT("制作材料不足");
            return Command == A::Hunt ? TEXT("当前训练兽配置不可用") : TEXT("缺少所需物品或技能");
        case EGHResult::Busy:
            if (Command == A::Hunt) return TEXT("当前目标仍在战斗，稍后再召唤");
            return TEXT("请先完成并领取现有工单");
        case EGHResult::NotReady:
            if (Command == A::Hunt) return TEXT("营地暂时无法召唤训练兽，请稍后再试");
            if (Command == A::Dash) return TEXT("请先在营地学习此技能");
            if (Command == A::Loot) return TEXT("暂无可领取的物资");
            return TEXT("尚未满足条件");
        case EGHResult::Depleted: return TEXT("资源已采完，等待刷新");
        case EGHResult::Funds: return TEXT("星币不足");
        case EGHResult::WalletLimit: return TEXT("本次入账会超出星币上限");
        case EGHResult::Already:
            if (Command == A::Learn) return TEXT("已学会此技能");
            if (Command == A::Hunt) return TEXT("目标已在场");
            if (Command == A::Accept) return TEXT("此委托已接取或已领赏");
            if (Command == A::CraftRecipe) return TEXT("已拥有这件装备");
            if (Command == A::Wear) return TEXT("已穿戴这件装备");
            if (Command == A::Remove) return TEXT("尚未穿戴这件装备");
            return TEXT("已拥有或已领取");
        case EGHResult::Cooldown: return TEXT("请等待冷却或当前动作结束");
        case EGHResult::Exhausted: return TEXT("体力不足");
        case EGHResult::NoTarget: return Command == A::Hunt ? TEXT("附近没有合适的空地") : TEXT("没有可攻击的目标");
        case EGHResult::NoFloor: return TEXT("请靠近有连续水平支撑面的平台，并确保能看到台面");
        case EGHResult::Blocked:
            if (Command == A::Wear || Command == A::Remove) return TEXT("当前无法换装，请先收弓、下车或结束动作");
            if (Command == A::Mount) return TEXT("收起工具和绞盘，站在平地上再试");
            if (Command == A::Dismount) return TEXT("请在平地上下车");
            if (Command == A::Guard || Command == A::MultiHit)
                return TEXT("请空手靠近训练兽，结束当前动作并避开遮挡");
            if (Command == A::Charge || Command == A::ReleaseCharge)
                return TEXT("请检查动作、距离和遮挡");
            return TEXT("当前无法执行该操作");
        default: return TEXT("操作无效");
        }
    }

    FText Label(A Command, const UGHJourney& Journal, int32 Id)
    {
        const auto* World = Journal.GetWorld();
        if (Command == A::Learn || Command == A::Dash)
        {
            const auto* Skill = Skills::Resolve(World, Id);
            if (!Skill) return INVTEXT("技能目录已更新");
            return FText::FromString((Command == A::Learn ? TEXT("学习") : TEXT("施放")) + Skill->Label);
        }
        if (Command == A::Accept || Command == A::Hunt || Command == A::TurnIn)
            return QuestAction(Command, Journal, Id);
        if (Id)
        {
            const auto* Entry = Offers::ResolveDefinition(Command, Id, World);
            if (!Entry) return INVTEXT("目录已更新");
            if (Command == A::CraftRecipe)
            {
                const auto* Product = Entry->EquipmentProduct();
                return Product ? FText::FromString(TEXT("制作") + Product->Label) : INVTEXT("装备目录已更新");
            }
            return FText::FromString(Command == A::BuildMill ? TEXT("建造") + Entry->Label : Entry->Label);
        }
        for (const auto& Source : Resource::CampSources)
            if (Source.Action == Command && Pack::MaterialEntries().IsValidIndex(Source.Item))
                return FText::Format(INVTEXT("采{0} ×{1}"), Pack::Label(Pack::MaterialEntries()[Source.Item]), Source.Quantity(World));
        switch (Command)
        {
        case A::Open: return INVTEXT("连接服务站");
        case A::StockCraft: return INVTEXT("加工方材");
        case A::Collect: return INVTEXT("领取工单");
        case A::Wear: return INVTEXT("穿戴");
        case A::Remove: return INVTEXT("卸下");
        case A::Guard: return INVTEXT("举盾");
        case A::MultiHit: return INVTEXT("双段攻击");
        case A::Loot:
            if (Journal.State().Loot.MarketId) return INVTEXT("领取市场货物");
            return Journal.State().Loot.HomeId.IsEmpty() ? INVTEXT("领取战利品") : INVTEXT("取回家园物资");
        case A::Charge: return INVTEXT("蓄力");
        case A::ReleaseCharge: return INVTEXT("近战出手");
        case A::CancelCharge: return INVTEXT("取消蓄力");
        case A::Mount: return INVTEXT("骑乘");
        case A::Dismount: return INVTEXT("下车");
        default: return FText::GetEmpty();
        }
    }

    FText ReplyText(const UGHJourney& Journal)
    {
        const auto& Reply = Journal.Last();
        const auto& Request = Journal.LastRequest();
        if (Request.Id > Reply.Id) return FText::Format(INVTEXT("{0}    ·    等待确认"),Label(Request.Action,Journal,Request.DefinitionId));
        if (!Reply.Id) return INVTEXT("请靠近公共服务站进行交易和交单");
        const bool bWork = Reply.Action == A::StartRecipe || Reply.Action == A::Collect;
        const auto Message = bWork && Reply.Result != EGHResult::Success ?
            Interaction::Failure(Production::WorkVerb(Reply.Action), Reply.Result) :
            FText::FromString(ResultName(Reply.Result, Reply.Action));
        return FText::Format(INVTEXT("{0}    ·    {1}"), Label(Reply.Action, Journal, Reply.DefinitionId), Message);
    }

    bool ShowActionFailure(A Command)
    {
        switch (Command)
        {
        case A::Dash: case A::Charge: case A::ReleaseCharge: case A::CancelCharge:
        case A::Mount: case A::Dismount: case A::Guard: case A::MultiHit: return true;
        default: return false;
        }
    }
}

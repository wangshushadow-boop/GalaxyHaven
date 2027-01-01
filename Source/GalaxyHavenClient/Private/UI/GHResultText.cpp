#include "UI/GHResultText.h"

namespace GH::UI
{
    using A = EGHAction;
    using R = EGHResult;

    static const TCHAR* DefaultText(R Result)
    {
        switch (Result)
        {
        case R::Success: return TEXT("已完成");
        case R::Stale: return TEXT("状态已更新，请重新确认");
        case R::TooFar: return TEXT("请靠近目标并避开遮挡");
        case R::JournalLimit: return TEXT("本局日志剩余次数不足，无法保证委托结算");
        case R::InventoryLimit: return TEXT("本局可用库存操作次数不足");
        case R::DeliveryBlocked: return TEXT("请先移出材料，为工单成品或退料留出空间");
        case R::NoRoom: return TEXT("请先整理背包或腾出空间");
        case R::Missing: return TEXT("缺少所需物品或材料");
        case R::Busy: return TEXT("请先完成并领取现有工单");
        case R::NotReady: return TEXT("目标暂不可用，请稍后再试");
        case R::Depleted: return TEXT("资源已采完，等待刷新");
        case R::Funds: return TEXT("星币不足");
        case R::WalletLimit: return TEXT("本次入账会超出星币上限");
        case R::Already: return TEXT("已拥有或已领取");
        case R::Cooldown: return TEXT("请等待冷却或当前动作结束");
        case R::Exhausted: return TEXT("体力不足");
        case R::NoTarget: return TEXT("没有可攻击的目标");
        case R::NoFloor: return TEXT("请靠近有连续水平支撑面的平台，并确保能看到台面");
        case R::Blocked: return TEXT("当前无法执行该操作");
        default: return TEXT("操作无效");
        }
    }

    FText ResultText(R Result) { return FText::FromString(DefaultText(Result)); }

    FText ResultText(R Result, A Action)
    {
        switch (Result)
        {
        case R::TooFar: return INVTEXT("请靠近对应站点并避开遮挡");
        case R::InventoryLimit:
            if (Action == A::Accept) return INVTEXT("本局剩余库存操作次数不足，无法完成这份委托");
            break;
        case R::NoRoom:
            if (Action == A::StockCraft) return INVTEXT("随身建材仓已满");
            if (Action == A::Wear) return INVTEXT("换装后格位不足，请先整理背包");
            if (Action == A::Remove) return INVTEXT("卸下后格位不足，请先整理背包");
            if (Action == A::CraftRecipe) return INVTEXT("无法放入成品，请先腾出背包格位");
            break;
        case R::Missing:
            if (Action == A::CraftRecipe || Action == A::StockCraft) return INVTEXT("制作材料不足");
            return Action == A::Hunt ? INVTEXT("当前训练兽配置不可用") : INVTEXT("缺少所需物品或技能");
        case R::Busy:
            if (Action == A::Hunt) return INVTEXT("当前目标仍在战斗，稍后再召唤");
            break;
        case R::NotReady:
            if (Action == A::Hunt) return INVTEXT("营地暂时无法召唤训练兽，请稍后再试");
            if (Action == A::Dash) return INVTEXT("请先在营地学习此技能");
            if (Action == A::Loot) return INVTEXT("暂无可领取的物资");
            return INVTEXT("尚未满足条件");
        case R::Already:
            if (Action == A::Learn) return INVTEXT("已学会此技能");
            if (Action == A::Hunt) return INVTEXT("目标已在场");
            if (Action == A::Accept) return INVTEXT("此委托已接取或已领赏");
            if (Action == A::CraftRecipe) return INVTEXT("已拥有这件装备");
            if (Action == A::Wear) return INVTEXT("已穿戴这件装备");
            if (Action == A::Remove) return INVTEXT("尚未穿戴这件装备");
            break;
        case R::NoTarget:
            if (Action == A::Hunt) return INVTEXT("附近没有合适的空地");
            break;
        case R::Blocked:
            if (Action == A::Wear || Action == A::Remove) return INVTEXT("当前无法换装，请先收弓、下车或结束动作");
            if (Action == A::Mount) return INVTEXT("收起工具和绞盘，站在平地上再试");
            if (Action == A::Dismount) return INVTEXT("请在平地上下车");
            if (Action == A::Guard || Action == A::MultiHit)
                return INVTEXT("请空手靠近训练兽，结束当前动作并避开遮挡");
            if (Action == A::Charge || Action == A::ReleaseCharge) return INVTEXT("请检查动作、距离和遮挡");
            break;
        case R::Invalid:
            if (Action == A::Wear || Action == A::Remove) return INVTEXT("装备位置无效，请重新选择");
            break;
        default: break;
        }
        return FText::FromString(DefaultText(Result));
    }

    FText ResultText(GH::Interaction::EVerb Verb, R Result)
    {
        using GH::Interaction::EVerb;
        if (Result == R::Success) return FText::GetEmpty();
        if (Result == R::NoTarget)
        {
            if (Verb == EVerb::PickUp) return INVTEXT("附近没有可拾取的物品");
            if (Verb == EVerb::OpenChest) return INVTEXT("请先建造私人箱子");
            return INVTEXT("请先连接营地");
        }
        if (Result == R::Already) return Verb == EVerb::OpenChest ? INVTEXT("已有私人箱子") : INVTEXT("已拥有这件物品");
        return FText::FromString(DefaultText(Result));
    }

    FText MoveText(R Result)
    {
        switch (Result)
        {
        case R::Blocked: return INVTEXT("当前动作无法换装，请稍后再试");
        case R::Stale: return INVTEXT("格位已变化，请重新选择物品");
        case R::NoRoom: return INVTEXT("背包空间不足，请先整理或存放物品");
        case R::Invalid: return INVTEXT("目标格位不可用，请重新选择");
        default: return FText::FromString(DefaultText(Result));
        }
    }
}

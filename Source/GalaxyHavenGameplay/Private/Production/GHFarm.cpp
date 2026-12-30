#include "Production/GHFarm.h"
#include "Production/GHFarmRules.h"
#include "Data/GHBusinessDefaults.h"
#include "Economy/GHTradePlans.h"
#include "Inventory/GHInventoryComponent.h"

namespace GH::Farm
{
    static FCycle Crop() { return {GetDefault<UGHOfferTuning>()->FieldSeconds, 1, 4}; }
    static FCycle Feed() { return {GetDefault<UGHOfferTuning>()->PenSeconds, 2, 2}; }

    static TOptional<FStock> Stock(TArray<int32>& Chest, int32 Limit)
    {
        using namespace GH::Inventory;
        const auto Seed = MaterialIndex(TEXT("Seed")), Grain = MaterialIndex(TEXT("Grain")), Egg = MaterialIndex(TEXT("Egg"));
        if (Chest.Num() != MaterialCount() || !Chest.IsValidIndex(Seed) || !Chest.IsValidIndex(Grain) ||
            !Chest.IsValidIndex(Egg) || Chest[Seed] < 0 || Chest[Grain] < 0 || Chest[Egg] < 0 || Limit <= 0) return {};
        return FStock{Chest[Seed], Chest[Grain], Chest[Egg], Limit};
    }
}

bool FGHFarmState::Valid() const
{
    return (Empty() ? !ChangedAt && !bHired : ChangedAt > 0) && ChangedAt <= MAX_int64 - GH::Farm::MaxOffline &&
        GH::Farm::Valid(Field, ChangedAt) && GH::Farm::Valid(Pen, ChangedAt);
}

bool FGHFarmState::NeedsAdvance(int64 Now) const
{
    const auto Next = GH::Farm::NextDue(*this);
    return Next && Next <= Now;
}

void FGHFarmState::Checkpoint(int64 Now)
{
    if (Valid()) GH::Farm::Checkpoint(*this, Now);
}

bool FGHFarmState::Advance(FGHInventorySnapshot& Bag, int64 Now)
{
    using namespace GH::Farm;
    if (Empty() || !Valid() || Bag.Revision <= 0 || Bag.Revision >= GH::Inventory::LastRegularVersion) return false;
    const auto Store = Stock(Bag.Chest, Bag.MaterialLimit);
    if (!Store || !GH::Farm::Advance(*this, *Store, Crop(), Feed(), Now)) return false;
    ++Bag.Revision;
    return true;
}

FString FGHFarmState::Apply(EGHFarmAction Action, FGHInventorySnapshot& Bag, int64& Balance, int64 Now)
{
    using namespace GH::Farm;
    using A = EGHFarmAction;
    if (!Valid() || Now <= 0 || Now < ChangedAt || Now > MAX_int64 - MaxOffline || NeedsAdvance(Now) ||
        Bag.Revision <= 0 || Bag.Revision >= GH::Inventory::LastRegularVersion) return TEXT("请刷新农场状态后重试。");
    const auto Store = Stock(Bag.Chest, Bag.MaterialLimit);
    if (!Store) return TEXT("家园箱子或农场材料未就绪。");
    switch (Action)
    {
    case A::BuildField:
    case A::BuildPen:
    {
        const bool bField = Action == A::BuildField;
        auto& Site = bField ? Field : Pen;
        auto& Cost = Bag.Chest[bField ? GH::Inventory::Soil : GH::Inventory::Plank];
        if (Site.bBuilt) return TEXT("该设施已建成。");
        if (Cost < BuildCost) return TEXT("箱内建造材料不足。");
        Cost -= BuildCost;
        Site.bBuilt = true;
        break;
    }
    case A::Sow:
    case A::Feed:
        if (!(Action == A::Sow ? Begin(Field, Crop(), Store->Seeds, Store->Limit - Store->Grain, Now)
            : Begin(Pen, Feed(), Store->Grain, Store->Limit - Store->Eggs, Now)))
            return TEXT("需要空闲设施、足够原料及成品存放空间。");
        break;
    case A::Harvest:
    case A::CollectEggs:
        if (!Collect(Action == A::Harvest ? Field : Pen, Action == A::Harvest ? Store->Grain : Store->Eggs, Store->Limit))
            return TEXT("尚未成熟或箱内空间不足。");
        break;
    case A::Hire:
        if (Empty() || bHired) return TEXT("请先建造设施，同一家园只能雇一名农工。");
        if (HirePrice() <= 0 || GH::Economy::ApplyBalance(Balance, -HirePrice()) != EGHResult::Success)
            return TEXT("星币不足或雇佣报价无效。");
        bHired = true;
        break;
    case A::Dismiss:
        if (!bHired) return TEXT("没有已雇用的农工。");
        bHired = false;
        break;
    default: return TEXT("未知农场操作。");
    }
    ChangedAt = Now;
    if (bHired) GH::Farm::Advance(*this, *Store, Crop(), Feed(), Now);
    ++Bag.Revision;
    return {};
}

bool FGHFarmState::Recover(TArray<int32>& Chest) const
{
    if (!Valid()) return false;
    if (Empty()) return true;
    auto Next = Chest;
    const auto Store = GH::Farm::Stock(Next, MAX_int32);
    if (!Store || !GH::Farm::Recover(Field, Store->Seeds, Store->Grain) ||
        !GH::Farm::Recover(Pen, Store->Grain, Store->Eggs)) return false;
    Chest = MoveTemp(Next);
    return true;
}

int32 FGHFarmState::HirePrice()
{
    return GetDefault<UGHOfferTuning>()->FarmHirePrice;
}

FString FGHFarmState::Label(EGHFarmAction Action)
{
    using namespace GH::Farm;
    using A = EGHFarmAction;
    switch (Action)
    {
    case A::BuildField: return FString::Printf(TEXT("建农田 · 泥土 ×%d"), BuildCost);
    case A::BuildPen: return FString::Printf(TEXT("建养殖栏 · 木板 ×%d"), BuildCost);
    case A::Sow: return FString::Printf(TEXT("播种 · 谷种 ×%d · %d 秒"), Crop().Input, Crop().Seconds);
    case A::Harvest: return TEXT("收获谷物");
    case A::Feed: return FString::Printf(TEXT("喂鸡 · 谷物 ×%d · %d 秒"), Feed().Input, Feed().Seconds);
    case A::CollectEggs: return TEXT("收取鸡蛋");
    case A::Hire: return FString::Printf(TEXT("雇农工 · %d 星币"), HirePrice());
    case A::Dismiss: return TEXT("解雇农工");
    default: return {};
    }
}

FString FGHFarmState::Describe(int64 Now) const
{
    const auto Line = [this, Now](const FGHFarmBatch& Site, const TCHAR* Name, const TCHAR* Product) -> FString
    {
        if (!Site.bBuilt) return FString(Name) + TEXT(" · 未建造");
        FString Status;
        if (!Site.Due) Status = bHired ? TEXT("缺料或满仓") : TEXT("空闲");
        else if (Site.bReady) Status = FString::Printf(TEXT("%s ×%d 待入库"), Product, Site.Output);
        else Status = FString::Printf(TEXT("%s ×%d · 剩余 %lld 秒"), Product, Site.Output,
            Site.Due > Now ? Site.Due - Now : 0LL);
        return FString::Printf(TEXT("%s · %s · 已入库 %lld 批"), Name, *Status, Site.Settled);
    };
    return Line(Field, TEXT("农田"), TEXT("谷物")) + TEXT("\n") + Line(Pen, TEXT("养殖栏"), TEXT("鸡蛋")) +
        (bHired ? TEXT("\n农工 · 自动播收和饲养") : TEXT("\n农工 · 未雇佣"));
}

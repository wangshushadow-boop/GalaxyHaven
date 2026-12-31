#include "Production/GHFarm.h"
#include "Production/GHFarmRules.h"
#include "Data/GHBusinessDefaults.h"
#include "Economy/GHTradePlans.h"
#include "Inventory/GHInventoryComponent.h"

namespace GH::Farm
{
    constexpr int SeedsPerCrop = 1, GrainPerFeed = 2;
    static FCycle Crop() { return {FGHFarmTerms::Current().FieldSeconds, SeedsPerCrop, 4}; }
    static FCycle Feed() { return {FGHFarmTerms::Current().PenSeconds, GrainPerFeed, 2}; }

    // 开工和入库都在结算编号递增前记录。手动操作与离线补算共用同一处记账。
    static auto BatchLog(const FGHFarmBatch& Field, TArray<FGHFarmEvent>* Events)
    {
        return [&Field, Events](const FGHFarmBatch& Job, int64 At, int32 Input, int32 Output)
        {
            if (!Events) return;
            using A = EGHFarmAction;
            const auto Action = &Job == &Field ? (Input ? A::Sow : A::Harvest) : (Input ? A::Feed : A::CollectEggs);
            Events->Add(FGHFarmEvent{Action, At, Job.Settled + 1, Input, Output, 0});
        };
    }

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
    // 建造前已存入的材料同样有最早可用时间。
    if ((bHired && Empty()) || (bResumePending && !bHired)) return false;
    if (ChangedAt == 0)
    {
        if (!Empty() || MaterialLimit) return false;
    }
    else if (ChangedAt < 0 || MaterialLimit <= 0) return false;
    return ChangedAt <= MAX_int64 - GH::Farm::MaxOffline && GH::Farm::Valid(Field, ChangedAt) &&
        GH::Farm::Valid(Pen, ChangedAt);
}

bool FGHFarmState::NeedsAdvance(int64 Now) const
{
    const auto Next = GH::Farm::NextDue(*this);
    return Next && Next <= Now;
}

void FGHFarmState::Checkpoint(int64 Now, int32 Limit)
{
    if (Valid()) GH::Farm::Checkpoint(*this, Now, Limit);
}

bool FGHFarmState::Advance(FGHInventorySnapshot& Bag, int64 Now, TArray<FGHFarmEvent>* Events)
{
    using namespace GH::Farm;
    if (Empty() || !Valid()) return false;
    const auto Store = Stock(Bag.Chest, Bag.MaterialLimit);
    return Store && GH::Farm::Advance(*this, *Store, Crop(), Feed(), Now, BatchLog(Field, Events));
}

FString FGHFarmState::Apply(EGHFarmAction Action, FGHInventorySnapshot& Bag, int64& Balance, int64 Now,
    TArray<FGHFarmEvent>* Events)
{
    using namespace GH::Farm;
    using A = EGHFarmAction;
    if (Action > A::Dismiss) return TEXT("未知农场操作。");
    if (!Valid() || Now <= 0 || Now < ChangedAt || Now > MAX_int64 - MaxOffline ||
        Bag.Revision <= 0 || Bag.Revision >= GH::Inventory::LastRegularVersion) return TEXT("请刷新农场状态后重试。");
    const auto Store = Stock(Bag.Chest, Bag.MaterialLimit);
    if (!Store) return TEXT("家园箱子或农场材料未就绪。");
    const auto Note = BatchLog(Field, Events);
    if (NeedsAdvance(Now)) GH::Farm::Advance(*this, *Store, Crop(), Feed(), Now, Note);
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
        if (Events) Events->Add(FGHFarmEvent{Action, Now, 0, BuildCost, 0, 0});
        break;
    }
    case A::Sow:
    case A::Feed:
        if (!(Action == A::Sow ? Begin(Field, Crop(), Store->Seeds, Store->Limit - Store->Grain, Now, Note)
            : Begin(Pen, Feed(), Store->Grain, Store->Limit - Store->Eggs, Now, Note)))
            return TEXT("需要空闲设施、足够原料及成品存放空间。");
        break;
    case A::Harvest:
    case A::CollectEggs:
        if (!Collect(Action == A::Harvest ? Field : Pen, Action == A::Harvest ? Store->Grain : Store->Eggs,
            Store->Limit, Now, Note))
            return TEXT("尚未成熟或箱内空间不足。");
        break;
    case A::Hire:
    {
        if (Empty() || bHired) return TEXT("请先建造设施，同一家园只能雇一名农工。");
        const int32 Price = FGHFarmTerms::Current().HirePrice;
        if (Price <= 0 || GH::Economy::ApplyBalance(Balance, -Price) != EGHResult::Success)
            return TEXT("星币不足或雇佣报价无效。");
        bHired = true;
        if (Events) Events->Add(FGHFarmEvent{Action, Now, 0, 0, 0, Price});
        break;
    }
    case A::Dismiss:
        if (!bHired) return TEXT("没有已雇用的农工。");
        bHired = false;
        if (Events) Events->Add(FGHFarmEvent{Action, Now, 0, 0, 0, 0});
        break;
    default: return TEXT("未知农场操作。");
    }
    MaterialLimit = Store->Limit;
    ChangedAt = Now;
    if (bHired) GH::Farm::Advance(*this, *Store, Crop(), Feed(), Now, Note);
    ++Bag.Revision;
    return {};
}

bool FGHFarmState::Recover(TArray<int32>& Chest, int64 Until, int64 RecoveredAt, TArray<FGHFarmEvent>* Events) const
{
    using namespace GH::Farm;
    using A = EGHFarmAction;
    // 产权已确认封存。回拨后实际领取时间可早于生产截止时间。
    if (!Valid() || Until < 0 || (Events && RecoveredAt <= 0)) return false;
    if (Empty()) return true;
    auto Next = Chest;
    const auto Store = Stock(Next, MaterialLimit);
    if (!Store) return false;
    auto Farm = *this;
    // 到期时间不含在可生产区间内。清单与实际回收均按原星上限试算。
    if (Until > 0) GH::Farm::Advance(Farm, *Store, Crop(), Feed(), Until - 1, BatchLog(Farm.Field, Events));
    if (!GH::Farm::Recover(Farm.Field, Store->Seeds, Store->Grain) ||
        !GH::Farm::Recover(Farm.Pen, Store->Grain, Store->Eggs)) return false;
    const auto Return = [&](const FGHFarmBatch& Job, A Mature, A Refund)
    {
        if (Events && Job.Due) Events->Add(FGHFarmEvent{Job.bReady ? Mature : Refund, RecoveredAt,
            Job.Settled + 1, 0, Job.bReady ? Job.Output : Job.Input, 0});
    };
    Return(Farm.Field, A::Harvest, A::ReturnSeed);
    Return(Farm.Pen, A::CollectEggs, A::ReturnFeed);
    Chest = MoveTemp(Next);
    return true;
}

FGHFarmTerms FGHFarmTerms::Current()
{
    const auto* Tuning = GetDefault<UGHOfferTuning>();
    return {Tuning->FieldSeconds, Tuning->PenSeconds, Tuning->FarmHirePrice};
}

FString FGHFarmTerms::Label(EGHFarmAction Action) const
{
    using namespace GH::Farm;
    using A = EGHFarmAction;
    switch (Action)
    {
    case A::BuildField: return FString::Printf(TEXT("建农田 · 泥土 ×%d"), BuildCost);
    case A::BuildPen: return FString::Printf(TEXT("建养殖栏 · 木板 ×%d"), BuildCost);
    case A::Sow: return FString::Printf(TEXT("播种 · 谷种 ×%d · %d 秒"), SeedsPerCrop, FieldSeconds);
    case A::Harvest: return TEXT("收获谷物");
    case A::Feed: return FString::Printf(TEXT("喂鸡 · 谷物 ×%d · %d 秒"), GrainPerFeed, PenSeconds);
    case A::CollectEggs: return TEXT("收取鸡蛋");
    case A::Hire: return FString::Printf(TEXT("雇农工 · %d 星币"), HirePrice);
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

#include "Inventory/GHInventoryComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHConstruction.h"
#include "Building/GHConstructionInternal.h"
#include "Building/GHBlueprintTypes.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"
#include "Building/GHPartShape.h"
#include "Building/GHStockSelection.h"
#include "Misc/AutomationTest.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockTest, "GalaxyHaven.Server.Stock",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStockTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Inventory;
    namespace S = GH::Stock;
    auto Make = [](int32 WoodCount)
    {
        FGHInventorySnapshot State;
        State.Revision = 1;
        FAmounts Initial{};
        Initial[Wood] = WoodCount;
        State.Stock.Init(0,S::SlotCount);
        State.Fractions.Init(0, GH::Inventory::MaterialCount());
        State.Layout.Initialize(Initial);
        return State;
    };
    auto Full = Make(GH::Defaults::WoodLimit);
    TestTrue(TEXT("默认容量可以批量加工最长方材"), Full.QuoteStockCraft(1,EGHShape::Rod4,2, {}).Maximum >= 2 &&
        Full.PlanStockCraft(1,EGHShape::Rod4,2) == EChange::Success && Full.Quantity(Wood) == Full.WoodLimit - 40);
    auto State = Make(20);
    auto Same = [&](const FGHInventorySnapshot& Previous)
    {
        return State.Stock == Previous.Stock && State.Fractions == Previous.Fractions &&
            State.Revision == Previous.Revision && State.Layout.NextInstance == Previous.Layout.NextInstance &&
            State.Layout.Version == Previous.Layout.Version && State.Layout.Slots == Previous.Layout.Slots;
    };

    const int32 Rod = S::Index(1,EGHShape::Rod4);
    const int32 Short = S::Index(1,EGHShape::Rod2);
    FAmounts Recipe{};
    for (uint8 Item = 1; Item <= S::MaterialCount; ++Item)
        for (const auto& D : Module::Catalog())
            TestTrue(TEXT("所有材质和四档长度均可报价"),S::GetIngredients(Item,D.Shape,Recipe));
    TestTrue(TEXT("合金按体积扣两种原料"),S::GetIngredients(9, EGHShape::Rod1,Recipe) &&
        Recipe[Metal] == 5 && Recipe[IronOre] == 5);
    TestTrue(TEXT("无效组合拒绝"),!S::GetIngredients(0,EGHShape::Cube,Recipe) &&
        !S::GetIngredients(1,EGHShape::None,Recipe));
    auto Old = State;
    const auto Unsynced = FGHInventorySnapshot{}.QuoteStockCraft(1,EGHShape::Rod4,2, {});
    TestTrue(TEXT("库存未同步时仍可预览用料"), Unsynced.Status == EChange::Invalid &&
        Unsynced.Maximum == 0 && Unsynced.Cost[Wood] == 40);
    for (const int32 Count : {0, -1, MAX_int32})
        TestTrue(TEXT("非法批量不报价也不扣料"), State.QuoteStockCraft(1,EGHShape::Rod4,Count, {}).Status == EChange::Invalid &&
            State.PlanStockCraft(1,EGHShape::Rod4,Count) == EChange::Invalid && Same(Old));
    const auto Largest = State.QuoteStockCraft(1,EGHShape::Rod4,S::Capacity, {});
    TestTrue(TEXT("缺料时保留整批用料和可做上限"), Largest.Status == EChange::Insufficient &&
        Largest.Maximum == 1 && Largest.Cost[Wood] == S::Capacity * 20 && Same(Old));
    TestTrue(TEXT("批次越界不部分加工"), State.PlanStockCraft(1,EGHShape::Rod4,2) == EChange::Insufficient && Same(Old));
    TestTrue(TEXT("按包裹规格拾取，不借用原料或背包格"),State.StockPickupQuantity(Rod,4) == 4 &&
        !State.StockPickupQuantity(INDEX_NONE,4) && !State.StockPickupQuantity(Rod,0) && Same(Old));
    State.Stock[Rod] = S::Capacity-1;
    Old = State;
    TestTrue(TEXT("只能拾取能装下的同规格方材，其他规格独立计量"),
        State.StockPickupQuantity(Rod,4) == 1 && State.StockPickupQuantity(Short,4) == 4 && Same(Old));
    State.Stock[Rod] = S::Capacity;
    Old = State;
    TestTrue(TEXT("满仓不拾取该规格包裹"),!State.StockPickupQuantity(Rod,1) && Same(Old));
    const auto Blocked = State.QuoteStockCraft(1,EGHShape::Rod4,2, {});
    TestTrue(TEXT("仓满且缺料时先报仓满，仍显示用料"), Blocked.Status == EChange::NoCapacity &&
        Blocked.Maximum == 0 && Blocked.Cost[Wood] == 40 && Same(Old));
    TestTrue(TEXT("仓满不扣料"), State.PlanStockCraft(1,EGHShape::Rod4,2) == EChange::NoCapacity && Same(Old));
    State = Make(0);
    TestTrue(TEXT("已同步的空包可报价但缺料"), State.Layout.Materials() == FAmounts{} &&
        State.QuoteStockCraft(1,EGHShape::Rod4,1, {}).Status == EChange::Insufficient);
    FAmounts Materials{};
    Materials[Metal] = 15;
    Materials[IronOre] = 14;
    if (!TestTrue(TEXT("备齐合金原料"), State.PlanMaterials(Materials) == EChange::Success)) return false;
    Old = State;
    const auto Alloy = State.QuoteStockCraft(9,EGHShape::Rod1,2, {});
    TestTrue(TEXT("合金按较少的原料限量，报价不动库存"), Alloy.Status == EChange::Success &&
        Alloy.Maximum == 2 && Alloy.Cost[Metal] == 10 && Alloy.Cost[IronOre] == 10 && Same(Old));
    TestTrue(TEXT("任一原料差一份，整批不扣"), State.PlanStockCraft(9,EGHShape::Rod1,3) == EChange::Insufficient && Same(Old));
    TestTrue(TEXT("两种用料与报价一致，只提交一次"), State.PlanStockCraft(9,EGHShape::Rod1,2) == EChange::Success &&
        State.Quantity(Metal) == 5 && State.Quantity(IronOre) == 4 && State.StockCount(9,EGHShape::Rod1) == 2 &&
        State.Revision == Old.Revision + 1 && State.Layout.Version == Old.Layout.Version + 1);
    Old = State;
    TestTrue(TEXT("库存变化后重新报价，旧报价不能再扣"), State.PlanStockCraft(9,EGHShape::Rod1,2) == EChange::Insufficient && Same(Old));
    State = Make(20);
    TArray<int32> Payout;
    Payout.Init(0, GH::Inventory::MaterialCount());
    Payout[Wood] = State.WoodLimit;
    FGHInventoryReservation Pending;
    Pending.Orders.AddDefaulted_GetRef().Delivery = Payout;
    for (bool bLayout : {false, true})
    {
        State = Make(20);
        auto& Version = bLayout ? State.Layout.Version : State.Revision;
        Version = LastRegularVersion - 1;
        Old = State;
        const auto Partial = State.QuoteStockCraft(1, EGHShape::Cube, 1, Pending);
        const auto Whole = State.QuoteStockCraft(1, EGHShape::Cube, 20, Pending);
        TestTrue(TEXT("最后一次普通写入只有整堆加工才能保留工单交付"),
            Partial.Status == EChange::DeliveryBlocked && Partial.Maximum == 20 &&
            Whole.Status == EChange::Success && Whole.Maximum == 20 && Same(Old));
        FGHInventoryReservation Gathering;
        Gathering.Gather[Stone] = 1;
        const auto Reserved = State.QuoteStockCraft(1, EGHShape::Cube, 20, Gathering);
        TestTrue(TEXT("加工不可占用采集预留，费用仍可见"),
            Reserved.Status == EChange::Exhausted && !Reserved.Maximum && Reserved.Cost[Wood] == 20 && Same(Old));
        // 报价必须和提交时的候选库存一致，包括刚好跨入交付检查范围的那一次写入。
        Payout[Wood] = 1;
        constexpr int32 Cells = GH::Pack::Cells + GH::Pack::MaxBonusCells;
        Version = LastRegularVersion - Cells - 2;
        TestFalse(TEXT("余量充足时无需复制库存试算"), Pending.NeedsCheckAfterWrite(State));
        ++Version;
        TestTrue(TEXT("本次加工将跨入交付检查范围"), Pending.NeedsCheckAfterWrite(State));
        for (int32 Left : {1, Cells, Cells + 1, Cells + 2})
        for (bool bHasId : {false, true})
        {
            Version = LastRegularVersion - Left;
            State.Layout.NextInstance = bHasId ? MAX_uint64 - 1 : MAX_uint64;
            Old = State;
            for (int32 Count : {19, 20})
            {
                const auto Quote = State.QuoteStockCraft(1, EGHShape::Cube, Count, Pending);
                auto Next = State;
                const auto Expected = Count == 20 && !bHasId ? EChange::DeliveryBlocked : EChange::Success;
                TestTrue(TEXT("原料耗尽时为交付保留实例，报价与提交一致且不改原库存"),
                    Next.PlanStockCraft(1, EGHShape::Cube, Count) == EChange::Success && Pending.Check(Next) == Expected &&
                    Quote.Status == Expected && Quote.Maximum == (bHasId ? 20 : 19) && Quote.Cost[Wood] == Count && Same(Old));
            }
        }
        Payout[Wood] = State.WoodLimit;
        Version = LastRegularVersion;
        Old = State;
        const auto Exhausted = State.QuoteStockCraft(1, EGHShape::Cube, 1, {});
        TestTrue(TEXT("次数用完后报价和执行都拒绝"),
            Exhausted.Status == EChange::Exhausted && !Exhausted.Maximum &&
            State.PlanStockCraft(1, EGHShape::Cube, 1) == EChange::Exhausted && Same(Old));
    }
    State = Make(19);
    Old = State;
    TestTrue(TEXT("少一份不扣料"), State.PlanStockCraft(1,EGHShape::Rod4,1) == EChange::Insufficient && Same(Old));
    State = Make(20);
    Old = State;
    if (!TestTrue(TEXT("木材拆堆只推进布局版本"), State.MoveSlot(0,State.Layout.FreeSlot(),7,State.Layout.Version) == EChange::Success &&
        State.Revision == Old.Revision && State.Layout.Version == Old.Layout.Version+1)) return false;
    TestTrue(TEXT("跨堆报价并批量加工"),State.QuoteStockCraft(1,EGHShape::Rod2,2, {}).Maximum == 2 &&
        State.PlanStockCraft(1,EGHShape::Rod2,2) == EChange::Success &&
        State.Quantity(Wood) == 0 && State.Stock[Short] == 2);
    State = Make(20);
    TestTrue(TEXT("4 米毛坯只进入专用仓"),State.PlanStockCraft(1,EGHShape::Rod4,1) == EChange::Success &&
        State.Quantity(Wood) == 0 && State.Stock[Rod] == 1 && !State.Layout.Has(GH::Pack::EEntry::Stock));

    FPiece Beam;
    Beam.Kind = EPart::Module;
    Beam.Spec.Shape = EGHShape::Rod4;
    Beam.Spec.Material = 1;
    Beam.Spec.EndCm = 260.;
    FConstructionCost Pay;
    FGHStockPayment Payment;
    Old = State;
    TestTrue(TEXT("截成 2.6 米也要扣整根，背包版本不动"), Pay.AddPiece(Beam) &&
        Payment.Prepare(State,Pay) == EChange::Success && Same(Old) && Payment.Apply(State) &&
        !Payment.Apply(State) && State.Stock[Rod] == 0 && State.Layout.Version == Old.Layout.Version &&
        State.Layout.NextInstance == Old.Layout.NextInstance && State.Revision == Old.Revision+1);
    Old = State;
    TestTrue(TEXT("缺成品不扣原料"), Payment.Prepare(State,Pay) == EChange::Insufficient &&
        !Payment.Apply(State) && Same(Old));
    const auto Refund = [&](const FConstructionCost& Cost)
    {
        return Payment.Prepare(State,Cost) == EChange::Success && Payment.Apply(State);
    };
    Beam.Spec.EndCm = 200.;
    FConstructionCost Return;
    TestTrue(TEXT("再截至2米拆除仅返10份"), Return.Refund(Beam) && Refund(Return) &&
        State.Quantity(Wood) == 10 && State.Stock[Rod] == 0);
    Beam.Spec.EndCm = 270.;
    FConstructionCost Partial;
    TestTrue(TEXT("平截按实际长度累计半份"), Partial.Refund(Beam) && Refund(Partial) &&
        State.Quantity(Wood) == 23 && State.Fractions[Wood] == S::UnitsPerItem/2);
    TestTrue(TEXT("两笔小数进位"), Refund(Partial) &&
        State.Quantity(Wood) == 37 && State.Fractions[Wood] == 0);
    State.WoodLimit = 37;
    Old = State;
    TestTrue(TEXT("库存满时返料拒绝且不改状态"), Payment.Prepare(State,Partial) == EChange::NoCapacity &&
        !Payment.Apply(State) && Same(Old));
    Beam.Spec.EndCm = 5.;
    FConstructionCost Fraction;
    TestTrue(TEXT("不足一份只动余额"), Fraction.Refund(Beam) && Refund(Fraction) &&
        State.Revision == Old.Revision+1 && State.Layout.Version == Old.Layout.Version &&
        State.Layout.Slots == Old.Layout.Slots && State.Layout.NextInstance == Old.Layout.NextInstance &&
        State.Fractions[Wood] == S::UnitsPerItem/4);
    while (State.Layout.FreeSlot() != INDEX_NONE)
        if (!TestTrue(TEXT("拆分木材至满格"), State.MoveSlot(0,State.Layout.FreeSlot(),1,State.Layout.Version) == EChange::Success))
            return false;
    FConstructionCost Carry;
    Carry.Returns[Stone] = S::UnitsPerItem-1;
    if (!TestTrue(TEXT("满格仍可累计不足一份的返料"), Refund(Carry))) return false;
    Carry.Returns[Stone] = 1;
    Old = State;
    TestTrue(TEXT("满格进位失败，余数与各堆不变"), Payment.Prepare(State,Carry) == EChange::NoSlot &&
        !Payment.Apply(State) && Same(Old));
    if (!TestTrue(TEXT("整理腾位后重新试算"), State.Layout.Sort(State.Layout.Version) == EChange::Success &&
        Payment.Prepare(State,Carry) == EChange::Success)) return false;
    if (!TestTrue(TEXT("试算后拆堆"), State.MoveSlot(0,State.Layout.FreeSlot(),1,State.Layout.Version) == EChange::Success)) return false;
    Old = State;
    TestTrue(TEXT("只变布局也不能覆盖新堆"), !Payment.Apply(State) && Same(Old));
    TestTrue(TEXT("重新结算进位恰好一份，新堆只编号一次"), Refund(Carry) && State.Quantity(Stone) == 1 &&
        State.Fractions[Stone] == 0 && State.Layout.NextInstance == Old.Layout.NextInstance+1 &&
        State.Layout.Version == Old.Layout.Version+1 && State.Revision == Old.Revision+1);
    Beam.Spec.EndCm = 270.;
    Beam.Spec.Material = 8;
    FConstructionCost Mixed;
    TestTrue(TEXT("双原料回收"),Mixed.Refund(Beam) && Mixed.Returns[Stone] == 13500000 && Mixed.Returns[CopperOre] == 13500000);
    Beam.Spec.Material = 1;
    FConstructionCost Damaged;
    TestTrue(TEXT("钻孔不回收缺失的实体"),Beam.CutLocal(FVector(10,0,0),10.) && Damaged.Refund(Beam) &&
        Damaged.Returns[Wood] > 0 && Damaged.Returns[Wood] < 13500000);

    State.Stock[Rod] = State.Stock[Short] = 1;
    TestTrue(TEXT("优先最短整根，支持手动锁档"),S::Choose(State.Stock,1,160.) == EGHShape::Rod2 &&
        S::Choose(State.Stock,1,160.,EGHShape::Rod4) == EGHShape::Rod4);
    TArray<S::FSegment> Span;
    TestTrue(TEXT("6 米跨距自动选择 4+2"),S::PlanSpan(State.Stock,1,600.,Span) &&
        Span.Num()==2 && Span[0].EndCm == 400. && Span[1].EndCm == 600.);
    TestTrue(TEXT("不自动混材且失败保留上一预览"),!S::PlanSpan(State.Stock,2,600.,Span) && Span.Num()==2);
    TestTrue(TEXT("四米跨度只用一根四米整料"), S::PlanSpan(State.Stock,1,400.,Span) &&
        Span.Num()==1 && Span[0].Shape==EGHShape::Rod4 && Span[0].EndCm==400.);
    TestTrue(TEXT("零长度拒绝且保留上次结果"),!S::PlanSpan(State.Stock,1,0.,Span) && Span.Num()==1);
    TestTrue(TEXT("锁定规格不得自动替换"),!S::PlanSpan(State.Stock,1,600.,Span,EGHShape::Rod4));
    TestTrue(TEXT("超出整根不足几何容差时前移接缝，保留实际终点"),
        S::PlanSpan(State.Stock,1,400.0005,Span) && Span.Num() == 2 &&
        Span[0].EndCm == 390. && Span[1].StartCm == Span[0].EndCm && Span[1].EndCm == 400.0005);
    TestTrue(TEXT("无效材料或锁定规格不借用其他库存"),
        S::Choose(State.Stock,0,100.) == EGHShape::None &&
        S::Choose(State.Stock,1,100.,EGHShape(255)) == EGHShape::None);

    // 两个真实端面相距六米。始终从同一个库存快照报价，只有确认的版本可以结算。
    {
        TArray<FPiece> Ends;
        for (int32 I = 0; I < 2; ++I)
        {
            auto& P = Ends.AddDefaulted_GetRef();
            P.Id = P.FloorId = I+1;
            P.Kind = EPart::Module;
            P.Spec.Material = 1;
            P.Spec.Shape = EGHShape::Cube;
            P.Rotation = 2;
            P.LocalCm = FIntVector(I ? 610 : -10,0,10);
            P.Body = NewObject<UGHBuildingBox>();
            P.Body->PieceIndex = I;
        }
        const FHitResult A(nullptr,Ends[0].Body.Get(),FVector(0,0,10),FVector::ForwardVector);
        const FHitResult B(nullptr,Ends[1].Body.Get(),FVector(600,0,10),-FVector::ForwardVector);
        auto Supply = Make(0);
        const int32 StoneRod = S::Index(2,EGHShape::Rod4);
        Supply.Stock[Short] = Supply.Stock[Rod] = Supply.Stock[StoneRod] = 1;
        FGHBuildRequest R;
        R.Pattern = EGHBuildPattern::Span;
        R.Spec.Shape = EGHShape::Rod4;
        R.Spec.Material = 1;
        R.bAutoStock = true;
        FConstructionPlan Quote;
        const auto Preview = [&] { Quote = {}; return Construction::Span(Ends,Supply,R,A,B,Quote); };
        if (!TestTrue(TEXT("六米自动报价先四米后两米，两个接点都有效"),
            Preview() == EPlacement::Ready && Quote.Added.Num() == 2 &&
            Quote.Added[0].Spec.Shape == EGHShape::Rod4 && Quote.Added[1].Spec.Shape == EGHShape::Rod2 &&
            Quote.Cost.Required(Rod) == 1 && Quote.Cost.Required(Short) == 1 &&
            !Quote.Cost.Required(StoneRod))) return false;
        R.SeamsCm = {200.};
        R.SegmentMaterials = {1,2};
        if (!TestTrue(TEXT("拖动接缝并只改第二段材质，报价与实际扣费相同"),
            Preview() == EPlacement::Ready && Quote.Added.Num() == 2 &&
            Quote.Added[0].Spec.Shape == EGHShape::Rod2 && Quote.Added[1].Spec.Material == 2 &&
            R.SeamsCm[0] == 200. && Quote.Cost.Required(Short) == 1 && Quote.Cost.Required(StoneRod) == 1 &&
            !Quote.Cost.Required(Rod) && Payment.Prepare(Supply,Quote.Cost) == EChange::Success &&
            Payment.Apply(Supply) &&
            !Supply.Stock[Short] && !Supply.Stock[StoneRod] && Supply.Stock[Rod] == 1)) return false;
        R.bAutoStock = false;
        Supply.Stock[StoneRod] = 1;
        if (!TestTrue(TEXT("锁定四米后即使第一段只用两米也按整根结算"),
            Preview() == EPlacement::Ready && Quote.Cost.Required(Rod) == 1 &&
            Quote.Cost.Required(StoneRod) == 1 && !Quote.Cost.Required(Short))) return false;
        R.SegmentMaterials = {1,1};
        const auto Before = Supply;
        TestTrue(TEXT("手动指定两段木材时不得偷用石材，红色预览不得扣费"),
            Preview() == EPlacement::Shortage && Quote.Added.IsEmpty() && Quote.Skipped.Num() == 2 &&
            !Quote.Cost.HasCharge() && Supply.Stock == Before.Stock && Supply.Revision == Before.Revision);
    }

    // 复制起端已经截短的原件时，较短毛坯必须同时容纳实体和原网格余数。
    auto Trimmed = Beam;
    Trimmed.Drill = {};
    Trimmed.Spec.StartCm = 75.;
    Trimmed.Spec.EndCm = 260.;
    TArray<FPiece> Copies{Trimmed};
    FConstructionCost CopyCost;
    S::FGroupQuote Group;
    if (!TestTrue(TEXT("报价保留原规格"), Group.Plan(State.Stock,Copies,CopyCost) && Copies[0].Spec == Trimmed.Spec)) return false;
    Group.Apply(Copies);
    TestTrue(TEXT("旧格点随短毛坯保留，原件不变"),
        Copies[0].Spec.Shape == EGHShape::Rod2 && Copies[0].Spec.StartCm == 15. &&
        Module::SpanCm(Copies[0].Spec) == 185. && CopyCost.Required(Short) == 1 &&
        Trimmed.Spec.StartCm == 75.);
    Copies[0] = Trimmed;
    Copies[0].Spec.EndCm += 1.;
    FConstructionCost PhaseCost;
    if (!TestTrue(TEXT("净长度足够但无法保留格点时用长料"),
        Group.Plan(State.Stock,Copies,PhaseCost) && PhaseCost.Required(Rod) == 1)) return false;
    const auto Counts = Group.Remaining;
    const auto Prior = Counts;
    const auto PriorCost = PhaseCost;
    Copies = {Trimmed,Trimmed};
    TestTrue(TEXT("整组缺料时连同首件试算一起撤销"),
        !Group.Plan({Counts.data(),S::SlotCount},Copies,PhaseCost) && Counts == Prior &&
        PhaseCost.Changes == PriorCost.Changes && Copies[0].Spec == Trimmed.Spec);

    // 五个四杆窗框。第三框只挡住右边一根，整框跳过。缺料则从第一组不足处停止。
    UWorld* World = UWorld::CreateWorld(EWorldType::Game,false);
    if (!TestNotNull(TEXT("窗框试算世界"),World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    const auto Window = [](int32 X)
    {
        FBlueprintDesign Frame;
        for (int32 I = 0; I < 4; ++I)
        {
            auto& P = Frame.Parts.AddDefaulted_GetRef();
            P.Kind = EPart::Module;
            P.Id = I+1;
            P.Spec.Shape = EGHShape::Rod1;
            P.Spec.Material = 1;
            P.Rotation = I < 2 ? 2 : 0;
            // 一米横杆有五个格心，中间接脚座，两端接立杆。
            P.LocalCm = I < 2 ? FIntVector(X,0,30+120*I) : FIntVector(X+(I == 2 ? -40 : 40),0,90);
        }
        return Frame;
    };
    const auto Slot = S::Index(1,EGHShape::Rod1);
    const auto FrameCost = [&](int32 Amount,bool bBlocked,int32 First = 0,int32 Number = 5)
    {
        auto Bag = Make(0);
        Bag.Stock[Slot] = Amount;
        auto Warehouse = Bag.Stock;
        TArray<FPiece> Scene;
        for (int32 I = 0; I < 5; ++I)
        {
            auto& Foot = Scene.AddDefaulted_GetRef();
            Foot.Id = Foot.FloorId = I+1;
            Foot.Kind = EPart::Module;
            Foot.Spec.Shape = EGHShape::Cube;
            Foot.Spec.Material = 1;
            Foot.LocalCm = FIntVector(I*160,0,10);
            Foot.Contacts = 1;
        }
        FConstructionCost Quote;
        int32 Groups = 0;
        for (int32 I = First; I < First+Number; ++I)
        {
            FConstructionPlan Unit;
            const auto Status = PlanBlueprint(*World,Scene,Window(I*160),Scene[I],Unit,nullptr,nullptr,true);
            if (Unit.Cost.HasCharge() || !Unit.BlueprintDraft.IsEmpty()) return -5;
            if (bBlocked && I == 2)
            {
                if (Status != EPlacement::Occupied || Unit.Added.Num() != 4 || Unit.Problem != Unit.Added[3].Id) return -2;
                continue;
            }
            if (Status != EPlacement::Ready || Unit.Added.Num() != 4) return -3;
            if (!Group.Plan(Warehouse,Unit.Added,Quote)) break;
            Group.Apply(Unit.Added);
            std::copy(Group.Remaining.begin(),Group.Remaining.end(),Warehouse.GetData());
            Scene.Append(Unit.Added);
            ++Groups;
        }
        if (Quote.HasCharge() && (Payment.Prepare(Bag,Quote) != EChange::Success || !Payment.Apply(Bag))) return -4;
        return Groups*4 == Quote.Required(Slot) && Amount-Warehouse[Slot] == Groups*4 &&
            Bag.Stock == Warehouse && Bag.Revision == 1+int32(Groups>0) ? Groups : -1;
    };
    // 固定方材交叠可能形成接头。用独立碰撞体只挡住第三框最后检查的右立杆。
    auto* Obstacle = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("窗框局部障碍"),Obstacle)) return false;
    auto* Box = NewObject<UBoxComponent>(Obstacle);
    Box->InitBoxExtent(FVector(5.));
    Box->SetWorldLocation(FVector(360.,0.,90.));
    Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Box->SetCollisionObjectType(ECC_WorldDynamic);
    Box->SetCollisionResponseToAllChannels(ECR_Block);
    Box->RegisterComponent();
    TestEqual(TEXT("局部障碍跳过整框，四组恰扣十六根"),FrameCost(20,true),4);
    TestEqual(TEXT("受阻单窗框不扣料、不改库存版本"),FrameCost(4,true,2,1),0);
    Box->UnregisterComponent();
    TestEqual(TEXT("移开障碍后原位整框恰扣四根"),FrameCost(4,false,2,1),1);
    TestEqual(TEXT("十根只扣八根，剩余两根不拆组"),FrameCost(10,false),2);
    TestEqual(TEXT("三根不足整框不扣料"),FrameCost(3,false),0);
    return true;
}
#endif

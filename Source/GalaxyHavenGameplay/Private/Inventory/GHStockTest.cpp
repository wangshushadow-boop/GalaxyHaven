#include "Inventory/GHInventoryComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHConstruction.h"
#include "Building/GHConstructionInternal.h"
#include "Building/GHBlueprintTypes.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Building/GHPartShape.h"
#include "Misc/AutomationTest.h"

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
        State.Bag.Init(0,ResourceCount);
        State.Bag[Wood] = WoodCount;
        State.Stock.Init(0,S::SlotCount);
        State.Fractions.Init(0,ResourceCount);
        State.Layout.Initialize(State.Bag);
        return State;
    };
    auto Full = Make(GH::Defaults::WoodLimit);
    TestTrue(TEXT("默认容量可以批量加工最长方材"), Full.MaxStockCraft(1,EGHShape::Rod4) >= 2 &&
        Full.PlanStockCraft(1,EGHShape::Rod4,2) && Full.Quantity(Wood) == Full.WoodLimit - 40);
    auto State = Make(20);
    auto Same = [&](const FGHInventorySnapshot& Previous)
    {
        return State.Bag == Previous.Bag && State.Stock == Previous.Stock &&
            State.Fractions == Previous.Fractions && State.Revision == Previous.Revision &&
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
    TestTrue(TEXT("批次越界不部分加工"), !State.PlanStockCraft(1,EGHShape::Rod4,2) && Same(Old));
    State.Stock[Rod] = S::Capacity;
    Old = State;
    TestTrue(TEXT("仓满不扣料"), !State.PlanStockCraft(1,EGHShape::Rod4,1) && Same(Old));
    State = Make(19);
    Old = State;
    TestTrue(TEXT("少一份不扣料"), !State.PlanStockCraft(1,EGHShape::Rod4,1) && Same(Old));
    State = Make(20);
    TestTrue(TEXT("批量加工"),State.PlanStockCraft(1,EGHShape::Rod2,2) &&
        State.Quantity(Wood) == 0 && State.Stock[Short] == 2);
    State = Make(20);
    TestTrue(TEXT("4 米毛坯只进入专用仓"),State.PlanStockCraft(1,EGHShape::Rod4,1) &&
        State.Quantity(Wood) == 0 && State.Stock[Rod] == 1 && !State.Layout.Has(GH::Pack::EEntry::Stock));

    FPiece Beam;
    Beam.Kind = EPart::Module;
    Beam.Spec.Shape = EGHShape::Rod4;
    Beam.Spec.Material = 1;
    Beam.Spec.EndCm = 260.;
    FConstructionCost Pay;
    Old = State;
    TestTrue(TEXT("截成 2.6 米也要扣整根，背包版本不动"),Pay.AddPiece(Beam) && State.PlanConstruction(Pay) &&
        State.Stock[Rod] == 0 && State.Layout.Version == Old.Layout.Version && State.Revision == Old.Revision+1);
    Old = State;
    TestTrue(TEXT("缺成品不扣原料"),!State.PlanConstruction(Pay) && Same(Old));
    Beam.Spec.EndCm = 200.;
    FConstructionCost Return;
    TestTrue(TEXT("再截至2米拆除仅返10份"),Return.Refund(Beam) && State.PlanConstruction(Return) &&
        State.Quantity(Wood) == 10 && State.Stock[Rod] == 0);
    Beam.Spec.EndCm = 270.;
    FConstructionCost Partial;
    TestTrue(TEXT("平截按实际长度累计半份"), Partial.Refund(Beam) && State.PlanConstruction(Partial) &&
        State.Quantity(Wood) == 23 && State.Fractions[Wood] == S::UnitsPerItem/2);
    TestTrue(TEXT("两笔小数进位"),State.PlanConstruction(Partial) &&
        State.Quantity(Wood) == 37 && State.Fractions[Wood] == 0);
    State.WoodLimit = 37;
    Old = State;
    TestTrue(TEXT("库存满时返料拒绝且不改状态"),!State.PlanConstruction(Partial) && Same(Old));
    Beam.Spec.EndCm = 5.;
    FConstructionCost Fraction;
    TestTrue(TEXT("不足一份只动余额"),Fraction.Refund(Beam) && State.PlanConstruction(Fraction) &&
        State.Layout.Version == Old.Layout.Version && State.Fractions[Wood] == S::UnitsPerItem/4);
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
            !Quote.Cost.Required(Rod) && Supply.PlanConstruction(Quote.Cost) &&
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
    auto Counts = State.Stock;
    TestTrue(TEXT("旧格点随短毛坯保留，原件不变"), S::ReserveGroup(Counts,Copies,CopyCost) &&
        Copies[0].Spec.Shape == EGHShape::Rod2 && Copies[0].Spec.StartCm == 15. &&
        Module::SpanCm(Copies[0].Spec) == 185. && CopyCost.Required(Short) == 1 &&
        Trimmed.Spec.StartCm == 75.);
    Counts = State.Stock;
    Copies[0] = Trimmed;
    Copies[0].Spec.EndCm += 1.;
    FConstructionCost PhaseCost;
    TestTrue(TEXT("净长度足够但无法保留格点时用长料"),
        S::ReserveGroup(Counts,Copies,PhaseCost) && PhaseCost.Required(Rod) == 1);
    const auto Prior = Counts;
    const auto PriorCost = PhaseCost;
    Copies = {Trimmed,Trimmed};
    TestTrue(TEXT("整组缺料时连同首件试算一起撤销"),
        !S::ReserveGroup(Counts,Copies,PhaseCost) && Counts == Prior &&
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
            P.LocalCm = I < 2 ? FIntVector(X,0,30+120*I) : FIntVector(X+(I == 2 ? -30 : 30),0,90);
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
            Foot.LocalCm = FIntVector(I*160-10,0,10);
        }
        if (bBlocked)
        {
            // 单独支撑的横杆只穿过第三个框的右杆。其余三件仍有足够空间。
            auto Stand = Scene[0];
            Stand.Id = Stand.FloorId = 6;
            Stand.Spec.Shape = EGHShape::Rod1;
            Stand.Spec.EndCm = 80.;
            Stand.LocalCm = FIntVector(350,70,40);
            auto Cross = Stand;
            Cross.Id = 7;
            Cross.HostId = Stand.Id;
            Cross.Rotation = 4;
            Cross.Spec.EndCm = 0.;
            Cross.LocalCm = FIntVector(350,40,90);
            Scene.Add(Stand);
            Scene.Add(Cross);
        }
        FConstructionCost Quote;
        int32 Groups = 0;
        for (int32 I = First; I < First+Number; ++I)
        {
            FConstructionPlan Unit;
            const auto Status = PlanBlueprint(*World,Scene,Window(I*160),Scene[I],Unit);
            if (bBlocked && I == 2)
            {
                if (Status != EPlacement::Occupied) return -2;
                continue;
            }
            if (Status != EPlacement::Ready || Unit.Added.Num() != 4) return -3;
            if (!S::ReserveGroup(Warehouse,Unit.Added,Quote)) break;
            Scene.Append(Unit.Added);
            ++Groups;
        }
        if (Quote.HasCharge() && !Bag.PlanConstruction(Quote)) return -4;
        return Groups*4 == Quote.Required(Slot) && Amount-Warehouse[Slot] == Groups*4 &&
            Bag.Stock == Warehouse && Bag.Revision == 1+int32(Groups>0) ? Groups : -1;
    };
    TestEqual(TEXT("局部障碍跳过整框，四组恰扣十六根"),FrameCost(20,true),4);
    TestEqual(TEXT("受阻单窗框不扣料、不改库存版本"),FrameCost(4,true,2,1),0);
    TestEqual(TEXT("十根只扣八根，剩余两根不拆组"),FrameCost(10,false),2);
    TestEqual(TEXT("三根不足整框不扣料"),FrameCost(3,false),0);
    return true;
}
#endif

#include "Building/GHMaterialSwap.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlockTypes.h"
#include "Building/GHBlueprintTransfer.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHMaterialSwapTest, "GalaxyHaven.GameTools.MaterialSwap",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHMaterialSwapTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FPiece Root, Panel, Preview;
    Root.Id = Root.FloorId = 1;
    Panel.Id = 2;
    Panel.Kind = EPart::Module;
    Panel.FloorId = Panel.HostId = 1;
    Panel.LocalCm = FIntVector(0,0,10);
    Panel.Spec.Shape = EGHShape::Tile2;
    Panel.Spec.Material = Block::Wood;
    Panel.Spec.Finish = 1;
    FConstructionCost Quote;
    if (!TestTrue(TEXT("同形换材沿用形状和安装关系，石板支付四份石材"),
        PlanMaterialSwap({Root,Panel},2,Block::Stone,{},Preview,Quote) == EPlacement::Ready &&
        Preview.Id == 2 && Preview.HostId == 1 && Preview.Spec.Material == Block::Stone &&
        Preview.Spec.Finish == 1 && Preview.Spec.Shape == EGHShape::Tile2 && Preview.LocalCm == Panel.LocalCm &&
        Quote.Required(GH::Inventory::Stone) == 4 && Quote.Required(GH::Inventory::Wood) == 0 &&
        Panel.Spec.Material == Block::Wood)) return false;

    const auto Paid = Quote.Changes;
    // 2 m × 2 m × 0.2 m。木质约 3.92 kN，石质 15.68 kN。四分之一承载下分别为 4.5 与 15 kN。
    TestTrue(TEXT("换重料失败、同材重放、未知配方和无效目标均不产生新报价"),
        DetachedGroups({Root,Panel},1,{},FLoadRules(.25)).IsEmpty() &&
        PlanMaterialSwap({Root,Panel},2,Block::Stone,FLoadRules(.25),Preview,Quote) == EPlacement::Overload &&
        PlanMaterialSwap({Root,Panel},2,Block::Wood,{},Preview,Quote) == EPlacement::NoChange &&
        PlanMaterialSwap({Root,Panel},2,255,{},Preview,Quote) == EPlacement::Invalid &&
        PlanMaterialSwap({Root,Panel},1,Block::Stone,{},Preview,Quote) == EPlacement::Invalid &&
        PlanMaterialSwap({Root,Panel},3,Block::Stone,{},Preview,Quote) == EPlacement::Stale &&
        Quote.Changes == Paid && Panel.Spec.Material == Block::Wood);
    TestTrue(TEXT("玻璃与合金按主料及副料整笔计价"),
        PlanMaterialSwap({Root,Panel},2,8,{},Preview,Quote) == EPlacement::Ready &&
        Quote.Required(GH::Inventory::Stone) == 4 && Quote.Required(GH::Inventory::CopperOre) == 2 &&
        PlanMaterialSwap({Root,Panel},2,9,{},Preview,Quote) == EPlacement::Ready &&
        Quote.Required(GH::Inventory::Metal) == 4 && Quote.Required(GH::Inventory::IronOre) == 2);
    Panel.Drill.Remaining = .5f;
    Panel.Drill.Boxes.Add(FBox::BuildAABB(FVector(0,-50,0),FVector(100,50,10)));
    Panel.BrokenSupports.Add(37);
    TestTrue(TEXT("预留钻孔和既有断边原样保留，不以换材修补"),
        PlanMaterialSwap({Root,Panel},2,Block::Stone,{},Preview,Quote) == EPlacement::Ready &&
        Preview.BrokenSupports == Panel.BrokenSupports && Preview.Drill == Panel.Drill &&
        Preview.CollisionBoxes().Num() == 1 && Preview.CollisionBoxes()[0].Extent == FVector(100,50,10) &&
        Quote.Changes == Paid);
    FBuildSite Site;
    Site.Id = FGuid::NewGuid();
    Site.Built = {Root,Panel};
    FConstructionPlan Swap;
    Swap.Added.Add(Preview);
    Swap.Remounted.Add(2,2);
    TArray<FSiteUpdate> Updates;
    TestTrue(TEXT("换材只更新本人设计，现场切口不进入设计模板"),
        Blueprint::PrepareUpdates({Site},{Root,Panel},Swap,Updates) == EPlacement::Ready &&
        Updates.Num() == 1 && Updates[0].Site.Revision == 2 &&
        Updates[0].Site.Built[1].Spec.Material == Block::Stone && !Updates[0].Site.Built[1].Drill.Edited() &&
        Site.Revision == 1 && Site.Built[1].Spec.Material == Block::Wood);
    Panel.GroupId = 2;
    TestTrue(TEXT("残件不允许施工"),PlanMaterialSwap({Root,Panel},2,Block::Stone,{},Preview,Quote) == EPlacement::Stale);
    return true;
}
#endif

#include "Building/GHModuleDamage.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlockMaterial.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockDamageTest, "GalaxyHaven.Building.StockDamage",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStockDamageTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FPiece Target;
    Target.Kind = EPart::Module;
    Target.Id = Target.FloorId = 1;
    Target.Spec.Shape = EGHShape::Rod4;
    Target.Spec.Material = 1;
    Target.Spec.EndCm = 260.;
    Target.BrokenSupports.Add(2);
    FPiece Hit, Repaired;
    FConstructionCost Cost;
    TestTrue(TEXT("完整件不重复修复"),PlanModuleRepair(Target,Repaired,Cost)==EPlacement::Undamaged &&
        !Cost.HasCharge());
    TestTrue(TEXT("试射只伤及命中的实例"),PlanModuleHit(Target,12,Hit)==EPlacement::Ready &&
        Hit.ModuleDamage==10 && !Hit.bRemoved && Target.ModuleDamage==0);
    TestTrue(TEXT("修复消耗同材质短方块，保留断边和截短尺寸"),
        PlanModuleRepair(Hit,Repaired,Cost)==EPlacement::Ready && Repaired.BrokenSupports==Hit.BrokenSupports &&
        Repaired.Spec==Hit.Spec && Repaired.ModuleDamage==0 && Cost.Required(GH::Stock::Index(1,EGHShape::Cube))==1);
    FPiece Removed;
    TestTrue(TEXT("第二发击穿，已删除件禁止修复"),PlanModuleHit(Hit,12,Removed)==EPlacement::Ready &&
        Removed.bRemoved && PlanModuleRepair(Removed,Repaired,Cost)==EPlacement::Stale);
    for (int32 I=0;I<256;++I)
    {
        auto Other=Target;
        Other.Id=I+2;
        Other.LocalCm.X=20*(I+1);
        TestEqual(TEXT("半径覆盖边界按实际杆面计算"),ModuleInShell(Other,Target,FVector::ZeroVector,70.),I<4);
    }
    return true;
}
#endif

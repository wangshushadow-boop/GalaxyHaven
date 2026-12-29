#include "Building/GHModuleDamage.h"
#include "Building/GHBuildGeometry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlockMaterial.h"
#include "Building/GHPartShape.h"
#include "Misc/AutomationTest.h"
#include <limits>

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
    FPartGeometry Preview;
    Preview.Spec = Target.Spec;
    TArray<FVector> Vertices;
    TArray<int32> Indices;
    Module::Mesh(Preview,Vertices,Indices);
    TestTrue(TEXT("仅有规格时可生成预览，不参与碰撞"),!Indices.IsEmpty() && Preview.BoxCount() == 0);
    TestTrue(TEXT("完整杆的局部盒和距离"),Target.BoxCount() == 1 &&
        Target.LocalBox(0).GetExtent() == FVector(10.,10.,130.) &&
        Target.LocalDistanceSquared(FVector(13.,14.,0.)) == 25.);
    auto Angled = Target;
    Angled.Floor = FTransform(FRotator(20.,37.,8.),FVector(250.,100.,-400.));
    const FBox Original = FBox::BuildAABB(FVector::ZeroVector,Angled.Extent()).TransformBy(Angled.Pose());
    TestTrue(TEXT("旋转方材的世界范围与原包围盒一致"),Angled.WorldBounds() == Original);
    Angled.Kind = EPart::None;
    TestTrue(TEXT("空构件在自身位置保留零尺寸范围"),Angled.WorldBounds().GetSize().IsZero() &&
        Angled.WorldBounds().GetCenter() == Angled.Pose().GetLocation());
    auto Drilled = Target;
    Drilled.Drill.Remaining = .5f;
    Drilled.Drill.Materialize() = {FBox(FVector(-10.,-10.,-130.),FVector(10.,10.,-65.)),
                           FBox(FVector(-10.,-10.,65.),FVector(10.,10.,130.))};
    TestTrue(TEXT("按余料原顺序取盒，孔内距离取近端"),Drilled.BoxCount() == 2 &&
        Drilled.LocalBox(0).Max.Z == -65. && Drilled.LocalDistanceSquared(FVector(0.,0.,62.),true) == 9.);
    Drilled.Drill.Materialize().Reset();
    Drilled.Drill.Remaining = 0.f;
    TestTrue(TEXT("钻孔不缩小粗筛范围"),Drilled.WorldBounds() == Target.WorldBounds());
    TestTrue(TEXT("空余料不退回完整方材"),Drilled.BoxCount() == 0 &&
        Drilled.LocalDistanceSquared(FVector::ZeroVector) == DBL_MAX &&
        !Geometry::BlastHits(Drilled,FVector::ZeroVector,200.));
    Drilled.Drill.Remaining = .5f;
    Drilled.Drill.Materialize() = {FBox(ForceInit),FBox(FVector(1.),FVector::ZeroVector)};
    TestTrue(TEXT("无效盒和倒置盒不参与测距"),Drilled.LocalDistanceSquared(FVector::ZeroVector) == DBL_MAX);
    FVector Invalid = FVector::ZeroVector;
    Invalid.X = std::numeric_limits<double>::quiet_NaN();
    TestTrue(TEXT("非有限点不命中方材"),Target.LocalDistanceSquared(Invalid) == DBL_MAX);

    FPiece Hit, Repaired;
    FConstructionCost Cost;
    TestTrue(TEXT("完整件不重复修复"),PlanModuleRepair(Target,&Repaired,Cost)==EPlacement::Undamaged &&
        !Cost.HasCharge());
    TestTrue(TEXT("试射只伤及命中的实例"),PlanModuleHit(Target,12,Hit)==EPlacement::Ready &&
        Hit.ModuleDamage==10 && !Hit.bRemoved && Target.ModuleDamage==0);
    TestTrue(TEXT("预览只报价，不改写目标耐久"),PlanModuleRepair(Hit,nullptr,Cost)==EPlacement::Ready &&
        Cost.Required(GH::Stock::Index(1,EGHShape::Cube))==1 && Hit.ModuleDamage==10);
    TestTrue(TEXT("修复消耗同材质短方块，保留断边和截短尺寸"),
        PlanModuleRepair(Hit,&Repaired,Cost)==EPlacement::Ready && Repaired.BrokenSupports==Hit.BrokenSupports &&
        Repaired.Spec==Hit.Spec && Repaired.ModuleDamage==0 && Cost.Required(GH::Stock::Index(1,EGHShape::Cube))==1);
    FPiece Removed;
    TestTrue(TEXT("第二发击穿，已删除件禁止修复"),PlanModuleHit(Hit,12,Removed)==EPlacement::Ready &&
        Removed.bRemoved && PlanModuleRepair(Removed,&Repaired,Cost)==EPlacement::Stale);
    for (int32 I=0;I<256;++I)
    {
        auto Other=Target;
        Other.Id=I+2;
        Other.LocalCm.X=20*(I+1);
        TestEqual(TEXT("爆炸球与实际杆面相切不破坏"),Geometry::BlastHits(Other,FVector::ZeroVector,70.),I<3);
    }
    return true;
}
#endif

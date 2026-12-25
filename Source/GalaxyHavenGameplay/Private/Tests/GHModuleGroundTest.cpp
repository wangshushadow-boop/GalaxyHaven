#include "Building/GHModuleGround.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHPartShape.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHModuleGroundTest, "GalaxyHaven.GameTools.ModuleGround",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHModuleGroundTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FPiece P;
    P.Id = P.FloorId = 1;
    P.Kind = EPart::Module;
    P.Floor = FTransform(FRotator(45,23,15),FVector(100.,250.,1230.));
    for (const auto& Shape : Module::Catalog())
    for (int32 Turn = 0; Turn < 4; ++Turn)
    {
        P.Spec.Shape = Shape.Shape;
        P.LocalCm = FIntVector(0,0,Shape.Size.Z/2);
        P.Rotation = Turn*6;
        const auto Boxes = P.CollisionBoxes();
        for (int32 I = 0; I < 9; ++I)
        {
            for (int32 J = 0; J < I; ++J)
                if (!TestTrue(TEXT("同一支点不能重复计入承载"),P.Footing(I) != P.Footing(J))) return false;
            const auto Point = P.Pose().InverseTransformPosition(P.Floor.TransformPosition(P.Footing(I)));
            if (!TestTrue(TEXT("每个接地点都落在实体底面内部，不落进弧面及栏杆的空隙"),
                Boxes.ContainsByPredicate([&](const auto& Box) {
                    const auto D = (Point-Box.Center).GetAbs();
                    return D.X < Box.Extent.X && D.Y < Box.Extent.Y &&
                        FMath::IsNearlyEqual(Point.Z,Box.Center.Z-Box.Extent.Z,.01);
                }))) return false;
        }
        for (uint8 Material = 1; Material <= 9; ++Material)
        {
            P.Spec.Material = Material;
            if (!TestTrue(FString::Printf(TEXT("平地独立承重 形状 %d 材料 %d 方向 %d"),int32(Shape.Shape),Material,Turn),
                DetachedGroups({P},1).IsEmpty())) return false;
        }
    }

    P.Spec.Shape = EGHShape::Tile1;
    P.Spec.Material = 1;
    P.LocalCm.Z = 10;
    FPiece Upper = P;
    Upper.Id = 2;
    Upper.HostId = 1;
    Upper.LocalCm.Z = 30;
    TestTrue(TEXT("上件只通过实际接触的下件传力"),DetachedGroups({P,Upper},1).IsEmpty());
    P.Contacts = 1;
    TestTrue(TEXT("仅剩一角不能承载"),!DetachedGroups({P,Upper},1).IsEmpty());
    P.Contacts = 0;
    TestTrue(TEXT("失去全部接地点后整组脱落"),
        DetachedGroups({P,Upper},1) == TArray<TArray<int32>>{{1,2}});
    P.Contacts = 0x1ff;
    const FVector Foot = P.Pose().InverseTransformPosition(P.Floor.TransformPosition(P.Footing(0)));
    TestTrue(TEXT("旋转后钻空第一个接地点，只清掉命中点"),
        P.CutLocal(Foot,20.) && !P.HasFooting(0) && P.Contacts == 0x1fe);
    FPiece Rod;
    Rod.Kind = EPart::Module;
    Rod.Id = Rod.FloorId = 1;
    Rod.Spec.Shape = EGHShape::Rod2;
    Rod.Spec.Material = 1;
    Rod.LocalCm.Z = 100;
    Rod.Floor = FTransform(FRotator(0,37,0),FVector(800,-300,50));
    auto Aligned = [&](FVector Point)
    {
        auto Next = Rod;
        Next.FloorId = Next.Id = 2;
        Next.Floor = FTransform(Rod.Floor.TransformPosition(Point));
        Module::AlignGround({Rod},Next);
        return Next.Floor.GetRelativeTransform(Rod.Floor);
    };
    TestTrue(TEXT("双柱同轴，轻微高差能贴合一根横梁"),
        Aligned(FVector(178.,-2.,1.)).Equals(FTransform(FVector(180.,0.,0.)),.01));
    TestTrue(TEXT("临近柱底优先空格"),
        Aligned(FVector(8.,-2.,0.)).Equals(FTransform(FVector(20.,0.,0.)),.01));
    TestTrue(TEXT("明显高差不抹平"),
        Aligned(FVector(178.,1.,12.)).Equals(FTransform(FVector(180.,0.,12.)),.01));
    const FVector Far(620.,-2.,0.);
    TestTrue(TEXT("超出六米自由起步"),
        (Aligned(Far)*Rod.Floor).Equals(FTransform(Rod.Floor.TransformPosition(Far)),.01));
    auto Small = Rod;
    Small.Spec.Shape = EGHShape::Tile1;
    Small.LocalCm.Z = 10;
    auto Large = Small;
    Large.Id = Large.FloorId = 2;
    Large.Spec.Shape = EGHShape::Tile2;
    Large.Floor = FTransform(Small.Floor.TransformPosition(FVector(147,49,0)));
    Module::AlignGround({Small},Large);
    TestTrue(TEXT("混合尺寸的板边沿贴齐，不留半格空隙"),
        Large.Floor.GetRelativeTransform(Small.Floor).Equals(FTransform(FVector(150,50,0)),.01));
    return true;
}
#endif

#include "Building/GHConstruction.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHPartShape.h"
#include "Building/GHSupportIndex.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHConstructionTest, "GalaxyHaven.GameTools.Construction",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHConstructionTest::RunTest(const FString&)
{
    using namespace GH::Building;
    TestTrue(TEXT("被阻挡的射线只报告视线遮挡"),
        PlacementFromTrace(GH::Interaction::ESiteResult::Blocked) == EPlacement::Obstructed);
    const auto Cube = [](int32 Id,int32 X,int32 Y,int32 Z)
    {
        FPiece P;
        P.Id = Id;
        P.Kind = EPart::Module;
        P.Spec.Material = 1;
        P.Spec.Shape = EGHShape::Cube;
        P.FloorId = Z ? Id-Z*4 : Id;
        P.Floor = FTransform(FVector(X*20,Y*20,0));
        P.LocalCm.Z = Z*20+10;
        P.Contacts = Z ? 0 : 1;
        return P;
    };
    for (const auto D : {FIntVector(5,1,1),FIntVector(3,4,1),FIntVector(2,2,3)})
    {
        TArray<FPiece> Model;
        TArray<int32> Ids,Changes;
        FConstructionCost Cost;
        for (int32 Z=0;Z<D.Z;++Z)
        for (int32 Y=0;Y<D.Y;++Y)
        for (int32 X=0;X<D.X;++X)
        {
            const auto P = Cube(Ids.Num()+1,X,Y,Z);
            TestTrue(TEXT("相邻整格不重叠"),!Validation::HasDuplicate(Model,MakeArrayView(&P,1)));
            Ids.Add(P.Id);
            Model.Add(P);
            if (!Cost.AddPiece(P)) return false;
        }
        RebuildContacts(Model,Ids,Changes);
        TestEqual(TEXT("每个实放位置只扣一个成品"),Cost.Required(GH::Stock::Index(1,EGHShape::Cube)),D.X*D.Y*D.Z);
        auto Conflict = Model.Last();
        Conflict.Id++;
        TestTrue(TEXT("相同位置拒绝第二份"),Validation::HasDuplicate(Model,MakeArrayView(&Conflict,1)));
        for (const auto& P : Model)
            TestTrue(TEXT("叠层具有实际支撑"),P.GroundModule() || P.HostId>0);

        TestTrue(TEXT("批量查重不命中自身"),!Validation::HasDuplicate({},Model));
        const int32 Duplicate = Model.Add(Conflict);
        int32 Rejected = 0;
        TestTrue(TEXT("批内同位时拒绝后加入的件"),
            Validation::HasDuplicate({},Model,&Rejected) && Rejected == Conflict.Id);
        const auto Matches = Validation::MatchExisting(MakeArrayView(&Conflict,1),Model);
        TestTrue(TEXT("现场件只复用给第一个同位成员"),
            Matches.Num() == Model.Num() && Matches[Duplicate-1] == &Conflict && !Matches[Duplicate]);
    }
    return true;
}
#endif

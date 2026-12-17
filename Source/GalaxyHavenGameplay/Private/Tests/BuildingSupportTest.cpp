#include "Building/GHHomeBuilding.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBuildingSupportTest, "GalaxyHaven.Chart.Structure",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHBuildingSupportTest::RunTest(const FString&)
{
    using namespace GH::Building;
    const FTransform Floor(FQuat(FVector::RightVector, 1.9), FVector(1500,0,95500));
    TArray<FPiece> Pieces;
    const auto Add = [&](EPart Kind, int32 Slot = 0)
    {
        auto& P = Pieces.AddDefaulted_GetRef();
        P.Floor = Floor;
        P.Kind = Kind;
        P.Slot = Slot;
    };
    Add(EPart::Foundation);
    Add(EPart::Post,0);
    Add(EPart::Post,2);
    Add(EPart::Roof);
    TestTrue(TEXT("两根对角柱分担屋顶自重"), Failures(Pieces,Floor).IsEmpty());
    Pieces[2].bRemoved = true;
    const auto Broken = Failures(Pieces,Floor);
    TestTrue(TEXT("单柱悬挑超过接头弯矩限值"), Broken.Num() == 1 && Broken.Contains(3));
    TestTrue(TEXT("试算不改变构件状态"), Pieces[3].Fixed());
    Pieces[2].bRemoved = false;
    Add(EPart::Beam,0);
    Add(EPart::Beam,2);
    TestTrue(TEXT("加梁后支撑充足"), Failures(Pieces,Floor).IsEmpty());
    Pieces[0].Contacts = 0x1ff ^ (1 << 4);
    TestTrue(TEXT("挖空正中但外围岩土仍能承重"), Failures(Pieces,Floor).IsEmpty());
    Pieces[0].Contacts = 0x7;
    TestEqual(TEXT("仅剩一边接触时整组失稳"), Failures(Pieces,Floor).Num(),6);
    Pieces[0].Contacts = 0x1ff;
    Pieces[1].bRemoved = true;
    Pieces[2].bRemoved = true;
    Add(EPart::Post,0);
    Pieces.Last().Floor.AddToTranslation(FVector(400,0,0));
    const auto Chain = Failures(Pieces,Floor);
    TestTrue(TEXT("失去端柱的梁带动屋顶，邻接地基不能跨区支撑"),
        Chain.Num()==3 && Chain.Contains(3) && Chain.Contains(4) && Chain.Contains(5));
    Pieces[1].bRemoved = false;
    Pieces[2].bRemoved = false;
    Pieces[0].bRemoved = true;
    TestEqual(TEXT("拆除地基，全部上部构件脱离"), Failures(Pieces,Floor).Num(),5);

    // 三个支点仍包围重心，承载上限为 75 kN。加盖后仅重量超限。
    Pieces.Reset();
    Add(EPart::Foundation);
    Pieces[0].FoundationDepth = 200;
    Pieces[0].Contacts = (1 << 0) | (1 << 2) | (1 << 7);
    for (int32 I = 0; I < 4; ++I)
    {
        Add(EPart::Wall,I);
        Add(EPart::Post,I);
        Add(EPart::Beam,I);
    }
    TestTrue(TEXT("三点支撑足以承载未封顶建筑"), Failures(Pieces,Floor).IsEmpty());
    FPiece Roof;
    Roof.Floor = Floor;
    Roof.Kind = EPart::Roof;
    const auto Overload = Failures(Pieces,Floor,&Roof);
    TestTrue(TEXT("试放屋顶使地基过载"), Overload.Contains(0) && Overload.Contains(Pieces.Num()));
    TestTrue(TEXT("拒绝试放后原结构保持稳定"), Pieces.Num() == 13 && Failures(Pieces,Floor).IsEmpty());
    return true;
}
#endif

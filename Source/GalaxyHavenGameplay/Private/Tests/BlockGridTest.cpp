#include "Building/GHBlockGrid.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlockGridTest, "GalaxyHaven.GameTools.BlockGrid",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlockGridTest::RunTest(const FString&)
{
    namespace B = GH::Building::Block;
    using ETool = B::ETool;
    const FIntVector Left(-1,0,2), Right(1,0,2);
    TArray<uint8> Piers;
    B::Append(Piers, B::Index(Left), B::Wood);
    B::Append(Piers, B::Index(Right), B::Wood);
    TArray<B::FChange> Changes;
    TArray<TArray<uint8>> Pieces;
    if (!TestTrue(TEXT("逆向拉出三格桥面，跨负块边界连通两墩"),
        !B::Valid(Piers) && B::PlanEdit(Piers, {ETool::Line,B::Wood,{1,1,2},{-1,1,2}}, Changes, Pieces) &&
        Changes.Num() == 3 && Changes[0].Index == B::Index({-1,1,2}) &&
        Changes[2].Index == B::Index({1,1,2}) && Pieces.Num() == 1 && B::Valid(Pieces[0]))) return false;
    const auto WoodBridge = Pieces[0];
    if (!TestTrue(TEXT("换掉右墩不破坏连接，只有一笔实际差量"),
        B::PlanEdit(WoodBridge,{ETool::Replace,B::Stone,Right,Right},Changes,Pieces) &&
        Changes.Num() == 1 && Changes[0].Before == B::Wood && Changes[0].After == B::Stone &&
        Pieces.Num() == 1 && B::Valid(Pieces[0]) && B::Find(Pieces[0],B::Index(Right)) == B::Stone)) return false;
    const auto Bridge = Pieces[0];

    const auto Reject = [&](const TCHAR* Label, const B::FStroke& Stroke)
    {
        const auto Saved = Bridge;
        TestTrue(Label, !B::PlanEdit(Bridge,Stroke,Changes,Pieces) && Bridge == Saved &&
            Pieces.Num() == 1 && Pieces[0] == Saved && Changes.Num() == 1 &&
            Changes[0].Index == B::Index(Right) && Changes[0].Before == B::Wood && Changes[0].After == B::Stone);
    };
    Reject(TEXT("填充含异材格整笔拒绝"), {ETool::Fill,B::Wood,Left,Right});
    Reject(TEXT("同材质放置无变化"), {ETool::Place,B::Stone,Right,Right});
    Reject(TEXT("空格不能换料"), {ETool::Replace,B::Stone,{0,0,2},{0,0,2}});
    Reject(TEXT("非轴线拒绝"), {ETool::Line,B::Wood,Left,{1,1,2}});
    Reject(TEXT("拒绝未知材质"), {ETool::Fill,5,{0,0,0},{0,0,1}});
    Reject(TEXT("越界先拒绝，再计算体积"), {ETool::Erase,0,Left,{MAX_int32,0,2}});
    Reject(TEXT("拒绝 513 格"), {ETool::Fill,B::Wood,{-10,0,-10},{8,8,-8}});
    auto Duplicate = Piers;
    B::Append(Duplicate, B::Index(Right), B::Stone);
    const TArray<uint8> BadIndex{255,255,B::Wood}, Odd{1};
    TArray<uint8> Single;
    B::Append(Single,1,B::Iron);
    auto Invalid = Single;
    Invalid.Last() = 0;
    auto Unknown = Single;
    Unknown.Last() = 5;
    TestTrue(TEXT("格号和材质编码独立，拒绝空值或未知材质"),
        B::Valid(Single) && !B::Valid(Invalid) && !B::Valid(Unknown) && B::Find(Single,1) == B::Iron &&
        !B::PlanEdit({}, {ETool::Place,0,Left,Left}, Changes,Pieces));
    TestTrue(TEXT("损坏的片段、空片与重复格不能进入提交"),
        !B::Valid(Duplicate) && !B::Valid(BadIndex) && !B::Valid(Odd) &&
        !B::Valid({}) && !B::PlanEdit(Duplicate, {ETool::Erase,0,Left,Left}, Changes,Pieces));

    const FVector Box(-50,-10,20), Half(10,10,20), Hit(-60,-10,10), Normal(-1,0,0);
    FIntVector Cell = FIntVector::ZeroValue;
    const FTransform Pose(FQuat(FVector(1,2,3).GetSafeNormal(),1.7), FVector(12000,-3400,89000));
    TestTrue(TEXT("旋转地基的合并碰撞盒两侧命中同一格"),
        B::PickCell(Bridge,Pose.InverseTransformPosition(Pose.TransformPosition(Hit)),
            Pose.InverseTransformVectorNoScale(Pose.TransformVectorNoScale(Normal)),Box,Half,Cell) &&
        Cell == Left && B::PickCell(Bridge,FVector(-40,-10,10),-Normal,Box,Half,Cell) && Cell == Left);
    TestTrue(TEXT("主格在盒外，角点只回落到当前盒的接触格"),
        B::PickCell(Bridge, FVector(-60,0,40),Normal,Box,Half,Cell) && Cell == FIntVector(-1,1,2));
    const auto Keep = Cell;
    TestTrue(TEXT("缺口、零法线、反向、非有限数与内嵌点都不更新输出"),
        !B::PickCell(Bridge,FVector(-60,10,10),Normal,FVector(-50,10,10),FVector(10),Cell) &&
        !B::PickCell(Bridge,Hit,FVector::ZeroVector,Box,Half,Cell) &&
        !B::PickCell(Bridge,Hit,-Normal,Box,Half,Cell) &&
        !B::PickCell(Bridge,FVector(std::numeric_limits<double>::infinity(),0,0),Normal,Box,Half,Cell) &&
        !B::PickCell(Bridge,Box,Normal,Box,Half,Cell) && Cell == Keep);

    if (!TestTrue(TEXT("左墩移除，仍有四格跨块连通"),
        B::PlanEdit(Bridge,{ETool::Erase,0,Left,Left},Changes,Pieces) && Pieces.Num() == 1 &&
        Pieces[0].Num() == 4 * B::Stride && B::Find(Pieces[0],B::Index(Right)) == B::Stone)) return false;
    const auto SinglePier = Pieces[0];
    TestTrue(TEXT("右墩移除，三格桥面保留为单一脱落候选"),
        B::PlanEdit(SinglePier,{ETool::Erase,0,Right,Right},Changes,Pieces) &&
        Pieces.Num() == 1 && Pieces[0].Num() == 3 * B::Stride && B::Valid(Pieces[0]));
    TestTrue(TEXT("中间断面分成两片"), B::PlanEdit(Bridge,{ETool::Erase,0,{0,1,2},{0,1,2}},Changes,Pieces) &&
        Pieces.Num() == 2 && B::Find(Pieces[0],B::Index(Left)) && B::Find(Pieces[1],B::Index(Right)));
    const FIntVector A(-4,12,-4), Z(3,19,3);
    if (!TestTrue(TEXT("512 格跨越八块，仍为完整单片"),
        B::PlanEdit({}, {ETool::Fill,B::Stone,A,Z}, Changes,Pieces) && Changes.Num() == 512 &&
        Pieces.Num() == 1 && Pieces[0].Num() == 512 * B::Stride && B::Valid(Pieces[0]))) return false;
    const auto Solid = Pieces[0];
    TestTrue(TEXT("全清不留空片"), B::PlanEdit(Solid,{ETool::Erase,0,Z,A},Changes,Pieces) &&
        Changes.Num() == 512 && Pieces.IsEmpty());
    return true;
}
#endif

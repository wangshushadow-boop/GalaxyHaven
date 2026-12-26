#include "Building/GHAssemblyEdit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAssemblyEditTest, "GalaxyHaven.GameTools.AssemblyEdit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHAssemblyEditTest::RunTest(const FString&)
{
    using namespace GH::Building;
    constexpr auto Ok = EPlacement::Ready;
    FBlueprintDesign Wall;
    FPiece Base;
    Base.Id = 1;
    Base.Kind = EPart::Module;
    Base.Spec.Material = 1;
    Base.Spec.Shape = EGHShape::Cube;
    Base.LocalCm.Z = 10;
    Wall.Parts.Add(Base);
    auto Top = Base;
    Top.Id = 2;
    Top.HostId = 1;
    Top.LocalCm.Z = 30;
    Wall.Parts.Add(Top);
    auto Deep = Wall;
    auto Window = Wall;
    int32 A = -1, B = -1, Parent = -1;
    if (!TestTrue(TEXT("窗框和窗台作为单个子组"),Assembly::Group(Wall,{1,2},A) == Ok) ||
        !TestTrue(TEXT("原样嵌入第二扇窗"),Assembly::Append(Wall,Window,B) == Ok && Wall.Parts.Num() == 4))
        return false;
    TestTrue(TEXT("子组各用自己的窗台"),Wall.Parts[1].HostId == 1 && Wall.Parts[3].HostId == 3 &&
        Wall.Parts[2].Pose().GetLocation().Equals(FVector(20,0,10)) && Assembly::Members(Wall,B) == TArray<int32>{3,4});
    TestTrue(TEXT("半组选取不拆散兄弟"),Assembly::Group(Wall,{1,3,4},Parent) == EPlacement::Conflict &&
        Parent == -1 && Wall.Groups.Num() == 2);
    if (!TestTrue(TEXT("选择两个子组生成上一层"),Assembly::Group(Wall,{1,2,3,4},Parent) == Ok &&
        Assembly::Members(Wall,Parent).Num() == 4)) return false;
    B = Assembly::Owner(Wall,4);
    TArray<uint8> Before, After;
    if (!TestTrue(TEXT("带嵌套的本地副本可保存"),EncodeBlueprint(Wall,Before))) return false;
    TestTrue(TEXT("移动至重叠位置拒绝，原稿不变"),
        Assembly::Transform(Wall,B,FIntVector(-20,0,0),0) == EPlacement::Occupied &&
        EncodeBlueprint(Wall,After) && Before == After);
    TestTrue(TEXT("平移后整组转向"),Assembly::Transform(Wall,B,FIntVector(100,0,0),1) == Ok &&
        Wall.Parts[3].Pose().GetLocation().Equals(FVector(120,0,30)) &&
        Wall.Parts[2].Pose().GetUnitAxis(EAxis::X).Equals(FVector::RightVector));
    Window.Parts[1].Spec.Material = 2;
    if (!TestTrue(TEXT("替换保留姿态及兄弟编号"),Assembly::Replace(Wall,B,Window) == Ok &&
        Wall.Parts[1].Spec.Material == 1 && Wall.Parts[3].Spec.Material == 2 &&
        Wall.Parts[3].Pose().GetUnitAxis(EAxis::X).Equals(FVector::RightVector) && Wall.Parts[3].HostId == 3 && Assembly::Owner(Wall,4) == B)) return false;
    Window = {};
    FBlueprintDesign Reloaded;
    if (!TestTrue(TEXT("删除原稿后父设计独立重载"),EncodeBlueprint(Wall,After) &&
        DecodeBlueprint(After,Reloaded) && Reloaded.Groups == Wall.Groups)) return false;
    TestTrue(TEXT("提取子组去掉外层，引用局部化"),Assembly::Extract(Reloaded,B,Window) == Ok &&
        Window.Groups.IsEmpty() && Window.Parts.Num() == 2 && Window.Parts[1].HostId == 1);
    TestTrue(TEXT("解散不删除"),Assembly::Ungroup(Reloaded,B) == Ok &&
        Reloaded.Parts.Num() == 4 && Assembly::Owner(Reloaded,4) == Parent);
    TestTrue(TEXT("移除子树保留兄弟"),Assembly::Remove(Wall,B) == Ok && Wall.Parts.Num() == 2 &&
        Assembly::Members(Wall,Parent).Num() == 2);
    FBlueprintDesign Root;
    Base.FloorId = 1;
    Root.Parts.Add(Base);
    if (!TestTrue(TEXT("在指定方材顶部嵌入子组，贴面无穿插"),
        Assembly::Append(Root,Deep,A,1) == Ok && Root.Parts.Num() == 3 &&
        Root.Parts[1].Pose().GetLocation().Equals(FVector(0,0,30)) &&
        Root.Parts[2].HostId == 2)) return false;
    TestTrue(TEXT("提取子组时去除选区外的引用"),
        Assembly::Extract(Root,A,Window) == Ok && !Window.Parts[0].HostId &&
        !Window.Parts[0].FloorId && Window.Parts[1].HostId == 1);
    if (!TestTrue(TEXT("再嵌套单根"),Assembly::Group(Root,{2},B) == Ok)) return false;
    TestTrue(TEXT("删除子组只保留选区内引用，放置时再验证实际支撑"),
        Assembly::Remove(Root,B) == Ok && Root.Parts.Num() == 2 && !Root.Parts.Last().HostId);
    // 深度只占用线性的父索引表。避免提取时每剥一层都重扫、复制整个设计。
    Deep.Groups.Reset();
    constexpr int32 Depth = 2048;
    for (int32 I = 0; I < Depth; ++I) Deep.Groups.Add(FAssemblyGroup{I,{}});
    Deep.Groups.Last().Members = {1,2};
    if (!TestTrue(TEXT("深层选取、分组、提取和解散均保留子树"),
        Assembly::Members(Deep,1) == TArray<int32>{1,2} &&
        Assembly::Group(Deep,{1,2},A) == Ok && A == Depth+1 &&
        Assembly::Extract(Deep,Depth/2,Window) == Ok && Window.Groups.Num() == Depth/2+1 &&
        Assembly::Ungroup(Deep,A) == Ok && Assembly::Owner(Deep,2) == Depth)) return false;
    Deep.Groups[Depth/2].Parent = Depth;
    TestTrue(TEXT("深层回边拒绝，旧输出保留"),
        Assembly::Extract(Deep,Depth/2,Window) == EPlacement::Invalid && Window.Groups.Num() == Depth/2+1);
    return true;
}
#endif

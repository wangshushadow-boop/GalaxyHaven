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
    auto Wall = BlueprintPreset(2);
    auto Window = Wall;
    int32 A = -1, B = -1, Parent = -1;
    if (!TestTrue(TEXT("窗框和窗台作为单个子组"),Assembly::Group(Wall,{1,2},A) == Ok) ||
        !TestTrue(TEXT("原样嵌入第二扇窗"),Assembly::Append(Wall,Window,B) == Ok && Wall.Parts.Num() == 4))
        return false;
    TestTrue(TEXT("子组各用自己的窗台"),Wall.Parts[1].HostId == 1 && Wall.Parts[3].HostId == 3 &&
        Wall.Parts[2].LocalCm.X == 200 && Assembly::Members(Wall,B) == TArray<int32>{3,4});
    TestTrue(TEXT("半组选取不拆散兄弟"),Assembly::Group(Wall,{1,3,4},Parent) == EPlacement::Conflict &&
        Parent == -1 && Wall.Groups.Num() == 2);
    if (!TestTrue(TEXT("选择两个子组生成上一层"),Assembly::Group(Wall,{1,2,3,4},Parent) == Ok &&
        Assembly::Members(Wall,Parent).Num() == 4)) return false;
    B = Assembly::Owner(Wall,4);
    TArray<uint8> Before, After;
    if (!TestTrue(TEXT("带嵌套的本地副本可保存"),EncodeBlueprint(Wall,Before))) return false;
    TestTrue(TEXT("移动至重叠位置拒绝，原稿不变"),
        Assembly::Transform(Wall,B,FIntVector(-200,0,0),0) == EPlacement::Occupied &&
        EncodeBlueprint(Wall,After) && Before == After);
    TestTrue(TEXT("平移后整组转向"),Assembly::Transform(Wall,B,FIntVector(100,0,0),1) == Ok &&
        Wall.Parts[3].LocalCm.X == 300 && Wall.Parts[2].Rotation == 6 && Wall.Parts[3].Rotation == 6);
    Window.Parts[1].Spec.Material = 2;
    if (!TestTrue(TEXT("替换保留姿态及兄弟编号"),Assembly::Replace(Wall,B,Window) == Ok &&
        Wall.Parts[1].Spec.Material == 1 && Wall.Parts[3].Spec.Material == 2 &&
        Wall.Parts[3].Rotation == 6 && Wall.Parts[3].HostId == 3 && Assembly::Owner(Wall,4) == B)) return false;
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
    Root.Parts.Add(BlueprintPreset(0).Parts[0]);
    if (!TestTrue(TEXT("地基设计可嵌入窗组"),Assembly::Append(Root,BlueprintPreset(2),A) == Ok &&
        Root.Parts.Num() == 3 && Root.Parts[1].HostId == 1 && Root.Parts[2].HostId == 2)) return false;
    TestTrue(TEXT("提取地基上的无根窗组"),Assembly::Extract(Root,A,Window) == Ok &&
        !Window.Parts[0].HostId && !Window.Parts[0].FloorId && Window.Parts[1].HostId == 1);
    if (!TestTrue(TEXT("再嵌套单个窗台"),Assembly::Group(Root,{2},B) == Ok)) return false;
    TestTrue(TEXT("未选中的窗框仍依赖窗台，不能误删"),Assembly::Remove(Root,B) == EPlacement::NeedSupport &&
        Root.Parts.Num() == 3);
    FBlueprintDesign Tile;
    auto& Base = Tile.Parts.AddDefaulted_GetRef();
    Base.Id = Base.FloorId = 1;
    Base.Kind = EPart::Module;
    Base.Spec.Shape = EGHShape::Tile1;
    Base.Spec.Material = 1;
    Base.LocalCm.Z = 10;
    auto Ground = Tile;
    if (!TestTrue(TEXT("直接落地的板可嵌入相邻地面件"),Assembly::Append(Ground,Tile,A) == Ok &&
        Ground.Parts.Num() == 2 && Ground.Parts[1].GroundModule() &&
        Ground.Parts[1].Floor.GetLocation() == FVector(100,0,0))) return false;
    TestTrue(TEXT("移动落地组只改变根坐标，局部触地点保持原位"),
        Assembly::Transform(Ground,A,FIntVector(0,100,0),1) == Ok &&
        Ground.Parts[1].Floor.GetLocation() == FVector(100,100,0) &&
        Ground.Parts[1].Rotation == 6 && Ground.Parts[1].LocalCm == Base.LocalCm);
    TestTrue(TEXT("提取后仍然可以独立落地"),
        Assembly::Extract(Ground,A,Window) == Ok && Window.Parts.Num() == 1 &&
        Window.Parts[0].GroundModule() && Window.Parts[0].Floor.GetLocation().IsZero());

    auto Pair = Tile;
    Pair.Parts[0].FloorId = 0;
    Pair.Parts.Add(Tile.Parts[0]);
    Pair.Parts[1].Id = 2;
    Pair.Parts[1].FloorId = 0;
    Pair.Parts[1].LocalCm.X = 200;
    Pair.Sockets = {{1,1,false,FIntVector::ZeroValue},{2,2,false,FIntVector(200,0,0)}};
    Tile.Parts[0].FloorId = 0;
    TestTrue(TEXT("单件替换不把副宿主改成主宿主"),
        Assembly::Group(Pair,{2},A) == Ok && Assembly::Replace(Pair,A,Tile) == Ok &&
        Pair.Sockets.Num() == 2 && Pair.Sockets[1].Port == 2 && Pair.Parts[1].LocalCm.X == 200);
    // 深度只占用线性的父索引表。避免提取时每剥一层都重扫、复制整个设计。
    auto Deep = BlueprintPreset(2);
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

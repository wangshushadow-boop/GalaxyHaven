#include "Building/GHBlueprintInternal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHWallCatalog.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintRulesTest, "GalaxyHaven.GameTools.BlueprintRules",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintRulesTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FGHWallCatalog Walls;
    if (!TestTrue(TEXT("读取蓝图权威配方"), LoadWallCatalog(Walls, nullptr).IsEmpty())) return false;
    const auto Deck = BlueprintPreset(0);
    const auto Hut = BlueprintPreset(1);
    if (!TestTrue(TEXT("双柱平台"), Deck.Parts.Num() == 4 && ValidateBlueprint(Deck) == EPlacement::Ready) ||
        !TestTrue(TEXT("两层前哨"), Hut.Parts.Num() == 13 && ValidateBlueprint(Hut) == EPlacement::Ready)) return false;
    TestTrue(TEXT("地基、双石墙和门框"), Hut.Parts[5].bStone && Hut.Parts[6].bStone &&
        Hut.Parts[7].bDoorFrame && !Hut.Parts[7].Cells.IsEmpty() && Hut.Parts[9].HostId == 9);

    {
        auto OffsetDeck = Deck;
        OffsetDeck.Parts[1].Slot = 4;
        OffsetDeck.Parts[2].Slot = 5;
        const auto& Parts = OffsetDeck.Parts;
        TestTrue(TEXT("相邻边中点不能支撑楼板中心"), ValidateBlueprint(OffsetDeck) == EPlacement::Overload &&
            Failures(Parts, Parts[0].Floor).Contains(3) &&
            DetachedGroups(Parts, 1) == TArray<TArray<int32>>{{4}});
        OffsetDeck.Parts[2].Slot = 6;
        TestTrue(TEXT("相对边中点允许建造"), ValidateBlueprint(OffsetDeck) == EPlacement::Ready);
        auto& HighPost = OffsetDeck.Parts.AddDefaulted_GetRef();
        HighPost.Kind = EPart::Post;
        HighPost.Id = 5;
        HighPost.FloorId = 1;
        HighPost.HostId = 4;
        HighPost.Level = 1;
        HighPost.Slot = 5;
        // 220 kg 上柱距支撑线 184 cm，合力偏移约 39.69 cm。
        TestTrue(TEXT("计入上层重量和偏载容差"), DetachedGroups(Parts, 1, {}, {1., 40.}).IsEmpty() &&
            !DetachedGroups(Parts, 1, {}, {1., 39.}).IsEmpty() &&
            !Failures(Parts, Parts[0].Floor, nullptr, {1., 39.}).IsEmpty());
    }

    FPiece Anchor;
    Anchor.Floor = FTransform(FRotator(13., 75., -9.), FVector(1000., -3100., 230.));
    Anchor.FoundationDepth = 81.;
    FPiece Previous;
    Previous.Id = 71;
    Previous.bRemoved = true;
    FBlueprintPlan Built;
    if (!TestTrue(TEXT("历史号之后分配"), Blueprint::Expand({Previous}, Hut, Anchor, 0, false, nullptr, Built) ==
        EPlacement::Ready && Built.Added.Num() == 13 && Built.Added[0].Id == 72 &&
        Built.Added[0].FoundationDepth == 81. && Built.Added[9].HostId == 80)) return false;

    auto World = Built.Added;
    World[1].JointDamageA = 29;
    World[5].WallDamage.Add({0, 1});
    World[0].Contacts = 0x1fe;
    TArray<int32> Ids;
    for (const auto& P : World) Ids.Add(P.Id);
    World.Swap(0, 12);
    Ids.Swap(2, 7);
    FBlueprintDesign Captured;
    TArray<FPiece> Original;
    TArray<uint8> Expected, Bytes;
    if (!TestTrue(TEXT("乱序及世界姿态不改变模板"), CaptureBlueprint(World, Ids, 72, Captured, Original) ==
        EPlacement::Ready && EncodeBlueprint(Hut, Expected) && EncodeBlueprint(Captured, Bytes) &&
        Expected == Bytes && Original[1].Id == 73 && !Captured.Parts[1].JointDamageA && Captured.Parts[5].WallDamage.IsEmpty())) return false;
    FBlueprintDesign Decoded;
    TestTrue(TEXT("规范编解码"), DecodeBlueprint(Bytes, Decoded) && Decoded.Parts.Num() == 13);
    {
        auto Colored = Hut;
        Colored.Parts[5].Surface = EGHWallSurface::RedBrick;
        Colored.Parts[5].WallDefinitionId = 9002;
        Colored.Parts[6].Surface = EGHWallSurface::Gabion;
        Colored.Parts[6].WallDefinitionId = 9011;
        TArray<uint8> Encoded;
        FBlueprintDesign Loaded;
        TestTrue(TEXT("材质蓝图等长往返"), EncodeBlueprint(Colored, Encoded) && Encoded.Num() == Bytes.Num() &&
            DecodeBlueprint(Encoded, Loaded) && Loaded.Parts.Num() == 13 &&
            Loaded.Parts[5].Surface == EGHWallSurface::RedBrick && Loaded.Parts[6].Surface == EGHWallSurface::Gabion &&
            Loaded.Parts[5].WallDefinitionId == 9002 && Loaded.Parts[6].WallDefinitionId == 9011);
        FBlueprintCost Bill;
        TestTrue(TEXT("不同加固墙按各自配方累计"), Bill.AddWall(Walls, Colored.Parts[5]) == 9002 &&
            Bill.AddWall(Walls, Colored.Parts[6]) == 9011 && Bill.Version == Walls.Version &&
            Bill.Required(GH::Inventory::Brick) == 2 && Bill.Required(GH::Inventory::Metal) == 1 &&
            Bill.Required(GH::Inventory::Stone) == 2);
        auto InvalidWall = Colored.Parts[5];
        InvalidWall.WallDefinitionId = 9011;
        const auto Before = Bill.Changes;
        TestTrue(TEXT("配方和材质不匹配不能借价"), !Bill.AddWall(Walls, InvalidWall) && Bill.Changes == Before);
        InvalidWall.WallDefinitionId = MAX_int32;
        TestTrue(TEXT("不存在的方案不能按材质选价"), !Bill.AddWall(Walls, InvalidWall) && Bill.Changes == Before);

        auto Old = Hut;
        Old.Parts[5].WallDefinitionId = Old.Parts[6].WallDefinitionId = 0;
        FBlueprintCost Legacy;
        TestTrue(TEXT("第一版石墙按默认石墙收费"), EncodeBlueprint(Old, Encoded) && Encoded[0] == 1 &&
            DecodeBlueprint(Encoded, Loaded) && Legacy.AddWall(Walls, Loaded.Parts[5]) == DefaultStoneWall);
        Old.Parts[5].Surface = EGHWallSurface::Steel;
        TestTrue(TEXT("第二版钢板墙按唯一方案收费"), EncodeBlueprint(Old, Encoded) && Encoded[0] == 2 &&
            DecodeBlueprint(Encoded, Loaded) && Legacy.AddWall(Walls, Loaded.Parts[5]) == 9009 &&
            Legacy.Required(GH::Inventory::Metal) == 2 && Legacy.Required(GH::Inventory::IronOre) == 1);
        auto Duplicate = Walls;
        auto Alternative = Old.Parts[5];
        Alternative.WallDefinitionId = 9900;
        auto& Added = Duplicate.Entries.AddDefaulted_GetRef();
        Added.Id = Alternative.WallDefinitionId;
        Added.Surface = Alternative.Surface;
        Added.Costs.Init(0, GH::Inventory::ResourceCount);
        Added.Costs[GH::Inventory::IronOre] = 3;
        Duplicate.CaptureValues(nullptr);
        FBlueprintCost Alternate;
        TestTrue(TEXT("换价后不能混入旧账单"), !Legacy.AddWall(Duplicate, Alternative));
        TestTrue(TEXT("旧表面有歧义拒绝，第三版按具体编号收费"),
            !Alternate.AddWall(Duplicate, Old.Parts[5]) && Alternate.AddWall(Duplicate, Alternative) == 9900 &&
            Alternate.Required(GH::Inventory::IronOre) == 3 && !Alternate.Required(GH::Inventory::Metal));
        Colored.Parts[5].WallDamage.Add({0, 1});
        TestFalse(TEXT("手工模板不能夹带运行时伤痕"), EncodeBlueprint(Colored, Encoded));
        Colored.Parts[5].WallDamage.Reset();
        Colored.Parts[0].Surface = EGHWallSurface::Copper;
        TestFalse(TEXT("地基不能携带墙面材质"), EncodeBlueprint(Colored, Encoded));
    }
    Bytes.Pop();
    TestTrue(TEXT("截断不覆盖"), !DecodeBlueprint(Bytes, Decoded) && Decoded.Parts.Num() == 13);
    Ids.Remove(80);
    TestTrue(TEXT("漏选承载板"), CaptureBlueprint(World, Ids, 72, Captured, Original) ==
        EPlacement::NeedSupport && Original.Num() == 13);
    Ids.Add(80);
    FPiece Fragment = Built.Added[7];
    Fragment.Id = 85;
    World.Add(Fragment);
    TestTrue(TEXT("不可只取原墙的一片"), CaptureBlueprint(World, Ids, 72, Captured, Original) == EPlacement::Invalid);
    World.Pop();

    auto Invalid = Deck;
    Invalid.Parts[2].Slot = 0;
    TestTrue(TEXT("重复槽"), ValidateBlueprint(Invalid) == EPlacement::Occupied);
    Invalid.Parts[2].Slot = 1;
    TestTrue(TEXT("支点偏到一边"), ValidateBlueprint(Invalid) == EPlacement::Overload);
    Invalid = Hut;
    Invalid.Parts[9].HostId = 8;
    TestTrue(TEXT("梯子必须接开口板"), ValidateBlueprint(Invalid) == EPlacement::NeedSupport);
    Invalid = Hut;
    Invalid.Parts[9].Rotation = 6;
    TestTrue(TEXT("梯子开口同向"), ValidateBlueprint(Invalid) == EPlacement::NeedSupport);
    Invalid = Hut;
    Invalid.Parts[4].bLeftStairs = true;
    TestTrue(TEXT("左右型只用于梯子"), ValidateBlueprint(Invalid) == EPlacement::Invalid);
    Invalid = Hut;
    Invalid.Parts[7].Cells[0] = 1;
    TestTrue(TEXT("非法门框"), ValidateBlueprint(Invalid) == EPlacement::Invalid);
    Invalid = Hut;
    Invalid.Parts[1].Kind = EPart::Block;
    TestTrue(TEXT("拒绝积木"), ValidateBlueprint(Invalid) == EPlacement::Invalid);
    Invalid = Hut;
    auto& Item = Invalid.Parts.AddDefaulted_GetRef();
    Item.Id = 14;
    Item.Kind = EPart::Decor;
    Item.FloorId = 1;
    TestTrue(TEXT("摆件侵入楼梯实心盒"), ValidateBlueprint(Invalid) == EPlacement::Occupied);
    Item.Level = 1;
    Item.HostId = 9;
    TestTrue(TEXT("摆件不能落在梯口"), ValidateBlueprint(Invalid) == EPlacement::NeedSupport);

    FBlueprintDesign Square;
    for (int32 I = 0; I < 4; ++I)
    {
        auto& Root = Square.Parts.AddDefaulted_GetRef();
        Root.FloorId = Root.Id = I + 1;
        Root.Floor.SetTranslation(FVector((I / 2) * 400, (I % 2) * 400, 0));
    }
    TestTrue(TEXT("四根满格"), ValidateBlueprint(Square) == EPlacement::Ready);
    TestTrue(TEXT("同高网格可换基准"), CaptureBlueprint(Square.Parts, {1, 4, 2, 3}, 4, Captured, Original) ==
        EPlacement::Ready && Original[0].Id == 4 && Captured.Parts[1].Floor.GetLocation() == FVector(-400,-400,0));
    TestTrue(TEXT("对角不连通"), CaptureBlueprint(Square.Parts, {1, 4}, 1, Captured, Original) == EPlacement::NeedFloor);
    Square.Parts[3].Floor.AddToTranslation(FVector(0, 0, 1));
    TestTrue(TEXT("不同高度"), CaptureBlueprint(Square.Parts, {1, 2, 3, 4}, 1, Captured, Original) == EPlacement::Uneven);

    FBlueprintPlan Changed;
    FPiece Identity;
    if (!TestTrue(TEXT("镜像再转九十度"), Blueprint::Expand({}, Hut, Identity, 1, true, nullptr, Changed) ==
        EPlacement::Ready && Changed.Built[1].Slot == 0 && Changed.Built[1].Rotation == 6 &&
        Changed.Built[6].Slot == 0 && Changed.Built[7].Slot == 3 &&
        Changed.Built[9].Rotation == 6 && Changed.Built[9].bLeftStairs)) return false;
    const auto Steps = Changed.Built[9].CollisionBoxes();
    TestTrue(TEXT("第一跑位于另一侧"), Steps.Num() == 17 && Steps[0].Center.Y == 54.);
    const FBlueprintDesign Mirrored{Changed.Built};
    TestTrue(TEXT("镜像后整屋仍可放置"), ValidateBlueprint(Mirrored) == EPlacement::Ready);
    TestTrue(TEXT("同一镜像变换两次回到原设计"), Blueprint::Expand({}, Mirrored, Identity, 1, true, nullptr, Changed) ==
        EPlacement::Ready && EncodeBlueprint({Changed.Built}, Bytes) && Bytes == Expected);
    FBlueprintDesign Rotated = Hut;
    for (int32 I = 0; I < 4; ++I)
    {
        if (Blueprint::Expand({}, Rotated, Identity, 1, false, nullptr, Changed) != EPlacement::Ready) return false;
        Rotated.Parts = Changed.Built;
    }
    TestTrue(TEXT("四次整转复原"), EncodeBlueprint(Rotated, Bytes) && Bytes == Expected);

    auto Window = Hut;
    auto& WallPart = Window.Parts[5];
    WallPart.Cells.SetNumUninitialized(Wall::Count);
    for (int32 I = 0; I < Wall::Count; ++I) WallPart.Cells[I] = uint8(Wall::Original(I));
    WallPart.WallId = WallPart.Id;
    TestTrue(TEXT("满格归一为整墙"), CaptureBlueprint(Window.Parts, {1, 6}, 1, Captured, Original) ==
        EPlacement::Ready && Captured.Parts[1].Cells.IsEmpty() && !Captured.Parts[1].WallId);
    const int32 Left = 6 * Wall::Columns + 10, Right = 7 * Wall::Columns - 11;
    WallPart.Cells[Left] = 0;
    TestTrue(TEXT("偏心窗洞随局部 Y 反列"), ValidateBlueprint(Window) == EPlacement::Ready &&
        Blueprint::Expand({}, Window, Identity, 0, true, nullptr, Changed) == EPlacement::Ready &&
        Changed.Added[5].Cells[Left] == 1 && Changed.Added[5].Cells[Right] == 0);

    auto Modified = Hut;
    auto& Frame = Modified.Parts[7];
    Frame.Cells[Left] = 0;
    for (bool bFilled : {false, true})
    {
        if (bFilled)
            for (int32 I = 0; I < Wall::Count; ++I) Frame.Cells[I] = uint8(Wall::Original(I));
        if (!TestTrue(TEXT("编辑或补满门框后可保存并复制"),
            CaptureBlueprint(Modified.Parts, {1, 8}, 1, Captured, Original) == EPlacement::Ready &&
            Original[1].Cells == Frame.Cells && Original[1].WallId == 8 &&
            EncodeBlueprint(Captured, Bytes) && DecodeBlueprint(Bytes, Decoded) &&
            Blueprint::Expand({Previous}, Decoded, Identity, 0, false, nullptr, Changed) == EPlacement::Ready &&
            Changed.Added.Num() == 2)) return false;
        const auto& Copy = Changed.Added[1];
        FPiece Beam;
        Beam.Kind = EPart::Beam;
        Beam.Id = Copy.Id + 1;
        Beam.FloorId = Copy.FloorId;
        Beam.Slot = Copy.Slot;
        TestTrue(TEXT("复制后保留门框身份、格子和新墙号且不承梁"),
            Copy.bDoorFrame && Copy.Cells == Frame.Cells && Copy.WallId == 73 && !Copy.Supports(Beam));
    }
    Frame.bStone = true;
    TestTrue(TEXT("石门框拒绝采集且保留上次结果"),
        CaptureBlueprint(Modified.Parts, {1, 8}, 1, Captured, Original) == EPlacement::Invalid &&
        !Captured.Parts[1].bStone && !Original[1].bStone);
    Frame.bStone = false;
    Frame.Cells.Reset();
    TestTrue(TEXT("门框不能省略格子"), ValidateBlueprint(Modified) == EPlacement::Invalid);

    auto Edge = Deck;
    auto& Middle = Edge.Parts.AddDefaulted_GetRef();
    Middle.Id = 5;
    Middle.FloorId = 1;
    Middle.Kind = EPart::Post;
    Middle.Slot = 5;
    Middle.Rotation = 6;
    auto& Free = Edge.Parts.AddDefaulted_GetRef();
    Free.Id = 6;
    Free.FloorId = 1;
    Free.Kind = EPart::Decor;
    Free.Offset = FIntPoint(-50, 70);
    Free.Rotation = 5;
    TestTrue(TEXT("镜像边柱与摆件偏移角度"), ValidateBlueprint(Edge) == EPlacement::Ready &&
        Blueprint::Expand({}, Edge, Identity, 1, true, nullptr, Changed) == EPlacement::Ready &&
        Changed.Added[4].Slot == 4 && Changed.Added[4].Rotation == 18 &&
        Changed.Added[5].Offset == FIntPoint(70,-50) && Changed.Added[5].Rotation == 1 &&
        ValidateBlueprint({Changed.Added}) == EPlacement::Ready);
    Previous.Id = MAX_int32;
    TestTrue(TEXT("耗尽实例号拒绝整批"), Blueprint::Expand({Previous}, Deck, Identity, 0, false, nullptr, Changed) ==
        EPlacement::Limit && Changed.Added.IsEmpty());

    FBuildSite Site;
    Site.Built = Built.Built;
    TestTrue(TEXT("只有受损不施工"), Blueprint::Expand(World, {}, Identity, 0, false, &Site, Changed) ==
        EPlacement::NoChange && Changed.Added.IsEmpty() && Changed.Built[1].JointDamageA == 29);
    World[5].bRemoved = true;
    if (!TestTrue(TEXT("只补消失的石墙"), Blueprint::Expand(World, {}, Identity, 0, false, &Site, Changed) ==
        EPlacement::Ready && Changed.Added.Num() == 1 && Changed.Added[0].Id == 85 &&
        Changed.Added[0].bStone && Changed.Added[0].FloorId == 72 && Changed.Built[1].JointDamageA == 29)) return false;
    auto Survivors = World;
    Survivors.RemoveAt(5);
    int32 Rejected = 0;
    TestTrue(TEXT("补墙接入现有地基"), Blueprint::CheckBatch(Survivors, Changed.Added, {}, 1., Rejected) == EPlacement::Ready);
    TestTrue(TEXT("调低承载拒绝整批"), Blueprint::CheckBatch(Survivors, Changed.Added, {}, .01, Rejected) ==
        EPlacement::Overload && Rejected > 0);
    World.Add(Changed.Added[0]);
    TestTrue(TEXT("同槽同外观不同 ID"), Blueprint::Expand(World, {}, Identity, 0, false, &Site, Changed) ==
        EPlacement::Conflict && Changed.Problem == 6 && Changed.Added.IsEmpty());
    World.Pop();
    World[6].bStone = false;
    TestTrue(TEXT("改材不覆盖"), Blueprint::Expand(World, {}, Identity, 0, false, &Site, Changed) ==
        EPlacement::Conflict && Changed.Problem == 7 && Changed.Added.IsEmpty());
    for (auto& Part : World) Part.bRemoved = true;
    TestTrue(TEXT("全毁沿用冻结位姿并重写引用"), Blueprint::Expand(World, {}, Identity, 0, false, &Site, Changed) ==
        EPlacement::Ready && Changed.Added.Num() == 13 && Changed.Added[0].Floor.Equals(Anchor.Floor) &&
        Changed.Added[0].Id == 85 && Changed.Added[9].HostId == 93 && Changed.Added[7].WallId == 92);
    TestTrue(TEXT("世界和冻结记录不变"), World[1].JointDamageA == 29 && Site.Built[0].Id == 72 &&
        Site.Built[9].HostId == 80 && !Site.Built[9].bLeftStairs);

    {
        FPiece Base;
        Base.Kind = EPart::Foundation;
        Base.Id = Base.FloorId = 1;
        Base.Floor = FTransform::Identity;
        FPiece Pillar = Base;
        Pillar.Kind = EPart::Post;
        Pillar.Id = 2;
        Pillar.Slot = 0;
        const auto EdgeVisible = [](FVector Point){ return Point.X > 100 && Point.Z < 10; };
        const auto High = [](FVector Point){ return Point.Z > 50; };
        TestFalse(TEXT("新建不能绕过中心遮挡"), Blueprint::VisibleRoot(Base, {Pillar}, false, EdgeVisible));
        TestTrue(TEXT("原址允许看见地基边缘"), Blueprint::VisibleRoot(Base, {Pillar}, true, EdgeVisible));
        TestTrue(TEXT("原址允许看见缺柱实体"), Blueprint::VisibleRoot(Base, {Pillar}, true, High));
        TestFalse(TEXT("完全遮挡拒绝重建"), Blueprint::VisibleRoot(Base, {Pillar}, true, [](FVector){ return false; }));
        Pillar.FloorId = 3;
        TestFalse(TEXT("其他地基可见不算本地可见"), Blueprint::VisibleRoot(Base, {Pillar}, true, High));
    }

    // 6 × 5 个独立摆件占两层，加地基、对角两柱和楼板恰为 64 件。
    FBlueprintDesign Dense = Deck;
    for (int32 Level = 0; Level < 2; ++Level)
    for (int32 X = -135; X <= 135; X += 54)
    for (int32 Y = -108; Y <= 108; Y += 54)
    {
        auto& Decor = Dense.Parts.AddDefaulted_GetRef();
        Decor.Id = Dense.Parts.Num();
        Decor.Kind = EPart::Decor;
        Decor.FloorId = 1;
        Decor.HostId = Level ? 4 : 0;
        Decor.Level = uint8(Level);
        Decor.Offset = FIntPoint(X, Y);
    }
    if (!TestTrue(TEXT("64 件蓝图满额往返"), Dense.Parts.Num() == 64 && EncodeBlueprint(Dense, Bytes) &&
        DecodeBlueprint(Bytes, Decoded) && Decoded.Parts.Num() == 64)) return false;
    Invalid = Dense;
    Invalid.Parts.AddDefaulted();
    TestTrue(TEXT("第 65 件立即拒绝"), ValidateBlueprint(Invalid) == EPlacement::Limit);

    if (FParse::Param(FCommandLine::Get(), TEXT("GHBlueprintLoad")))
    {
        UWorld* Scene = UWorld::CreateWorld(EWorldType::Game, false);
        if (!TestNotNull(TEXT("规划测试世界"), Scene)) return false;
        ON_SCOPE_EXIT { Scene->DestroyWorld(false); };
        // 计时从首根已选位开始。只统计计划暂存的两份构件数组及形状，不含内部求解器的分配。
        const auto Measure = [&](const TCHAR* Name, const FBlueprintDesign& Design, EPlacement ExpectedResult)
        {
            constexpr int32 Warmup = 16, Samples = 101;
            TArray<double> Times;
            Times.Reserve(Samples);
            FBlueprintPlan Result;
            for (int32 I = -Warmup; I < Samples; ++I)
            {
                const double Start = FPlatformTime::Seconds();
                const auto Status = PlanBlueprint(*Scene, Walls, {}, Design, Identity, 0, false, nullptr, Result);
                const double Us = (FPlatformTime::Seconds() - Start) * 1e6;
                if (Status != ExpectedResult || (Status == EPlacement::Occupied &&
                    (Result.Problem != 64 || !Result.Added.IsEmpty())))
                {
                    AddError(FString::Printf(TEXT("规划计时 %s 结果异常 code=%d part=%d"),
                        Name, int32(Status), Result.Problem));
                    return;
                }
                if (I >= 0) Times.Add(Us);
            }
            Times.Sort();
            int32 Queries = 0;
            uint64 BytesUsed = Result.Built.GetAllocatedSize() + Result.Added.GetAllocatedSize();
            for (const auto& P : Result.Built)
            {
                if (P.Id > 1) Queries += P.CollisionBoxes().Num();
                BytesUsed += P.Cells.GetAllocatedSize();
            }
            for (const auto& P : Result.Added) BytesUsed += P.Cells.GetAllocatedSize();
            UE_LOG(LogTemp, Display, TEXT("GHBlueprintProfile shared=%s parts=%d boxes=%d stagedBytes=%llu warmup=%d samples=%d p50_us=%.3f p95_us=%.3f"),
                Name, Design.Parts.Num(), Queries, BytesUsed, Warmup, Samples, Times[50], Times[95]);
        };
        Measure(TEXT("deck"), Deck, EPlacement::Ready);
        Measure(TEXT("outpost"), Hut, EPlacement::Ready);
        Measure(TEXT("full"), Dense, EPlacement::Ready);

        // 让第 64 件的盒查询一次命中 16 个动态障碍，前 63 件仍须完整试算。
        AActor* Obstacles = Scene->SpawnActor<AActor>();
        if (!TestNotNull(TEXT("规划占位障碍"), Obstacles)) return false;
        const FVector Last = Dense.Parts.Last().Pose().GetLocation();
        for (int32 X = -15; X <= 15; X += 10)
        for (int32 Y = -15; Y <= 15; Y += 10)
        {
            auto* Block = NewObject<UBoxComponent>(Obstacles);
            Block->SetWorldLocation(Last + FVector(X, Y, 0.));
            Block->InitBoxExtent(FVector(3.));
            Block->SetCollisionObjectType(ECC_WorldDynamic);
            Block->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Block->SetCollisionResponseToAllChannels(ECR_Block);
            Block->SetGenerateOverlapEvents(false);
            Block->RegisterComponent();
        }
        Measure(TEXT("occupied16"), Dense, EPlacement::Occupied);
    }
    return true;
}
#endif

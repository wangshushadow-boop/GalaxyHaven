#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildPreview.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlueprintInternal.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFreeBuildingTest, "GalaxyHaven.GameTools.FreeBuilding",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHFreeBuildingTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using GH::Planet::EBrushResult;
    TestTrue(TEXT("普通建造、积木和绞盘共用射线拒绝原因"),
        PlacementFromTrace(EBrushResult::Ready) == EPlacement::Ready &&
        PlacementFromTrace(EBrushResult::Blocked) == EPlacement::Blocked &&
        PlacementFromTrace(EBrushResult::TooFar) == EPlacement::TooFar &&
        PlacementFromTrace(EBrushResult::Miss) == EPlacement::Miss &&
        PlacementFromTrace(EBrushResult::Overlap) == EPlacement::Miss);

    using FGroups = TArray<TArray<int32>>;
    FPiece Base;
    Base.Id = Base.FloorId = 1;
    TArray<FPiece> Model;
    const auto At = [&](EPart Kind, uint8 Rotation = 0, int32 HostId = 0)
    {
        FPiece P;
        P.Kind = Kind;
        P.Floor = Base.Floor;
        P.FloorId = Base.Id;
        P.Rotation = Rotation;
        P.HostId = HostId;
        if (HostId && Kind != EPart::Stairs) P.Level = 1;
        return P;
    };

    // 以手算的角位与两侧柱脚位置复查倾斜星面的世界变换。
    for (int32 Angle = 0; Angle < 24; ++Angle)
    {
        const FQuat Q = FQuat(FVector::RightVector,1.9) * FQuat(FVector::UpVector,Angle * UE_PI / 12);
        Base.Floor = FTransform(Q,FVector(1500,0,95500));
        Model = {Base};
        const FVector Centers[] = {{184,184,0},{-184,184,0},{-184,-184,0},{184,-184,0},
            {184,0,0},{0,184,0},{-184,0,0},{0,-184,0}};
        const FVector Offset[] = {{8,0,0},{0,8,0},{-8,0,0},{0,-8,0}};
        for (int32 Slot = 0; Slot < 8; ++Slot)
        for (int32 Step = 0; Step < 4; ++Step)
        {
            FPiece Post = At(EPart::Post, uint8(Step * 6));
            if (!TestTrue(TEXT("转向不改变角位或边柱的双孔位置"),
                PlanStructure(Model, Centers[Slot], 0, Post) == EPlacement::Ready && Post.Slot == Slot &&
                Post.Pose().TransformPosition(FVector(-8,0,-145)).Equals(
                    Base.Floor.TransformPosition(Centers[Slot] - Offset[(Slot + Step)%4]),.001) &&
                Post.Pose().TransformPosition(FVector(8,0,-145)).Equals(
                    Base.Floor.TransformPosition(Centers[Slot] + Offset[(Slot + Step)%4]),.001) &&
                StrikePostJoint(Post,Base,0) == EPlacement::Ready && Post.JointDamageA == 50 &&
                Post.JointDamageB == 0)) return false;
        }
    }

    FPiece Bad = At(EPart::Post,1);
    TestTrue(TEXT("柱脚不能斜着入孔"), PlanStructure(Model,FVector::ZeroVector,0,Bad) == EPlacement::Invalid);
    Bad = At(EPart::Wall,6);
    TestTrue(TEXT("墙不能在原槽横转"), PlanStructure(Model,FVector::ZeroVector,0,Bad) == EPlacement::Invalid);
    Bad = At(EPart::Post);
    TestTrue(TEXT("不存在的手选槽被拒绝"), PlanStructure(Model,FVector::ZeroVector,0,Bad,8) == EPlacement::Invalid);
    FPiece Wall = At(EPart::Wall,12);
    TestTrue(TEXT("墙翻面保留手选边"), PlanStructure(Model,FVector::ZeroVector,0,Wall,0) == EPlacement::Ready &&
        Wall.Slot == 0 && Wall.Pose().GetUnitAxis(EAxis::X).Equals(-Base.Floor.GetUnitAxis(EAxis::X),.001));

    FPiece Overlap = At(EPart::Foundation);
    Overlap.Floor.SetRotation(Base.Floor.GetRotation() * FQuat(FVector::UpVector,UE_HALF_PI));
    TestTrue(TEXT("原地旋转仍拒绝重复地基"), !Geometry::AllowsSeam(Base,Overlap,2.) &&
        PlanStructure(Model,FVector::ZeroVector,0,Overlap) == EPlacement::Occupied);
    Overlap.Floor.AddToTranslation(Base.Floor.GetUnitAxis(EAxis::X) * 250.);
    TestTrue(TEXT("局部重叠只对地基生效"), Geometry::AllowsSeam(Base,Overlap,2.) &&
        Geometry::AllowsSeam(Overlap,Base,2.) && !Geometry::AllowsSeam(Wall,Overlap,2.));

    FPiece Item = At(EPart::Decor);
    Item.Offset = FIntPoint(157,10);
    TestTrue(TEXT("贴墙允许深度与建造顺序无关"), Geometry::AllowsSeam(Wall,Item,2.) &&
        Geometry::AllowsSeam(Item,Wall,2.) && !Geometry::AllowsSeam(Item,Wall,1.9));
    Item.Offset.X += 1;
    TestFalse(TEXT("越过嵌入上限"), Geometry::AllowsSeam(Wall,Item,2.));
    Item.Offset = FIntPoint(175,0);
    TestTrue(TEXT("摆件压边可放"), PlanStructure(Model,FVector::ZeroVector,0,Item) == EPlacement::Ready);
    Item.Rotation = 1;
    TestTrue(TEXT("同落点旋转后越界拒绝"), PlanStructure(Model,FVector::ZeroVector,0,Item) == EPlacement::NeedSupport);

    FPiece Fence = At(EPart::Fence);
    TestTrue(TEXT("防御墙独立接地"), PlanStructure({}, FVector::ZeroVector,0,Fence) == EPlacement::Ready &&
        Fence.Id == Fence.FloorId && DetachedGroups({Fence},Fence.Id).IsEmpty());
    TestFalse(TEXT("同址防御墙不能当作转角"), Geometry::AllowsSeam(Fence,Fence,2.));
    FPiece Next = Fence;
    Next.Id = Next.FloorId = 2;
    const FQuat Heading = Fence.Floor.GetRotation() * FQuat(FVector::UpVector, UE_PI/6);
    Next.Floor = FTransform(Heading,Fence.Floor.TransformPosition(FVector(150,0,0)) + Heading.GetAxisX()*150.);
    Fence.Contacts = 7;
    TestTrue(TEXT("端部相交可转弯，失锚后不能互相托举"), Geometry::AllowsSeam(Fence,Next,2.) &&
        Geometry::AllowsSeam(Next,Fence,2.) && DetachedGroups({Fence,Next},1) == FGroups{{1}} &&
        DetachedGroups({Fence,Next},2).IsEmpty());

    const auto Add = [&](FPiece P, int32 Slot = INDEX_NONE)
    {
        if (PlanStructure(Model, FVector::ZeroVector,0,P,Slot) != EPlacement::Ready) return false;
        Model.Add(P);
        return true;
    };
    if (!TestTrue(TEXT("相邻双柱"), Add(At(EPart::Post),0) && Add(At(EPart::Post),1))) return false;
    FPiece Deck = At(EPart::Deck);
    TestTrue(TEXT("同一边的支点不能独撑楼板"), PlanStructure(Model,FVector::ZeroVector,0,Deck) == EPlacement::Overload);
    if (!TestTrue(TEXT("四柱与开口板"), Add(At(EPart::Post),2) && Add(At(EPart::Post),3) &&
        Add(At(EPart::StairDeck,6)))) return false;
    TestTrue(TEXT("开口板与整板互斥"), PlanStructure(Model,FVector::ZeroVector,0,Deck) == EPlacement::Occupied);
    FPiece Stair = At(EPart::Stairs,0,6);
    TestTrue(TEXT("楼梯方向必须匹配开口"), PlanStructure(Model,FVector::ZeroVector,0,Stair) == EPlacement::NeedSupport);
    Item = At(EPart::Decor,0,6);
    TestTrue(TEXT("摆件不可悬在洞口"), PlanStructure(Model,FVector::ZeroVector,0,Item) == EPlacement::NeedSupport);
    Bad = At(EPart::Post,0,1);
    TestTrue(TEXT("禁止跨层假支点"), PlanStructure(Model,FVector::ZeroVector,0,Bad,0) == EPlacement::NeedSupport);

    if (!TestTrue(TEXT("楼梯和上层对角柱托住屋顶"),
        Add(At(EPart::Stairs,6,6)) && Add(At(EPart::Post,12,6),0) && Add(At(EPart::Post,6,6),2) &&
        Add(At(EPart::Roof,6,6)) && Model.Num() == 10 && DetachedGroups(Model,1).IsEmpty())) return false;
    const auto PlateBoxes = Model[5].CollisionBoxes();
    const auto Steps = Model[6].CollisionBoxes();
    TestTrue(TEXT("真实洞口与末级高度"), PlateBoxes.Num() == 4 && Steps.Num() == 17 &&
        FMath::IsNearlyEqual(Steps[1].Center.Z + Steps[1].Extent.Z,158.));
    for (const auto& Box : PlateBoxes)
        TestTrue(TEXT("洞内无整板碰撞"), Box.Center.X + Box.Extent.X <= -96 || Box.Center.X - Box.Extent.X >= 168 ||
            FMath::Abs(Box.Center.Y) - Box.Extent.Y >= 108);

    auto Damaged = Model;
    auto& Upper = Damaged[7];
    TestTrue(TEXT("上柱只接受实际楼板的命中"),
        StrikePostJoint(Upper,Base,0) == EPlacement::Stale && Upper.JointDamageA == 0 &&
        StrikePostJoint(Upper,Damaged[5],0) == EPlacement::Ready &&
        StrikePostJoint(Upper,Damaged[5],0) == EPlacement::Ready &&
        DetachedGroups(Damaged,1).IsEmpty() && Damaged[1].JointDamageA == 0);
    Upper.JointDamageB = JointHealth;
    TestTrue(TEXT("上柱断双孔后只带走悬挑屋顶"), DetachedGroups(Damaged,1) == FGroups{{8,10}});
    Damaged.Swap(9,3);
    TestTrue(TEXT("乱序不影响分组"), DetachedGroups(Damaged,1) == FGroups{{8,10}});
    Damaged = Model;
    Damaged[5].bRemoved = true;
    TestTrue(TEXT("拆板后梯子和上层各自脱落"), DetachedGroups(Damaged,1) == FGroups{{7},{8,9,10}} &&
        Failures(Model,Base.Floor).IsEmpty());

    // 中心平坦，一角在陡坡上。独立、相邻拼接和原址三条路径必须使用相同的坡度限制。
    {
        UWorld* GroundWorld = UWorld::CreateWorld(EWorldType::Game, false);
        if (!TestNotNull(TEXT("地基测试世界"), GroundWorld)) return false;
        ON_SCOPE_EXIT { GroundWorld->DestroyWorld(false); };
        AActor* Ground = GroundWorld->SpawnActor<AActor>();
        if (!TestNotNull(TEXT("测试地面"), Ground)) return false;
        const FVector Up = FVector::UpVector;
        const FVector PlanetCenter = -Up * 10000.;
        FPiece Neighbor;
        Neighbor.Id = Neighbor.FloorId = 1;
        Neighbor.Floor = FTransform(FVector(-400, 0, 12));
        FHitResult Hit;
        Hit.ImpactPoint = FVector::ZeroVector;
        Hit.ImpactNormal = Up;
        TArray<UBoxComponent*> Pads;
        for (int32 Index = 0; Index < 9; ++Index)
        {
            auto* Pad = NewObject<UBoxComponent>(Ground);
            Pad->ComponentTags.Add(TEXT("HomeSurface"));
            Pad->SetWorldLocation(Neighbor.Footing(Index) - Up * 5.);
            Pad->InitBoxExtent(FVector(40, 40, 5));
            Pad->SetCollisionObjectType(ECC_WorldStatic);
            Pad->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Pad->SetCollisionResponseToAllChannels(ECR_Block);
            Pad->SetGenerateOverlapEvents(false);
            Pad->RegisterComponent();
            if (Index == 4) Hit.Component = Pad;
            Pads.Add(Pad);
        }
        const TArray<FPiece> Existing{Neighbor};
        const auto CheckGround = [&](EPlacement Expected)
        {
            FPiece Platform;
            int32 Target = 0;
            if (Plan(*GroundWorld, PlanetCenter, Existing, Hit, EPart::Foundation, 0, true, 0, Platform, Target)
                != Expected || Target) return false;
            if (Plan(*GroundWorld, PlanetCenter, Existing, Hit, EPart::Foundation, 0, false, 0, Platform, Target)
                != Expected || Target != Neighbor.Id) return false;
            Platform.Floor = FTransform(Up * 12.);
            return Blueprint::CheckSpace(*GroundWorld, Existing, Platform, Tuning(*GroundWorld), true) == Expected &&
                Platform.Floor.GetLocation().Equals(Up * 12.);
        };
        TestTrue(TEXT("平地可首次建造、拼接和锁定顶面重建"), CheckGround(EPlacement::Ready));
        FPiece Raised;
        int32 Anchor = 0;
        Pads[8]->SetWorldLocation(Neighbor.Footing(8) + Up * 17.);
        TestTrue(TEXT("局部隆起十厘米可随坡抬升，邻块不变"),
            Plan(*GroundWorld,PlanetCenter,Existing,Hit,EPart::Foundation,0,false,0,Raised,Anchor) == EPlacement::Ready &&
            Anchor == Neighbor.Id && Raised.Floor.GetLocation().Equals(Up * 22.,.01) &&
            Existing[0].Floor.Equals(Neighbor.Floor));
        Pads[8]->SetWorldLocation(Neighbor.Footing(8) + Up * 18.);
        TestTrue(TEXT("超过十厘米仍拒绝拼接"),
            Plan(*GroundWorld,PlanetCenter,Existing,Hit,EPart::Foundation,0,false,0,Raised,Anchor) == EPlacement::Uneven);
        Pads[8]->SetWorldLocation(Neighbor.Footing(8) - Up * 5.);
        auto EdgeHit = Hit;
        EdgeHit.ImpactPoint = FVector(-160,0,0);
        FPiece WallPreview;
        int32 WallHost = 0;
        const auto AimEdge = [&](bool bFree)
        {
            return Plan(*GroundWorld,PlanetCenter,Existing,EdgeHit,EPart::Wall,0,bFree,0,WallPreview,WallHost);
        };
        TestTrue(TEXT("墙边辅助吸附需要 Alt，四十厘米处仍可对齐"), AimEdge(true) == EPlacement::NeedFloor &&
            AimEdge(false) == EPlacement::Ready && WallHost == Neighbor.Id && WallPreview.Slot == 0 &&
            WallPreview.Floor.Equals(Neighbor.Floor));
        EdgeHit.ImpactPoint.X += 1.;
        TestTrue(TEXT("超过辅助距离不可隔空搭墙"), AimEdge(false) == EPlacement::NeedFloor &&
            !WallHost && Existing.Num() == 1);
        Pads[8]->SetWorldRotation(FRotator(45., 0., 0.));
        TestTrue(TEXT("一角过陡三条路径均拒绝"), CheckGround(EPlacement::Uneven));

        FPiece Removed;
        Removed.Id = Removed.FloorId = 2;
        Removed.Floor = FTransform(Up * 12.);
        Removed.bRemoved = true;
        const TArray<FPiece> History{Neighbor,Removed};
        FPiece Replacement;
        int32 Reference = 0;
        const auto Rebuild = [&](bool bFree)
        {
            return Plan(*GroundWorld, PlanetCenter, History, Hit, EPart::Foundation, 0, bFree, 0, Replacement, Reference);
        };
        Pads[8]->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        TestTrue(TEXT("自由新建仍要求九点着地"), Rebuild(true) == EPlacement::Uneven);
        TestTrue(TEXT("原址缺一角仍稳定，优先原址并重算接地掩码"), Rebuild(false) == EPlacement::Ready &&
            Reference == 2 && Replacement.Id == 3 && Replacement.Contacts == 0xff &&
            Replacement.Floor.Equals(Removed.Floor) && !Replacement.bRemoved);
        Hit.bBlockingHit = true;
        Hit.TraceStart = FVector(-300,0,212);
        Hit.ImpactPoint = FVector(300,0,-188);
        TestTrue(TEXT("斜射穿过原顶面，地面落点越界仍回到旧址"), Rebuild(false) == EPlacement::Ready &&
            Reference == 2 && Replacement.Floor.Equals(Removed.Floor));
        for (int32 I = 2; I < 8; ++I) Pads[I]->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        TestTrue(TEXT("两点不足以补建，原地基仍保持已拆状态"), Rebuild(false) != EPlacement::Ready &&
            History[1].bRemoved && History[1].Floor.Equals(Removed.Floor) && History[1].Contacts == Removed.Contacts);
    }

    if (FParse::Param(FCommandLine::Get(),TEXT("GHProfilePlacement")))
    {
        const auto Measure = [&](const TArray<FPiece>& Scene, const TCHAR* Name, auto Run)
        {
            constexpr int32 Samples = 501;
            constexpr int32 Warmup = 32;
            TArray<double> Times;
            Times.Reserve(Samples);
            for (int32 I = -Warmup; I < Samples; ++I)
            {
                const double Start = FPlatformTime::Seconds();
                const bool Ok = Run(Scene);
                const double Us = (FPlatformTime::Seconds()-Start) * 1e6;
                if (!Ok) { AddError(TEXT("计时现场意外失稳")); return; }
                if (I >= 0) Times.Add(Us);
            }
            Times.Sort();
            UE_LOG(LogTemp, Display, TEXT("GHProfilePlacement %s parts=%d warmup=%d samples=%d p50_us=%.3f p95_us=%.3f"),
                Name,Scene.Num(),Warmup,Samples,Times[250],Times[475]);
        };
        const TArray<FPiece> Single{Base};
        for (const auto* Scene : {&Single, static_cast<const TArray<FPiece>*>(&Model)})
        {
            Measure(*Scene,TEXT("PlanStructure"),[&](const auto& P)
            {
                FPiece Candidate = At(EPart::Post,6);
                return PlanStructure(P,FVector(184,0,0),0,Candidate) == EPlacement::Ready;
            });
            Measure(*Scene,TEXT("Failures"),[&](const auto& P) { return Failures(P,Base.Floor).IsEmpty(); });
            Measure(*Scene,TEXT("DetachedGroups"),[](const auto& P) { return DetachedGroups(P,1).IsEmpty(); });
        }
    }
    return true;
}
#endif

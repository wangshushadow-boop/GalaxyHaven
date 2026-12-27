#include "Building/GHBuildingImpact.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHPartShape.h"
#include "Misc/AutomationTest.h"
#include "Tests/GHSupportTest.h"
#include "UObject/UObjectGlobals.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHImpactTest, "GalaxyHaven.GameTools.Impact",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHImpactTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using FGroups = TArray<TArray<int32>>;
    const auto Make = [](int32 Id, EGHShape Shape, int32 X, int32 Z, uint8 Rotation, int32 HostId, int32 LinkId = 0)
    {
        FPiece Part;
        Part.Id = Id;
        Part.FloorId = 10;
        Part.Contacts = Id == 10;
        Part.Kind = EPart::Module;
        Part.Spec.Shape = Shape;
        Part.Spec.Material = 1;
        Part.LocalCm = FIntVector(X,0,Z);
        Part.Rotation = Rotation;
        Part.HostId = HostId;
        Part.LinkId = LinkId;
        // 主碰撞盒只用于核对命中时的身份，无需注册到世界。
        Part.Body = NewObject<UGHBuildingBox>();
        return Part;
    };
    // 底杆与屋顶均为偶数格，横移半格使柱端对准两根横梁的格心。
    const TArray<FPiece> House{Make(10,EGHShape::Rod4,10,10,2,0), Make(20,EGHShape::Rod1,-40,70,0,10),
        Make(30,EGHShape::Rod1,40,70,0,10), Make(40,EGHShape::Rod2,10,130,2,20,30),
        Make(50,EGHShape::Rod1,-160,70,0,10)};
    if (!TestTrue(TEXT("撞击前双柱均有真实的上下接面"),
        House[0].Supports(House[1]) && House[0].Supports(House[2]) &&
        House[1].Supports(House[3]) && House[2].Supports(House[3]))) return false;
    constexpr double Speed = 350.;
    const double Limit = House[1].MassKg() * Speed;
    const FVector Exact(Limit,0,0), Largest(0,0,-2 * Limit);
    FImpactQueue Queue;
    FVector Bad = Exact;
    Bad.Y = std::numeric_limits<double>::infinity();
    TestTrue(TEXT("略低于阈值的多次接触不累加"),
        !Queue.Enqueue(House[1],1,FVector(Limit-.01,0,0),Speed) &&
        !Queue.Enqueue(House[1],1,FVector(0,0,Limit-.01),Speed) && Queue.Num() == 0);
    TestTrue(TEXT("非有限冲量、无效速度阈值均不入队"),
        !Queue.Enqueue(House[1],1,Bad,Speed) &&
        !Queue.Enqueue(House[1],1,Exact,std::numeric_limits<double>::quiet_NaN()) &&
        !Queue.Enqueue(House[1],1,Exact,0.) && !Queue.Enqueue(House[1],1,Exact,-1.) && Queue.Num() == 0);
    TestTrue(TEXT("恰好达到阈值即入队，较重目标按自身质量判断"),
        Queue.Enqueue(House[1],1,Exact,Speed) && !Queue.Enqueue(House[3],3,Exact,Speed) && Queue.Num() == 1);
    TestTrue(TEXT("重复目标保留最大单次冲量，不改变先后顺序"),
        Queue.Enqueue(House[2],2,-Exact,Speed) &&
        Queue.Enqueue(House[3],3,FVector(0,House[3].MassKg()*Speed,0),Speed) &&
        Queue.Enqueue(House[0],0,FVector(0,0,House[0].MassKg()*Speed),Speed) &&
        Queue.Enqueue(House[1],1,Largest,Speed) && Queue.Enqueue(House[1],1,Exact,Speed) && Queue.Num() == 4);

    TArray<FImpact> Hits;
    Queue.Take(0,Hits);
    TestTrue(TEXT("零预算不消耗队列"), Hits.IsEmpty() && Queue.Num() == 4);
    Queue.Take(2,Hits);
    if (!TestTrue(TEXT("第一步按两个构件计费，保留最大冲量的方向"),
        Hits.Num() == 2 && Hits[0].Id == 20 && Hits[0].Impulse == Largest &&
        Hits[1].Id == 30 && Hits[1].Impulse == -Exact && Queue.Num() == 2)) return false;
    const auto Old = Hits[0];
    FStructureEdit Batch;
    if (!TestTrue(TEXT("同一批断开双柱，屋顶只随两柱移交一次，原结构不变"),
        DetachedGroups(House,10).IsEmpty() && PlanImpacts(House,Hits,Batch) &&
        Batch.Changed == TArray<int32>{1,2} && Batch.Pending.Num() == 2 &&
        Batch.Pending[0].BrokenSupports == TArray<int32>{10} && Batch.Pending[1].BrokenSupports == TArray<int32>{10} &&
        DetachedGroups(AppliedEdit(House,Batch),10) == FGroups{{20,30,40}} &&
        House[1].BrokenSupports.IsEmpty() && House[2].BrokenSupports.IsEmpty())) return false;

    // 下一步才轮到屋顶和底杆。屋顶已随第一批移交，只有仍固定的底杆可被处理。
    auto Fallen = AppliedEdit(House,Batch);
    for (int32 I : {1,2,3}) Fallen[I].GroupId = 20;
    Queue.Take(2,Hits);
    if (!TestTrue(TEXT("超出预算的目标按先入先出留到下一步"),
        Hits.Num() == 2 && Hits[0].Id == 40 && Hits[1].Id == 10 && Queue.Num() == 0)) return false;
    const auto RoofHit = Hits[0];
    FStructureEdit Next;
    TestTrue(TEXT("延迟命中跳过掉落屋顶，底杆失去锚点后只释放余侧杆与底杆"),
        PlanImpacts(Fallen,Hits,Next) && Next.Changed == TArray<int32>{0} && Next.Pending.Num() == 1 &&
        Next.Pending[0].Contacts == 0 && Fallen[3].BrokenSupports.IsEmpty() &&
        DetachedGroups(AppliedEdit(Fallen,Next),10) == FGroups{{10,50}} && Fallen[0].Contacts == 1);
    Queue.Take(2,Hits);
    TestTrue(TEXT("队列排完不会重复返回旧批次"), Hits.IsEmpty());

    // 即使调用方重复传入命中，已有断边也不能被重复记录。
    auto Damaged = House;
    Damaged[3].BrokenSupports.Add(20);
    FStructureEdit Roof;
    if (!TestTrue(TEXT("屋顶已断一侧，重复受击只补记另一侧"),
        PlanImpacts(Damaged,{RoofHit,RoofHit},Roof) && Roof.Changed == TArray<int32>{3} &&
        Roof.Pending.Num() == 1 && Roof.Pending[0].BrokenSupports == TArray<int32>{20,30} &&
        Damaged[3].BrokenSupports == TArray<int32>{20})) return false;
    const auto Reject = [&](const TCHAR* Label, const TArray<FPiece>& Parts, FImpact Hit)
    {
        TestTrue(Label, !PlanImpacts(Parts,{Hit},Roof) && Roof.Changed == TArray<int32>{3} &&
            Roof.Pending.Num() == 1 && Roof.Pending[0].BrokenSupports == TArray<int32>{20,30});
    };
    Reject(TEXT("没有完好接头则不再提交"), AppliedEdit(Damaged,Roof),RoofHit);
    auto Replaced = House;
    Replaced[1].Id = 21;
    Reject(TEXT("下标相同但编号已换不能误伤"), Replaced,Old);
    Replaced = House;
    Replaced[1].bRemoved = true;
    Reject(TEXT("主动拆除后排队的旧命中失效"), Replaced,Old);
    TestFalse(TEXT("已移除件不接受新命中"), Queue.Enqueue(Replaced[1],1,Largest,Speed));
    TestFalse(TEXT("已移交件不接受新命中"), Queue.Enqueue(Fallen[1],1,Largest,Speed));
    auto Stale = Old;
    Stale.Index = INDEX_NONE;
    Reject(TEXT("旧下标越界不提交"), House,Stale);
    Stale = Old;
    Stale.Body.Reset();
    Reject(TEXT("碰撞盒已失效不提交"), House,Stale);

    // 侧杆改形后仍用原编号，但主盒和质量均已变化。新盒的较小冲量不得被旧盒的大冲量覆盖。
    const FVector Heavy(House[4].MassKg()*Speed,0,0);
    if (!TestTrue(TEXT("完整侧杆的命中可排队"), Queue.Enqueue(House[4],4,Heavy,Speed))) return false;
    Queue.Take(1,Hits);
    if (!TestTrue(TEXT("获得改形前的侧杆命中"), Hits.Num() == 1)) return false;
    auto Shaped = House;
    Shaped[4].Body = NewObject<UGHBuildingBox>();
    if (!TestTrue(TEXT("原地截短至二十厘米"),Module::Shorten(Shaped[4],false,20.))) return false;
    Reject(TEXT("同编号方材改形换盒后旧冲量失效"), Shaped,Hits[0]);
    const FVector Light(0,0,Shaped[4].MassKg()*Speed*2);
    TestTrue(TEXT("换盒后按新质量重新计量，较小的新冲量替代旧记录"),
        Queue.Enqueue(House[4],4,Heavy,Speed) && Queue.Enqueue(Shaped[4],4,Light,Speed) && Queue.Num() == 1);
    Queue.Take(1,Hits);
    FStructureEdit WallHit;
    TestTrue(TEXT("新侧杆只断一次底杆接头"), Hits.Num() == 1 && Hits[0].Body == Shaped[4].Body &&
        Hits[0].Impulse == Light && PlanImpacts(Shaped,Hits,WallHit) && WallHit.Changed == TArray<int32>{4} &&
        WallHit.Pending.Num() == 1 && WallHit.Pending[0].BrokenSupports == TArray<int32>{10} &&
        DetachedGroups(AppliedEdit(Shaped,WallHit),10) == FGroups{{50}});

    auto TwoWalls = House;
    TwoWalls.Add(Make(60,EGHShape::Rod1,160,70,0,10));
    Queue.Enqueue(TwoWalls[4],4,Heavy,Speed);
    Queue.Enqueue(TwoWalls[5],5,-Heavy,Speed);
    Queue.Take(2,Hits);
    FStructureEdit Both;
    TestTrue(TEXT("同一步两处独立失稳，一份待提交变更产生两个独立残件组"),
        PlanImpacts(TwoWalls,Hits,Both) && Both.Changed == TArray<int32>{4,5} &&
        Both.Pending.Num() == 2 && DetachedGroups(AppliedEdit(TwoWalls,Both),10) == FGroups{{50},{60}} &&
        DetachedGroups(TwoWalls,10).IsEmpty());
    return true;
}
#endif

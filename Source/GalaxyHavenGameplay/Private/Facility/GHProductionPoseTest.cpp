#include "Players/GHPlayerSession.h"
#include "Facility/GHFieldStation.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHPartShape.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHEquipment.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHProductionPoseTest, "GalaxyHaven.Server.ProductionPose",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHProductionPoseTest::RunTest(const FString&)
{
    using namespace GH::Building;
    TArray<FPiece> Platform;
    const FTransform Frame(FRotator(20,37,8),FVector(250,100,-400));
    for (int32 I = -3; I <= 3; ++I)
    {
        auto& Part = Platform.AddDefaulted_GetRef();
        Part.Kind = EPart::Module;
        Part.Floor = Frame;
        Part.Id = Part.FloorId = Platform.Num();
        Part.Contacts = 1;
        Part.LocalCm = FIntVector(0,20*I,10);
        Part.Spec.Shape = EGHShape::Rod2;
        Part.Spec.Material = I == 0 ? 2 : 1;
        Part.Rotation = 2;
    }
    const auto Pose = AGHFieldStation::MillPose(Platform[3]);
    if (!TestTrue(TEXT("沿星球局部坐标选取水平台面"),Pose &&
        Pose->GetLocation().Equals(Frame.TransformPosition(FVector(0,0,20))) &&
        Pose->GetUnitAxis(EAxis::Z).Equals(Frame.GetUnitAxis(EAxis::Z)))) return false;
    TArray<int32> Supports;
    const auto Covered = [&] {return AGHFieldStation::MillSupport(*Pose,Platform,Supports);};
    TestTrue(TEXT("七根并排方材提供完整的安装足迹"),Covered() && Supports.Num()==7);
    const auto OriginalSupports = Supports;
    auto Overlap = Platform[3];
    Overlap.Id = Overlap.FloorId = 19;
    Platform.Add(Overlap);
    TestTrue(TEXT("覆盖完整后仍登记重叠支点"),Covered() && Supports.Num() == 8 && Supports.Last() == 19);
    const auto AllSupports = Supports;
    Platform[0].Contacts = 0;
    TestTrue(TEXT("重叠区域不能抵消另一侧的缺口"),!Covered() && Supports == AllSupports);
    Platform[0].Contacts = 1;
    Platform.Pop();
    TestTrue(TEXT("移除重叠件后恢复原支点"),Covered() && Supports == OriginalSupports);
    auto& Edge = Platform[0];
    const auto FullEdge = Edge;
    Edge.Spec.EndCm = 139.;
    TestTrue(TEXT("边缘补料差一厘米也无法安装，旧支点不变"),
        !Covered() && Supports == OriginalSupports);
    // 边缘方材与安装面重叠宽 5 cm，两端缺口的总面积分别为 0.0015 和 0.0005 cm²。
    Edge.Spec.EndCm = 140. - .0003;
    TestTrue(TEXT("缺口总和超限时保留旧支点"),!Covered() && Supports == OriginalSupports);
    Edge.Spec.EndCm = 140. - .0001;
    TestTrue(TEXT("缺口总和在容差内时仍可支撑"),Covered() && Supports == OriginalSupports);
    Edge.Spec.EndCm = 140.;
    TestTrue(TEXT("端头齐平刚好覆盖时可以支撑"),Covered() && Supports == OriginalSupports);
    Edge.Id = Edge.FloorId = 18;
    TestTrue(TEXT("同位替换边缘支点时按实际成员重新登记"),
        Covered() && Supports.Num() == 7 && Supports.Last() == 18 && !Supports.Contains(FullEdge.Id));
    Edge = FullEdge;
    TestTrue(TEXT("撤回替换后所有成员恢复"),Covered() && Supports == OriginalSupports);
    auto& Base = Platform[3];
    const auto Saved = Base;
    Base.Contacts = 0;
    TestFalse(TEXT("缺少实际地面接触"),Covered());
    Base = Saved;
    Base.LocalCm.Z += 1;
    TestFalse(TEXT("台面错高不能填补缺口"),Covered());
    Base = Saved;
    Base.Twist = FQuat(FVector::RightVector,.1);
    TestFalse(TEXT("倾斜方材不算水平顶面"),Covered());
    Base = Saved;
    Base.GroupId = Base.Id;
    TestFalse(TEXT("动态残件不提供支撑"),Covered());
    Base = Saved;
    Base.bRemoved = true;
    TestFalse(TEXT("移除任一覆盖件后不再受支撑"),Covered());
    Base = Saved;
    TestTrue(TEXT("真实钻孔后足迹不完整"),Base.CutLocal(FVector(-10,0,0),10.) && !Covered());
    TestEqual(TEXT("拒绝不覆盖已有成员记录"),Supports.Num(),7);

    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer)
        {
            World = Context.World();
            break;
        }
    if (!TestNotNull(TEXT("需要专用服世界"), World)) return false;
    auto* Camp = World->SpawnActor<AGHFieldStation>();
    auto* First = World->SpawnActor<AActor>();
    auto* Second = World->SpawnActor<AActor>();
    ON_SCOPE_EXIT
    {
        if (IsValid(First)) First->Destroy();
        if (IsValid(Second)) Second->Destroy();
        if (IsValid(Camp)) Camp->Destroy();
    };
    if (!TestTrue(TEXT("生成双会话与公共设施"), Camp && First && Second)) return false;
    const auto Start = [Camp](AActor* Owner)
    {
        auto* Job = NewObject<UGHPlayerSession>(Owner);
        Job->RegisterComponent();
        Job->RestorePlayer({});
        Job->Journal.Camp = Camp;
        Job->Journal.Production.Places[0].Order.Stage = EGHOrder::Running;
        Job->Journal.Production.Places[0].Order.Id = 1;
        Job->Work.SetOperating(*Job, Job->Journal.Production.Places[0], true);
        return Job;
    };
    const int32 Revision = Camp->Revision;
    auto* A = Start(First);
    const double Started = Camp->OperationStart();
    A->Work.SetOperating(*A, A->Journal.Production.Places[0], true);
    auto* B = Start(Second);
    TestTrue(TEXT("重入与两人的同号工单都不重启"), Camp->IsOperating() && Camp->OperationStart() == Started);
    A->Work.Finish(*A, 0, 1);
    A->Work.Finish(*A, 0, 1);
    TestTrue(TEXT("一人完工不影响另一人"), Camp->IsOperating() && B->Journal.Production.Places[0].Order.Stage == EGHOrder::Running &&
        A->Journal.Production.Places[0].Order.Stage == EGHOrder::Ready && A->Journal.Revision == 2);
    Second->Destroy();
    TestTrue(TEXT("末名用户离开停机且不改变资源版本"), !Camp->IsOperating() && Camp->Revision == Revision);

    // 支撑先消失的工单只退料一次。将该测试设施切换成无支撑锯木厂。
    Camp->FloorId = MAX_int32;
    auto& Mill = A->Journal.Production.Places.AddDefaulted_GetRef();
    Mill.Id = 1;
    Mill.Station = Camp;
    Mill.Order.FacilityId = 8001;
    Mill.Order.Stage = EGHOrder::Running;
    Mill.Order.Id = 2;
    A->Work.SetOperating(*A, Mill, true);
    A->Work.Finish(*A, Mill.Id, Mill.Order.Id);
    TestTrue(TEXT("失去支撑停机"), !Camp->IsOperating() && Mill.Order.Stage == EGHOrder::Refund);
    FGHWorkCue Cue;
    Cue.Gesture = EGHWorkGesture::Harvest;
    Cue.Life = 2;
    Cue.Id = 3;
    TestTrue(TEXT("短事件只接受当前代次的新序号"), Cue.IsNew(2,2) && !Cue.IsNew(3,2) &&
        !Cue.IsNew(2,3) && !Cue.IsNew(2,4));
    return true;
}
#endif

#include "Debug/GHDebug.h"
#include "Misc/AutomationTest.h"
#include "Abilities/GHAbilities.h"
#include "Inventory/GHInventoryComponent.h"
#include "Engine/World.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugContractTest, "GalaxyHaven.Debug.Contract",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDebugContractTest::RunTest(const FString&)
{
    using P = EGHParam;
    auto* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Store = World->GetSubsystem<UGHDebugTuning>();
    if (TestNotNull(TEXT("每个调试世界有独立数据"), Store))
    {
        const auto* Vitals = GetDefault<UGHVitals>();
        const FGHInventorySnapshot Bag;
        TestEqual(TEXT("默认生命来自参数声明"), Vitals->Health.GetCurrentValue(), float(GH::Debug::Read(nullptr,P::HealthLimit)));
        TestEqual(TEXT("默认体力来自参数声明"), Vitals->Stamina.GetCurrentValue(), float(GH::Debug::Read(nullptr,P::StaminaLimit)));
        TestEqual(TEXT("默认木材容量"), Bag.WoodLimit, int32(GH::Debug::Read(nullptr,P::WoodLimit)));
        TestEqual(TEXT("默认材料容量"), Bag.MaterialLimit, int32(GH::Debug::Read(nullptr,P::MaterialLimit)));
        for (uint8 I=0; I < GH::Inventory::MaterialCount(); ++I)
            TestEqual(TEXT("材料目录与裸快照容量一致"), GH::Inventory::DefaultLimit(I), Bag.Limit(I));
        FGHDebugBatch Batch;
        for (const auto& D : GH::Debug::Definitions())
        {
            const double Base = GH::Debug::Read(nullptr, D.Id);
            TestTrue(D.Key, FMath::IsFinite(Base) && Base >= D.Min && Base <= D.Max &&
                (!D.Integer || Base == FMath::FloorToDouble(Base)));
            if (!D.Business())
            {
                TestEqual(D.Key, Base, D.Setting.GetValue());
                continue;
            }
            TestTrue(D.Key, Store->Baseline(D.Id) == Base && Store->Get(D.Id) == Base &&
                !GH::Debug::Persistent(D.Id) && !D.Local());
            Store->SetBaseline(D.Id, Base + 1.);
            TestEqual(TEXT("场景不得覆盖业务基线"), Store->Baseline(D.Id), Base);
        }
        for (const P Invalid : {P(GH::Debug::Definitions().Num()), P::Invalid})
        {
            Batch.Changes = {{Invalid, 1}};
            TestFalse(TEXT("拒绝注册表末尾以外的调参请求"), Store->Apply(Batch, false).Ok());
            TestFalse(TEXT("拒绝越界增量"), Store->ReceivePatch(1, Batch.Changes));
            auto Wrong = Store->Snapshot(0);
            Wrong.Values[0].Index = uint16(Invalid);
            TestFalse(TEXT("拒绝越界快照"), Store->Receive(Wrong));
        }
        Batch.Changes = {{P::BaseFov,100}};
        Batch.Base = Store->Revision(P::BaseFov);
        TestTrue(TEXT("本机视野"),Store->Apply(Batch,true).Ok());
        TestEqual(TEXT("完全瞄准"),Store->Get(P::BaseFov)-Store->Get(P::AimFov),76.);
        Batch.Request = 41;
        Batch.Base = Store->Revision(P::SnapEnter);
        Batch.Changes = {{P::SnapEnter,14},{P::SnapExit,20}};
        TestTrue(TEXT("试算"),Store->Apply(Batch,false,true).Ok());
        TestEqual(TEXT("试算不写"),Store->Get(P::SnapEnter),10.);
        TestTrue(TEXT("同时修改"),Store->Apply(Batch,false).Ok());
        TestTrue(TEXT("12厘米进入"),Store->Get(P::SnapEnter)>=12.);
        TestEqual(TEXT("旧基版拒绝"),Store->Apply(Batch,false).Status,FString(TEXT("Stale")));
        Batch.Base = Store->Revision(P::SnapExit);
        Batch.Changes = {{P::SnapEnter,21},{P::SnapExit,18}};
        TestFalse(TEXT("退出距离太短"),Store->Apply(Batch,false).Ok());
        TestEqual(TEXT("拒绝不写"),Store->Get(P::SnapExit),20.);
        TestEqual(TEXT("拒绝不升版"),Store->Revision(P::SnapEnter),Batch.Base);
        const auto Depth = Store->Get(P::FreeDepth);
        const auto JoinedDepth = Store->Get(P::SnapDepth);
        const auto Reach = Store->Get(P::Reach);
        Batch.Changes = {{P::FreeDepth,430},{P::SnapDepth,425},{P::Reach,1180}};
        TestEqual(TEXT("拼接探深小于独立探深时整批拒绝"),Store->Apply(Batch,false).Status,FString(TEXT("Invalid")));
        TestTrue(TEXT("拒绝不改任一探深、施工射程或选位版本"),Store->Get(P::FreeDepth)==Depth &&
            Store->Get(P::SnapDepth)==JoinedDepth && Store->Get(P::Reach)==Reach && Store->Revision(P::FreeDepth)==Batch.Base);
        const TArray<FGHDebugChange> Patch{{P::SnapEnter,11},{P::SnapExit,13}};
        TArray<P> Notified;
        const auto Handle = Store->Changed.AddLambda([&](P Id)
        {
            Notified.Add(Id);
            TestTrue(TEXT("补丁通知时整组已生效"), Store->Get(P::SnapEnter)==11. && Store->Get(P::SnapExit)==13. &&
                Store->Revision(P::FreeDepth)==2);
        });
        TestFalse(TEXT("跳版要补全"),Store->ReceivePatch(3,Patch));
        TestTrue(TEXT("按序生效"),Store->ReceivePatch(2,Patch));
        TestTrue(TEXT("晚到批次无效"),Store->ReceivePatch(1,Batch.Changes));
        Store->Changed.Remove(Handle);
        TestTrue(TEXT("仅有效补丁触发一次有序通知"),Notified.Num()==2 && Notified[0]==P::SnapEnter && Notified[1]==P::SnapExit);
        TestEqual(TEXT("保留新版"),Store->Get(P::SnapExit),13.);
        TestEqual(TEXT("同域版本"),Store->Revision(P::FreeDepth),2);
        auto Published = Store->Snapshot(0);
        const auto Handshake = Store->Snapshot(17);
        TestTrue(TEXT("普通局和调试会话共享公共规则"), Published.Session==0 && Handshake.Session==17 &&
            Published.Schema==Handshake.Schema && Published.Values==Handshake.Values &&
            Published.Revisions==Handshake.Revisions && Published.Baselines==Handshake.Baselines &&
            Published.ProjectKeys==Handshake.ProjectKeys && Published.bPractice==Handshake.bPractice);
        Store->SetBaseline(P::BaseFov, 97.);
        Store->SetBaseline(P::MoveWalk, 640.);
        auto Wrong = Published;
        Wrong.Schema ^= 1u;
        TestFalse(TEXT("拒绝不同参数定义"), Store->Receive(Wrong));
        TestEqual(TEXT("整批拒绝不改值"), Store->Get(P::MoveWalk), 640.);
        Wrong = Published;
        Wrong.Values.Pop();
        TestFalse(TEXT("拒绝不完整的玩法配置"), Store->Receive(Wrong));
        const TArray<FGHDebugChange> Newer{{P::SnapExit, 16}};
        TestTrue(TEXT("收到更高域版本"), Store->ReceivePatch(3, Newer));
        TestTrue(TEXT("允许其他域采用普通局基线"), Store->Receive(Published));
        TestEqual(TEXT("移动基线采用服务端"), Store->Get(P::MoveWalk), Published.Baselines[uint16(P::MoveWalk)]);
        TestEqual(TEXT("保留本机视野基线"), Store->Baseline(P::BaseFov), 97.);
        TestEqual(TEXT("保留本机视野覆盖"), Store->Get(P::BaseFov), 100.);
        TestEqual(TEXT("迟到快照不回退更新"), Store->Get(P::SnapExit), 16.);
    }
    World->DestroyWorld(false);
    return true;
}
#endif

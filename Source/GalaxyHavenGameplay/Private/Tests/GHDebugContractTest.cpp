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
        for (uint8 I=0; I<GH::Inventory::ResourceCount; ++I)
            TestEqual(TEXT("材料目录与裸快照容量一致"), GH::Inventory::Resources[I].Capacity, Bag.Limit(I));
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
        const TArray<FGHDebugChange> Patch{{P::SnapEnter,11},{P::SnapExit,13}};
        TestFalse(TEXT("跳版要补全"),Store->ReceivePatch(3,Patch));
        TestTrue(TEXT("按序生效"),Store->ReceivePatch(2,Patch));
        TestTrue(TEXT("晚到批次无效"),Store->ReceivePatch(1,Batch.Changes));
        TestEqual(TEXT("保留新版"),Store->Get(P::SnapExit),13.);
        TestEqual(TEXT("同域版本"),Store->Revision(P::FreeDepth),2);
    }
    World->DestroyWorld(false);
    return true;
}
#endif

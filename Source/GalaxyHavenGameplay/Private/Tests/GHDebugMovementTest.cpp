#include "Planet/GHPlanetMovement.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugMovementTest, "GalaxyHaven.Debug.Movement",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDebugMovementTest::RunTest(const FString&)
{
    using P = EGHParam;
    auto* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Copy = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { Copy->DestroyWorld(false); World->DestroyWorld(false); };
    auto* Store = World->GetSubsystem<UGHDebugTuning>();
    auto* Peer = Copy->GetSubsystem<UGHDebugTuning>();
    if (!TestTrue(TEXT("独立世界"), Store && Peer && Store != Peer)) return false;
    Peer->SetBaseline(P::BaseFov, 100.);
    const auto Old = Store->Snapshot(1);
    const auto Previous = MakeShared<FGHMoveRules>(Store);

    int32 Signals = 0;
    const auto Handle = Store->Changed.AddLambda([&](P)
    {
        ++Signals;
        TestEqual(TEXT("观察者总能看到同时提交的骑乘参数"), Store->Get(P::MoveMount), 1210.);
    });
    FGHDebugBatch Batch;
    Batch.Changes = {{P::Sprint,760},{P::MoveMount,1210}};
    TestTrue(TEXT("同一仿真步"), Store->Apply(Batch, false).Ok());
    TestEqual(TEXT("同批同版本"), Store->Revision(P::MoveRollMs), 1);
    TestEqual(TEXT("仅变更键通知"), Signals, 2);
    Store->Changed.Remove(Handle);
    TestEqual(TEXT("旧步快跑版本"), Previous->Sprint, 700.f);
    Batch.Base = 1;
    TestEqual(TEXT("重复设值不升版"), Store->Apply(Batch, false).Status, FString(TEXT("Unchanged")));
    Batch.Changes = {{P::Sprint,900},{P::MoveRollMs,700}};
    TestFalse(TEXT("拒绝混合生效时机"), Store->Apply(Batch, false).Ok());
    Batch.Changes = {{P::MoveRollMs,460.5}};
    TestFalse(TEXT("拒绝非整数毫秒"), Store->Apply(Batch, false).Ok());
    Batch.Changes = {{P::MoveRollMs,700},{P::MoveRollMs,701}};
    TestFalse(TEXT("拒绝同键冲突"), Store->Apply(Batch, false).Ok());
    TestEqual(TEXT("拒绝不写"), Store->Get(P::Sprint), 760.);

    FGHTravelStep Step;
    Step.Start(EGHTraversal::Roll, FGHMoveRules(Store));
    Step.Elapsed = .23f;
    Batch.Changes = {{P::MoveRollMs,700},{P::MoveRollBase,450},{P::MoveRollPeak,650}};
    TestTrue(TEXT("翻滚中调整"), Store->Apply(Batch, false).Ok());
    TestEqual(TEXT("旧动作相位"), Step.Phase(), .5f);
    TestEqual(TEXT("旧动作峰值"), Step.Speed(), 950.f);
    Peer->Receive(Store->Snapshot(1));
    Peer->Receive(Old);
    TestEqual(TEXT("晚加入且旧快照不回退"), Peer->Revision(P::Sprint), 2);
    TestEqual(TEXT("本机基线隔离"), Peer->Baseline(P::BaseFov), 100.);
    auto* Player = World->SpawnActor<APlayerController>();
    auto* Pawn = World->SpawnActor<AGHExplorerCharacter>();
    if (!TestTrue(TEXT("移动回包测试角色"), Player && Pawn)) return false;
    Player->Possess(Pawn);
    auto* Movement = CastChecked<UGHPlanetMovement>(Pawn->GetCharacterMovement());
    // 新步、待发步与重传步不能互相借用控制代次或生命代次。
    FGHNetworkMoves Sent, Received;
    Sent.Inputs[0].Epoch = {128, 2};
    Sent.Inputs[1].Epoch = {127, 2};
    Sent.Inputs[2].Epoch = {128, 1};
    using EMove = FCharacterNetworkMoveData::ENetworkMoveType;
    const EMove Types[] = {EMove::NewMove, EMove::PendingMove, EMove::OldMove};
    FBitWriter Writer(4096);
    for (int32 I = 0; I < 3; ++I)
        if (!TestTrue(TEXT("移动步写入代次"), Sent.Inputs[I].Serialize(*Movement, Writer, nullptr, Types[I]))) return false;
    FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
    for (int32 I = 0; I < 3; ++I)
        TestTrue(TEXT("不同代次的移动步逐个还原"), Received.Inputs[I].Serialize(*Movement, Reader, nullptr, Types[I]) &&
            Received.Inputs[I].Epoch == Sent.Inputs[I].Epoch);

    const FGHActionEpoch Before(*Pawn);
    Player->UnPossess();
    Player->Possess(Pawn);
    const FGHActionEpoch Current(*Pawn), OtherLife(Current.Control, Current.Life + 1);
    if (!TestTrue(TEXT("同人重控只换控制代次"), Before.Control != Current.Control && Before.Life == Current.Life))
        return false;
    FGHMoveResponse Queued;
    auto& Decoded = Movement->Response;
    auto* Prediction = static_cast<FNetworkPredictionData_Client_Character*>(Movement->GetPredictionData_Client());
    Movement->Activate();
    FGHTravelStep Wall;
    Wall.SetClimb(FVector::ForwardVector);
    for (const bool bAck : {false, true})
    for (const auto Source : {Before, OtherLife, Current})
    {
        // 同一时间戳在新控制期重新使用。旧包不得确认新步，也不能修正位置或攀附状态。
        const float Stamp = bAck ? 2.f : 1.f;
        auto& Pending = Queued.ClientAdjustment;
        Pending.TimeStamp = Stamp;
        if (Source == Before)
        {
            auto Move = Prediction->AllocateNewMove();
            Move->TimeStamp = Stamp;
            Prediction->SavedMoves.Add(Move);
            Prediction->CurrentTimeStamp = Stamp;
            Prediction->bUpdatePosition = false;
        }
        Pending.bAckGoodMove = bAck;
        const bool bClimb = Source != Current;
        Queued.Capture(Pending, Stamp, Source, bClimb ? Wall : Step);
        Queued.Capture(Pending, Stamp + 1.f, Current, Step);
        FBitWriter Out(4096);
        if (!TestTrue(TEXT("移动回包写入"), Queued.Serialize(*Movement, Out, nullptr))) return false;
        FBitReader In(Out.GetData(), Out.GetNumBits());
        if (!TestTrue(TEXT("移动回包还原"), Decoded.Serialize(*Movement, In, nullptr))) return false;
        TestTrue(TEXT("延迟确认和校正仅接受原控制期与原生命"), Decoded.IsGoodMove() == bAck &&
            Decoded.Epoch == Source && Decoded.Epoch.Matches(*Pawn) == (Source == Current));
        if (!bAck)
            TestTrue(TEXT("校正携带原步攀附方向，离墙清零"), Decoded.Inward.Equals(
                bClimb ? FVector::ForwardVector : FVector::ZeroVector, 1.e-4));
        const auto Location = Pawn->GetActorLocation();
        Movement->ClientHandleMoveResponse(Decoded);
        if (Source == Current)
            TestTrue(TEXT("当前确认与校正交给 UE 消费预测步"), Prediction->SavedMoves.IsEmpty() &&
                Prediction->LastAckedMove.IsValid() && Prediction->LastAckedMove->TimeStamp == Stamp);
        else
            TestTrue(TEXT("旧回包不能确认、重放或校正当前角色"), Prediction->SavedMoves.Num() == 1 &&
                !Prediction->bUpdatePosition && Pawn->GetActorLocation().Equals(Location) &&
                Movement->Step.ClimbDirection().IsZero());
    }

    const auto Latest = MakeShared<FGHMoveRules>(Peer);
    Movement->UseSnapshot(Latest);
    TestEqual(TEXT("重生快跑"), Movement->Rules().Sprint, 760.f);
    Movement->UseSnapshot(Previous);
    TestEqual(TEXT("旧步重放"), Movement->Rules().Sprint, 700.f);
    Movement->UseSnapshot(Latest);
    Step.Start(EGHTraversal::Roll, Movement->Rules());
    Step.Elapsed = .35f;
    TestEqual(TEXT("新动作时长"), Step.Duration, .7f);
    TestEqual(TEXT("新动作峰值"), Step.Speed(), 1100.f);

    // 同一动作不同端跨版本启动，回包校正时仍保持移动模拟已推进的时间。
    FGHTraversalState State;
    State.Action = EGHTraversal::Roll;
    State.MoveTime = 18.f;
    State.Started = 100.;
    State.Duration = .46f;
    State.Cooldown = .9f;
    State.BaseSpeed = 400.f;
    State.Curve = 550.f;
    TestTrue(TEXT("中途加入按服务器时钟定位动作"), FMath::IsNearlyEqual(State.Phase(100.23), .5f));
    TestEqual(TEXT("时钟偏差不倒放"), State.Phase(99.9), 0.f);
    TestEqual(TEXT("延迟包相位封顶"), State.Phase(100.9), 1.f);
    State.Started += 1.;
    TestEqual(TEXT("同类动作无空帧也能重新开始"), State.Phase(101.), 0.f);

    Step.Start(EGHTraversal::Roll, Movement->Rules(), 18.f, .01f);
    Step.Elapsed = .23f;
    auto Replay = Step;
    Step.Confirm(State);
    TestEqual(TEXT("同一移动步恢复权威时长"), Step.Duration, .46f);
    TestEqual(TEXT("保留预测时间"), Step.Phase(), .5f);
    TestEqual(TEXT("使用权威速度曲线"), Step.Speed(), 950.f);
    TestTrue(TEXT("冷却不重复扣起始步"), FMath::IsNearlyEqual(Step.Cooldown, .68f, 1.e-6f));
    Replay.Confirm(State);
    TestEqual(TEXT("先前保存的预测步重放结果相同"), Replay.Speed(), Step.Speed());
    Replay.Elapsed = .459f;
    Replay.Confirm(State);
    TestTrue(TEXT("结束前一毫秒仍在翻滚"), Replay.Action == EGHTraversal::Roll);
    Replay.Elapsed = .461f;
    Replay.Confirm(State);
    TestTrue(TEXT("结束后一毫秒翻滚已结束"), Replay.Action == EGHTraversal::None);
    Replay.Start(EGHTraversal::Roll, Movement->Rules(), 19.f);
    Replay.Confirm(State);
    TestEqual(TEXT("上一次回包不修改新动作"), Replay.Duration, .7f);
    Step.Start(EGHTraversal::Roll, *Previous, 18.f);
    Step.Action = EGHTraversal::None;
    Step.Elapsed = .55f;
    State.Duration = .7f;
    Step.Confirm(State);
    TestTrue(TEXT("预测过短时补齐仍在进行的动作"), Step.Action == EGHTraversal::Roll);

    const auto Personal = MakeShared<FGHMoveRules>(Store, 880.f);
    Movement->UseSnapshot(Personal);
    TestEqual(TEXT("个人覆盖生效"), Movement->Rules().Sprint, 880.f);
    TestEqual(TEXT("同版本其他人仍按全服值"), Latest->Sprint, 760.f);
    Batch.Base = 2;
    Batch.Changes = {{P::Sprint,0,true}};
    const auto Reply = Store->Apply(Batch, false);
    TestTrue(TEXT("恢复本局基线"), Reply.Ok() && Reply.Values.Num() == 1 &&
        Reply.Values[0].Value == 700 && !Store->HasOverride(P::Sprint) && Store->Get(P::MoveMount) == 1210);
    Movement->UseSnapshot(MakeShared<FGHMoveRules>(Store, Personal->SprintOverride));
    TestEqual(TEXT("新版本保留个人值"), Movement->Rules().Sprint, 880.f);
    Movement->UseSnapshot(MakeShared<FGHMoveRules>(Store));
    TestEqual(TEXT("取消覆盖或新角色继承最新全服值"), Movement->Rules().Sprint, 700.f);
    Movement->UseSnapshot(Personal);
    TestEqual(TEXT("重放历史个人速度"), Movement->Rules().Sprint, 880.f);
    return true;
}
#endif

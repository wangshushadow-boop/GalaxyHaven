#if WITH_DEV_AUTOMATION_TESTS

#include "Planet/GHTerrainToolComponent.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHTerrainReceiptTest, "GalaxyHaven.Server.TerrainReceipts",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHTerrainReceiptTest::RunTest(const FString&)
{
    auto* Tool = NewObject<UGHTerrainToolComponent>();
    FGHTerrainRequest Request;
    Request.TargetPiece = 7;
    Request.DrillStroke = 3;
    int32 Executed = 0;
    const auto Submit = [&](int32 Id, bool bSuccess = true)
    {
        if (const auto Previous = Tool->BeginEdit(Request, Id)) return *Previous;
        ++Executed;
        const FGHTerrainReply Reply{bSuccess, FText::AsNumber(Executed), Id};
        Tool->History.Record(Request, Reply);
        return Reply;
    };
    TestTrue(TEXT("零号、负号和跳号不推进序号"), !Submit(0).bSuccess && !Submit(-1).bSuccess &&
        !Submit(2).bSuccess && !Executed && !Tool->History.Last);
    const auto First = Submit(1);
    ++Request.DrillStroke;
    TestFalse(TEXT("同号换笔画拒绝"), Submit(1).bSuccess);
    --Request.DrillStroke;
    const auto Replay = Submit(1);
    TestTrue(TEXT("异内容不覆盖原成功回执"), Replay.bSuccess && Replay.bReplay && Replay.Operation == 1 &&
        Replay.Message.EqualTo(First.Message) && Executed == 1);
    const auto Rejected = Submit(2, false);
    const auto Again = Submit(2);
    TestTrue(TEXT("拒绝结果重放时不重新结算"), !Again.bSuccess && Again.bReplay &&
        Again.Message.EqualTo(Rejected.Message) && Executed == 2);
    for (int32 Id = 3; Id <= 65; ++Id) Submit(Id);
    TestTrue(TEXT("窗口只保留最近 64 次，过期号不能重做"), Tool->History.Receipts.Num() == 64 &&
        !Submit(1).bSuccess && Submit(2).Message.EqualTo(Rejected.Message) && Executed == 65);
    Tool->ResetSession(true);
    TestTrue(TEXT("重绑后同号属于新会话"), Tool->History.Receipts.IsEmpty() && !Submit(1).bReplay && Executed == 66);
    Tool->ResetSession(false);
    Tool->History.Last = MAX_int32 - 1;
    TestTrue(TEXT("最后一笔允许重放，序号耗尽不回绕"), Submit(MAX_int32).bSuccess &&
        Submit(MAX_int32).bReplay && !Submit(1).bSuccess && Executed == 67);
    return true;
}
#endif

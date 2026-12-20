#include "Galaxy/GHGalaxyGameState.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStructureLossTest, "GalaxyHaven.Server.StructureLoss",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStructureLossTest::RunTest(const FString&)
{
    // 仅本机多进程自动化使用。专服从启动参数取得预定损失，忽略其他文件，不开放网络入口。
    FString Session, Script;
    if (!FParse::Value(FCommandLine::Get(), TEXT("GHLossSession="), Session) ||
        !FParse::Value(FCommandLine::Get(), TEXT("GHLosses="), Script)) return false;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("结构损失专服"), World)) return false;
    TArray<FString> Steps;
    Script.ParseIntoArray(Steps, TEXT("+"));
    // 专服先于客户端运行，给分批加入的两端留出启动时间。
    const double Deadline = FPlatformTime::Seconds() + 190.;
    for (const FString& Step : Steps)
    {
        TArray<FString> Fields;
        if (Step.ParseIntoArray(Fields, TEXT("-")) != 3) return false;
        const int32 Revision = FCString::Atoi(*Fields[0]);
        const int32 Target = FCString::Atoi(*Fields[1]);
        const int32 Group = FCString::Atoi(*Fields[2]);
        const FString Marker = Session / (TEXT("loss-") + Step);
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([=, this]
        {
            auto* State = World->GetGameState<AGHGalaxyGameState>();
            if (FPlatformTime::Seconds() > Deadline || (State && State->GetBuildRevision() > Revision))
            {
                AddError(FString::Printf(TEXT("未在指定版本触发损失 %s"), *Step));
                return true;
            }
            if (!State || State->GetBuildRevision() != Revision || !FPaths::FileExists(Marker)) return false;
            const auto* Part = State->GetHomePieces().FindByPredicate([=](const auto& P)
                { return P.Id == Target && P.GroupId == Group && !P.bRemoved; });
            if (!Part || !State->Dismantle(*Part) || State->GetBuildRevision() != Revision + 1)
                AddError(FString::Printf(TEXT("结构损失未提交 %s"), *Step));
            return true;
        }));
    }
    return !Steps.IsEmpty();
}
#endif

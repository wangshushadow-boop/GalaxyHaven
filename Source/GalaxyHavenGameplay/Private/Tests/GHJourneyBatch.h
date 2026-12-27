#pragma once

#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformOutputDevices.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

// 仅限本机无人值守自动化。首场沿用启动命令，后续场次在新的游戏世界中执行。
class FGHJourneyBatch final : public FTSTickerObjectBase
{
public:
    static TUniquePtr<FGHJourneyBatch> Start()
    {
        FString List;
        if (!FApp::IsUnattended() || !FParse::Value(FCommandLine::Get(),TEXT("GHJourneyBatch="),List)) return {};
        TArray<FString> Names;
        List.ParseIntoArray(Names,TEXT("+"),false);
        if (Names.Num() < 2) return {};
        for (const auto& Name : Names)
        {
            if (Name.IsEmpty()) return {};
            for (TCHAR Ch : Name)
                if (!FChar::IsAlnum(Ch)) return {};
        }
        UE_LOG(LogTemp,Display,TEXT("GHJourney batch ready cases=%d"),Names.Num());
        return MakeUnique<FGHJourneyBatch>(MoveTemp(Names));
    }

    explicit FGHJourneyBatch(TArray<FString>&& InCases)
        : FTSTickerObjectBase(.1f), Cases(MoveTemp(InCases)), LogPath(FPlatformOutputDevices::GetAbsoluteLogFilename()) {}

private:
    bool Tick(float) override
    {
        auto* World = GEngine ? GEngine->GetCurrentPlayWorld() : nullptr;
        if (!World || World->bIsTearingDown || !World->HasBegunPlay()) return true;
        const int32 Step = FCString::Atoi(World->URL.GetOption(TEXT("GHJourneyStep="),TEXT("0")));
        if (World->GetNetMode() == NM_DedicatedServer)
        {
            // 调度器在所有客户端通过且业务日志核对完毕后才创建空标记。文件内容不参与执行。
            if (Step != Next-1 || !IFileManager::Get().FileExists(*FString::Printf(TEXT("%s.next-%d"),*LogPath,Next)))
                return true;
            // 相对切图保留当前种子和连接选项，专服只下发地图与本次场号。
            const auto URL = FString::Printf(TEXT("%s?NoSeamlessTravel?GHJourneyStep=%d"),*World->URL.Map,Next);
            if (!World->ServerTravel(URL)) return Failed();
        }
        else
        {
            if (World->GetNetMode() != NM_Client || Step != Next) return true;
            const auto* PC = World->GetFirstPlayerController();
            if (!PC || !PC->IsLocalController() || !PC->GetPawn() || !PC->PlayerState) return true;
            const auto Command = FString::Printf(TEXT("Automation Now;RunTests ^GalaxyHaven.Network.%s$"),*Cases[Next]);
            if (!GEngine->Exec(World,*Command)) return Failed();
        }
        return ++Next < Cases.Num();
    }

    bool Failed() const
    {
        UE_LOG(LogTemp,Error,TEXT("GHJourney batch failed step=%d case=%s"),Next,*Cases[Next]);
        return false;
    }

    TArray<FString> Cases;
    FString LogPath;
    int32 Next = 1;
};

#include "Modules/ModuleManager.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Rewards/GHQuestRewards.h"
#include "Building/GHBuildAuthority.h"
#include "Planet/GHTerrainAuthority.h"
#include "Debug/GHDebugAuthority.h"
#include "Building/GHConstructionComponent.h"
#include "Combat/GHTrainingBeast.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Players/GHOnlineSession.h"
#include "Players/GHPlayerAuthority.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "Players/GHCharacterRecord.h"
#include "Players/GHCharacterStore.h"
#include "Players/GHBootClock.h"
#include "Economy/GHCommerce.h"
#include "Economy/GHCommerceAuthority.h"
#include "Coop/GHCoopComponent.h"
#include "Coop/GHCoopAuthority.h"
#include "Home/GHHome.h"
#include "Home/GHHomeAuthority.h"
#include "Galaxy/GHPlanetTravel.h"
#include "Galaxy/GHPortAuthority.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHInventoryAuthority.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Journey/GHJourneyService.h"

class FGalaxyHavenServerModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        if (IsRunningDedicatedServer())
        {
            StopFile = FPlatformMisc::GetEnvironmentVariable(TEXT("GH_SERVER_STOP_FILE"));
            if (!StopFile.IsEmpty())
                StopTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
                {
                    if (!IFileManager::Get().FileExists(*StopFile)) return true;
                    FPlatformMisc::RequestExit(false, TEXT("GalaxyHaven launcher"));
                    return false;
                }), .25f);
        }
        FString Characters;
        if (IsRunningDedicatedServer() && FParse::Value(FCommandLine::Get(), TEXT("GHCharacters="), Characters))
        {
            Store = MakeUnique<FGHCharacterStore>(Characters);
            GH::Home::Seal.BindRaw(Store.Get(), &FGHCharacterStore::SealHome);
            GH::Home::LoadRegistry.BindRaw(Store.Get(), &FGHCharacterStore::LoadHomes);
            GH::Home::LoadWorld.BindRaw(Store.Get(), &FGHCharacterStore::ReadWorld);
            GH::Commerce::Read.BindRaw(Store.Get(), &FGHCharacterStore::ReadMarket);
            GH::Commerce::Trade.BindRaw(Store.Get(), &FGHCharacterStore::TradeMarket);
            GH::Time::Clock.BindStatic(&GH::Time::ReadBootClock);
            GH::Time::Calendar.BindRaw(Store.Get(), &FGHCharacterStore::ServerSeconds);
            GH::Coop::Read.BindRaw(Store.Get(), &FGHCharacterStore::ReadCoop);
            GH::Coop::Write.BindRaw(Store.Get(), &FGHCharacterStore::WriteCoop);
            GH::Coop::ReadGuildLedger.BindRaw(Store.Get(), &FGHCharacterStore::ReadGuildLedger);
            GH::Home::Save.BindRaw(Store.Get(), &FGHCharacterStore::CommitHome);
            FGHCharacterRecord::Read.BindRaw(Store.Get(), &FGHCharacterStore::Read);
            FGHCharacterRecord::Write.BindRaw(Store.Get(), &FGHCharacterStore::Write);
            FGHCharacterRecord::FinalSaveFailed.BindRaw(Store.Get(), &FGHCharacterStore::MarkFinalSaveFailed);
        }
        FGHCharacterRecord::FormalSave.BindStatic(&FGHCharacterStore::LiveSave);
        FGHPlayerHandoff::CommitLanding.BindStatic(&FGHPlayerAuthority::CommitLanding);
        FGHPlayerHandoff::Land.BindStatic(&FGHPlayerAuthority::Land);
        AGHInventoryPlayerController::Persist.BindStatic(&FGHPlayerAuthority::Save);
        GH::Players::Identify.BindStatic(&GH::Players::IdentifyPlayer);
        GH::Debug::StartAuthority();
        UGHConstructionComponent::BuildAuthority.BindStatic(&FGHBuildAuthority::Submit);
        UGHTerrainToolComponent::Authority.BindStatic(&FGHTerrainAuthority::Decide);
#if WITH_DEV_AUTOMATION_TESTS
        UGHTerrainToolComponent::TestBrush.BindStatic(&FGHTerrainAuthority::EditTerrain);
#endif
        UGHJourney::Authority.BindStatic(&FGHJourneyService::Submit);
        UGHHomeComponent::Authority.BindStatic(&FGHHomeAuthority::Submit);
        UGHCommerceComponent::Authority.BindStatic(&FGHCommerceAuthority::Submit);
        UGHCoopComponent::Authority.BindStatic(&FGHCoopAuthority::Submit);
        UGHPlanetTravel::PortAuthority.BindStatic(&FGHPortAuthority::Submit);
        UGHInventoryComponent::DropAuthority.BindStatic(&FGHInventoryAuthority::Drop);
        UGHInventoryComponent::DropStockAuthority.BindStatic(&FGHInventoryAuthority::DropStock);
        UGHInventoryComponent::ChestAuthority.BindStatic(&FGHInventoryAuthority::BuildChest);
        UGHInventoryComponent::MoveAuthority.BindStatic(&FGHInventoryAuthority::Move);
        UGHInventoryComponent::SortAuthority.BindStatic(&FGHInventoryAuthority::Sort);
        UGHInventoryComponent::TransferAuthority.BindStatic(&FGHInventoryAuthority::Transfer);
        DefeatHandle = AGHTrainingBeast::Defeated.AddStatic(&FGHQuestRewards::Defeated);
        FGHRewardQueue::Resume.BindStatic(&FGHQuestRewards::Retry);
    }

    virtual void ShutdownModule() override
    {
        FTSTicker::GetCoreTicker().RemoveTicker(StopTicker);
        GH::Home::Seal.Unbind();
        GH::Home::LoadRegistry.Unbind();
        GH::Home::LoadWorld.Unbind();
        GH::Home::Save.Unbind();
        GH::Commerce::Read.Unbind();
        GH::Commerce::Trade.Unbind();
        GH::Time::Clock.Unbind();
        GH::Time::Calendar.Unbind();
        GH::Coop::Read.Unbind();
        GH::Coop::Write.Unbind();
        GH::Coop::ReadGuildLedger.Unbind();
        FGHCharacterRecord::Read.Unbind();
        FGHCharacterRecord::Write.Unbind();
        FGHCharacterRecord::FinalSaveFailed.Unbind();
        FGHCharacterRecord::FormalSave.Unbind();
        if (Store && !Store->Close())
            UE_LOG(LogTemp, Error, TEXT("无法确认角色、家园或时钟已全部保存，取消停服回执。"));
        else if (!StopFile.IsEmpty() && !FFileHelper::SaveStringToFile(TEXT("ok"), *(StopFile + TEXT(".ok")),
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
            UE_LOG(LogTemp, Error, TEXT("无法写入停服回执。"));
        Store.Reset();
        GH::Players::Identify.Unbind();
        FGHPlayerHandoff::CommitLanding.Unbind();
        FGHPlayerHandoff::Land.Unbind();
        AGHInventoryPlayerController::Persist.Unbind();
        GH::Debug::StopAuthority();
        UGHConstructionComponent::BuildAuthority.Unbind();
        UGHTerrainToolComponent::Authority.Unbind();
#if WITH_DEV_AUTOMATION_TESTS
        UGHTerrainToolComponent::TestBrush.Unbind();
#endif
        UGHJourney::Authority.Unbind();
        UGHHomeComponent::Authority.Unbind();
        UGHCommerceComponent::Authority.Unbind();
        UGHCoopComponent::Authority.Unbind();
        UGHPlanetTravel::PortAuthority.Unbind();
        UGHInventoryComponent::DropAuthority.Unbind();
        UGHInventoryComponent::DropStockAuthority.Unbind();
        UGHInventoryComponent::ChestAuthority.Unbind();
        UGHInventoryComponent::MoveAuthority.Unbind();
        UGHInventoryComponent::SortAuthority.Unbind();
        UGHInventoryComponent::TransferAuthority.Unbind();
        AGHTrainingBeast::Defeated.Remove(DefeatHandle);
        FGHRewardQueue::Resume.Unbind();
    }
private:
    FString StopFile;
    FTSTicker::FDelegateHandle StopTicker;
    TUniquePtr<FGHCharacterStore> Store;
    FDelegateHandle DefeatHandle;
};

IMPLEMENT_MODULE(FGalaxyHavenServerModule, GalaxyHavenServer);

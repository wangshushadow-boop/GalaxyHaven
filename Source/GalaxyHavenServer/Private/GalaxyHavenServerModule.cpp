#include "Modules/ModuleManager.h"
#include "Rewards/GHQuestRewards.h"
#include "Building/GHBuildAuthority.h"
#include "Debug/GHDebugAuthority.h"
#include "Building/GHConstructionComponent.h"
#include "Combat/GHTrainingBeast.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Players/GHOnlineSession.h"
#include "Players/GHCharacterRecord.h"
#include "Players/GHCharacterStore.h"
#include "Players/GHBootClock.h"
#include "Economy/GHCommerce.h"
#include "Coop/GHCoopComponent.h"
#include "Misc/CommandLine.h"
#include "Journey/GHJourneyService.h"

class FGalaxyHavenServerModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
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
        }
        GH::Players::Identify.BindStatic(&GH::Players::IdentifyPlayer);
        GH::Debug::StartAuthority();
        UGHConstructionComponent::BuildAuthority.BindStatic(&FGHBuildAuthority::Decide);
        UGHJourney::Authority.BindStatic(&FGHJourneyService::Decide);
        DefeatHandle = AGHTrainingBeast::Defeated.AddStatic(&FGHQuestRewards::Defeated);
        FGHRewardQueue::Resume.BindStatic(&FGHQuestRewards::Retry);
    }

    virtual void ShutdownModule() override
    {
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
        Store.Reset();
        GH::Players::Identify.Unbind();
        GH::Debug::StopAuthority();
        UGHConstructionComponent::BuildAuthority.Unbind();
        UGHJourney::Authority.Unbind();
        AGHTrainingBeast::Defeated.Remove(DefeatHandle);
        FGHRewardQueue::Resume.Unbind();
    }
private:
    TUniquePtr<FGHCharacterStore> Store;
    FDelegateHandle DefeatHandle;
};

IMPLEMENT_MODULE(FGalaxyHavenServerModule, GalaxyHavenServer);

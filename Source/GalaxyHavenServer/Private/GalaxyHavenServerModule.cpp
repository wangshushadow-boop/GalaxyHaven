#include "Modules/ModuleManager.h"
#include "Rewards/GHQuestRewards.h"
#include "Quest/GHGatherCredit.h"
#include "Resource/GHHarvest.h"
#include "Building/GHBuildAuthority.h"
#include "Debug/GHDebugAuthority.h"
#include "Building/GHConstructionComponent.h"
#include "Combat/GHTrainingBeast.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Players/GHOnlineSession.h"
#include "Players/GHCharacterRecord.h"
#include "Players/GHCharacterStore.h"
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
            FGHCharacterRecord::Read.BindRaw(Store.Get(), &FGHCharacterStore::Read);
            FGHCharacterRecord::Write.BindRaw(Store.Get(), &FGHCharacterStore::Write);
        }
        GH::Players::Identify.BindStatic(&GH::Players::IdentifyPlayer);
        GH::Debug::StartAuthority();
        UGHConstructionComponent::BuildAuthority.BindStatic(&FGHBuildAuthority::Decide);
        UGHJourney::Authority.BindStatic(&FGHJourneyService::Decide);
        GH::Resource::FHarvestReceipt::Admission.BindStatic(&GH::Quests::CanRecordHarvest);
        HarvestHandle = GH::Resource::FHarvestReceipt::Confirmed.AddStatic(&GH::Quests::OnHarvest);
        DefeatHandle = AGHTrainingBeast::Defeated.AddStatic(&FGHQuestRewards::Defeated);
        FGHRewardQueue::Resume.BindStatic(&FGHQuestRewards::Retry);
    }

    virtual void ShutdownModule() override
    {
        FGHCharacterRecord::Read.Unbind();
        FGHCharacterRecord::Write.Unbind();
        Store.Reset();
        GH::Players::Identify.Unbind();
        GH::Debug::StopAuthority();
        UGHConstructionComponent::BuildAuthority.Unbind();
        UGHJourney::Authority.Unbind();
        GH::Resource::FHarvestReceipt::Admission.Unbind();
        GH::Resource::FHarvestReceipt::Confirmed.Remove(HarvestHandle);
        AGHTrainingBeast::Defeated.Remove(DefeatHandle);
        FGHRewardQueue::Resume.Unbind();
    }
private:
    TUniquePtr<FGHCharacterStore> Store;
    FDelegateHandle HarvestHandle, DefeatHandle;
};

IMPLEMENT_MODULE(FGalaxyHavenServerModule, GalaxyHavenServer);

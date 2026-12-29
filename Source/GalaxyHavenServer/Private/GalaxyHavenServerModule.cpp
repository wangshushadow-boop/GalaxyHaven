#include "Modules/ModuleManager.h"
#include "Rewards/GHQuestRewards.h"
#include "Building/GHBuildAuthority.h"
#include "Debug/GHDebugAuthority.h"
#include "Building/GHConstructionComponent.h"
#include "Combat/GHTrainingBeast.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "Journey/GHOnlineSession.h"
#include "Journey/GHJourneyService.h"

class FGalaxyHavenServerModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        GH::Players::Identify.BindStatic(&GH::Journey::Server::IdentifyPlayer);
        GH::Debug::StartAuthority();
        UGHConstructionComponent::BuildAuthority.BindStatic(&FGHBuildAuthority::Decide);
        UGHJourney::Authority.BindStatic(&FGHJourneyService::Decide);
        DefeatHandle = AGHTrainingBeast::Defeated.AddStatic(&FGHQuestRewards::Defeated);
    }

    virtual void ShutdownModule() override
    {
        GH::Players::Identify.Unbind();
        GH::Debug::StopAuthority();
        UGHConstructionComponent::BuildAuthority.Unbind();
        UGHJourney::Authority.Unbind();
        AGHTrainingBeast::Defeated.Remove(DefeatHandle);
    }
private:
    FDelegateHandle DefeatHandle;
};

IMPLEMENT_MODULE(FGalaxyHavenServerModule, GalaxyHavenServer);

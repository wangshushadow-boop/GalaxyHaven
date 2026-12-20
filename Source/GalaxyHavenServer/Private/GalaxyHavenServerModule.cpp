#include "Modules/ModuleManager.h"
#include "Building/GHBuildAuthority.h"
#include "Debug/GHDebugAuthority.h"
#include "Planet/GHPlanetCharacter.h"
#include "Combat/GHTrainingBeast.h"
#include "Journey/GHJourneyService.h"

class FGalaxyHavenServerModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        GH::Debug::StartAuthority();
        AGHPlanetCharacter::BuildAuthority.BindStatic(&FGHBuildAuthority::Decide);
        UGHJourney::Authority.BindStatic(&FGHJourneyService::Decide);
        DefeatHandle = AGHTrainingBeast::Defeated.AddStatic(&FGHJourneyService::Defeated);
    }

    virtual void ShutdownModule() override
    {
        GH::Debug::StopAuthority();
        AGHPlanetCharacter::BuildAuthority.Unbind();
        UGHJourney::Authority.Unbind();
        AGHTrainingBeast::Defeated.Remove(DefeatHandle);
    }
private:
    FDelegateHandle DefeatHandle;
};

IMPLEMENT_MODULE(FGalaxyHavenServerModule, GalaxyHavenServer);

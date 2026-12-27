#include "Modules/ModuleManager.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Tests/GHJourneyBatch.h"
#endif

class FGalaxyHavenGameplayModule final : public IModuleInterface
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    TUniquePtr<FGHJourneyBatch> Batch;
    void StartupModule() override { Batch = FGHJourneyBatch::Start(); }
    void ShutdownModule() override { Batch.Reset(); }
#endif
};

IMPLEMENT_MODULE(FGalaxyHavenGameplayModule, GalaxyHavenGameplay);

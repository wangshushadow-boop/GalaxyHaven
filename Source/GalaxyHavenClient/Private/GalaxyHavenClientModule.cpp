#include "Modules/ModuleManager.h"
#include "Journey/GHCampView.h"
#include "Journey/GHJourney.h"
#include "Mount/GHMountView.h"

class FGalaxyHavenClientModule final : public IModuleInterface
{
    FDelegateHandle DisplayHandle;
    virtual void StartupModule() override
    {
        DisplayHandle = AGHFieldStation::Display.AddStatic(&GH::Camp::DrawStation);
        GH::Mount::Startup();
    }
    virtual void ShutdownModule() override
    {
        GH::Mount::Shutdown();
        AGHFieldStation::Display.Remove(DisplayHandle);
    }
};

IMPLEMENT_MODULE(FGalaxyHavenClientModule, GalaxyHavenClient);

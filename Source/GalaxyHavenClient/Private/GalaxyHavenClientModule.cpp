#include "Modules/ModuleManager.h"
#include "Journey/GHCampView.h"
#include "Journey/GHJourney.h"
#include "Mount/GHMountView.h"
#include "Planet/GHExplorerSuit.h"
#include "Combat/GHArrow.h"
#include "Debug/Bridge/GHDebugBridge.h"

class FGalaxyHavenClientModule final : public IModuleInterface
{
    FDelegateHandle DisplayHandle, ArrowHandle;
    virtual void StartupModule() override
    {
        DisplayHandle = AGHFieldStation::Display.AddStatic(&GH::Camp::DrawStation);
        ArrowHandle = AGHArrow::Appeared.AddStatic(&GH::Planet::FExplorerSuit::ShowArrow);
        GH::Mount::Startup();
        GH::Debug::StartBridge();
    }
    virtual void ShutdownModule() override
    {
        GH::Debug::StopBridge();
        GH::Mount::Shutdown();
        AGHArrow::Appeared.Remove(ArrowHandle);
        AGHFieldStation::Display.Remove(DisplayHandle);
    }
};

IMPLEMENT_MODULE(FGalaxyHavenClientModule, GalaxyHavenClient);

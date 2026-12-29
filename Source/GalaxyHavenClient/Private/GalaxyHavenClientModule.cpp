#include "Modules/ModuleManager.h"
#include "Mount/GHMountView.h"
#include "Planet/GHExplorerSuit.h"
#include "Combat/GHArrow.h"
#include "Debug/Bridge/GHDebugBridge.h"

class FGalaxyHavenClientModule final : public IModuleInterface
{
    FDelegateHandle ArrowHandle;
    virtual void StartupModule() override
    {
        ArrowHandle = AGHArrow::Appeared.AddStatic(&GH::Planet::FExplorerSuit::ShowArrow);
        GH::Mount::Startup();
        GH::Debug::StartBridge();
    }
    virtual void ShutdownModule() override
    {
        GH::Debug::StopBridge();
        GH::Mount::Shutdown();
        AGHArrow::Appeared.Remove(ArrowHandle);
    }
};

IMPLEMENT_MODULE(FGalaxyHavenClientModule, GalaxyHavenClient);

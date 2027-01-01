#include "Modules/ModuleManager.h"
#include "Building/GHConstructionComponent.h"
#include "UI/Building/GHBuildText.h"
#include "Mount/GHMountView.h"
#include "Planet/GHExplorerSuit.h"
#include "Combat/GHArrow.h"
#include "Debug/Bridge/GHDebugBridge.h"

class FGalaxyHavenClientModule final : public IModuleInterface
{
    FDelegateHandle ArrowHandle;
    virtual void StartupModule() override
    {
        UGHConstructionComponent::BuildMessage.BindStatic(&GH::Building::BuildText::Reason);
        ArrowHandle = AGHArrow::Appeared.AddStatic(&GH::Planet::FExplorerSuit::ShowArrow);
        GH::Mount::Startup();
        GH::Debug::StartBridge();
    }
    virtual void ShutdownModule() override
    {
        GH::Debug::StopBridge();
        GH::Mount::Shutdown();
        AGHArrow::Appeared.Remove(ArrowHandle);
        UGHConstructionComponent::BuildMessage.Unbind();
    }
};

IMPLEMENT_MODULE(FGalaxyHavenClientModule, GalaxyHavenClient);

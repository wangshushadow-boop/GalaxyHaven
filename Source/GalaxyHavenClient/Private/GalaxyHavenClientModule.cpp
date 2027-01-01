#include "Modules/ModuleManager.h"
#include "Mount/GHMountView.h"
#include "Planet/GHExplorerSuit.h"
#include "Combat/GHArrow.h"
#include "Debug/Bridge/GHDebugBridge.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/GHResultText.h"

class FGalaxyHavenClientModule final : public IModuleInterface
{
    FDelegateHandle ArrowHandle;
    virtual void StartupModule() override
    {
        ArrowHandle = AGHArrow::Appeared.AddStatic(&GH::Planet::FExplorerSuit::ShowArrow);
        GH::Mount::Startup();
        GH::Debug::StartBridge();
        AGHPlanetCharacter::PickupFailureText.BindStatic([](EGHResult Result)
        {
            return GH::UI::ResultText(GH::Interaction::EVerb::PickUp, Result);
        });
    }
    virtual void ShutdownModule() override
    {
        GH::Debug::StopBridge();
        AGHPlanetCharacter::PickupFailureText.Unbind();
        GH::Mount::Shutdown();
        AGHArrow::Appeared.Remove(ArrowHandle);
    }
};

IMPLEMENT_MODULE(FGalaxyHavenClientModule, GalaxyHavenClient);

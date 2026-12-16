#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <gametools/inventory/transfer.hpp>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FGalaxyHavenInventoryTransferTest,
    "GalaxyHaven.GameTools.InventoryTransfer",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGalaxyHavenInventoryTransferTest::RunTest(const FString& Parameters)
{
    using namespace gametools::inventory;
    const auto Plan = plan_transfer(5, 8, 10, 3, TransferPolicy::AllowPartial);
    TestTrue(TEXT("Part of the stack fits"), Plan.status == TransferStatus::Success);
    TestEqual(TEXT("Only two slots remain"), static_cast<int32>(Plan.quantity), 2);
    return true;
}
#endif

#include "Inventory/GHItemCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAllItemsNetworkTest, "GalaxyHaven.Network.AllItems",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHAllItemsNetworkTest::RunTest(const FString&)
{
    const double Start = FPlatformTime::Seconds();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Start, Sent = false]() mutable
    {
        using namespace GH::Pack;
        if (FPlatformTime::Seconds() - Start > 30.)
        {
            AddError(TEXT("未收到全物品背包或勘探背包换装回执"));
            return true;
        }
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Bag || !PC->GetPawn<AGHPlanetCharacter>() || !Bag->GetSnapshot().Revision) return false;
        const auto& Stock = Bag->GetSnapshot();
        const auto& Layout = Stock.Layout;
        if (Sent)
        {
            if (!Layout.SurveyEquipped()) return false;
            TestTrue(TEXT("换装保留普通背包并扩容"), Layout.Has(EEntry::Pack) && Layout.Capacity() == Cells + BonusCells);
            UE_LOG(LogTemp, Display, TEXT("NetworkAllItems OK capacity=%d"), Layout.Capacity());
            return true;
        }
        TestFalse(TEXT("沿用正常采集上限"), Stock.bFreeTerrain);
        TestFalse(TEXT("旧镐已并入钻机"), Layout.Has(EEntry::Dig));
        TestFalse(TEXT("开局仍穿普通背包"), Layout.SurveyEquipped());
        int32 Items = 0;
        for (int32 Id = 0; Id <= MAX_uint8; ++Id)
        {
            const auto Entry = EEntry(Id);
            if (Entry == EEntry::Dig || !FindItem(Entry)) continue;
            ++Items;
            const auto Material = MaterialIndex(Entry);
            const int32 Expected = Material == GH::Inventory::ResourceCount ? 1 : FMath::Max(1, Stock.Limit(Material) / 2);
            int32 Count = 0;
            for (const auto& Slot : Layout.Slots)
                if (Slot.Item() == Entry) Count += Slot.Count;
            TestEqual(FString::Printf(TEXT("物品 %d 的数量"), Id), Count, Expected);
            if (Material != GH::Inventory::ResourceCount)
                TestEqual(TEXT("材料库存与格子一致"), Stock.Quantity(Material), Count);
        }
        const int32 From = Layout.Slots.IndexOfByPredicate([](const FGHBagSlot& Slot) {
            return Slot.Item() == EEntry::SurveyPack && Slot.InstanceId != 0;
        });
        if (!TestTrue(TEXT("勘探背包有实例编号且位于普通格"), Layout.IsBagSlot(From))) return true;
        UE_LOG(LogTemp, Display, TEXT("NetworkAllItems entries=%d"), Items);
        Bag->ServerMove(From, WearSlot(EEntry::Pack), 1, Layout.Version);
        Sent = true;
        return false;
    }));
    return true;
}
#endif

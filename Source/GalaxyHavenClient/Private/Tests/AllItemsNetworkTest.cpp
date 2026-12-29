#include "Inventory/GHItemCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "UI/Inventory/GHFieldPack.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAllItemsNetworkTest, "GalaxyHaven.Network.AllItems",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHAllItemsNetworkTest::RunTest(const FString&)
{
    const double Start = FPlatformTime::Seconds();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Start, Expected = FGHBagSlot()]() mutable
    {
        using namespace GH::Pack;
        if (FPlatformTime::Seconds() - Start > 30.)
        {
            AddError(TEXT("未收到全物品背包或扩容装备换装回执"));
            return true;
        }
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Bag || !PC->GetPawn<AGHPlanetCharacter>() || !Bag->GetSnapshot().Revision) return false;
        const auto& Stock = Bag->GetSnapshot();
        const auto& Layout = Stock.Layout;
        const int32 Back = WearSlot(EEntry::Pack);
        if (Layout.Slots.Num() != Total) return false;
        FPackMemory Memory;
        if (Expected.Count)
        {
            if (Layout.Slots[Back] != Expected) return false;
            const auto* Definition = FindItem(Expected.Item());
            TestTrue(TEXT("换装保留普通背包，实际扩容与定义一致"), Layout.Has(EEntry::Pack) &&
                Definition && Layout.BonusSlots() == Definition->ExtraSlots && Layout.Capacity() == Cells + Definition->ExtraSlots);
            auto& Page = Memory.Pages[int32(EPage::Equipment)];
            Page.Refresh(EPage::Equipment, Layout);
            TestTrue(TEXT("分类页仅开放当前容量内的格位"), Page.Positions.Num() == Layout.Capacity() &&
                Layout.IsBagSlot(BagSlot(Layout.Capacity() - 1)) && !Layout.IsBagSlot(BagSlot(Layout.Capacity())));
            const int32 Blank = Page.Positions.IndexOfByPredicate([](const FPageSlot& Cell){ return Cell.Index == INDEX_NONE; });
            FSlotMove Remove{Back, INDEX_NONE, 1, Layout.Version, Blank};
            TestTrue(TEXT("装备页卸装预览保留实例与显示位置"), Blank != INDEX_NONE &&
                Remove.Prepare(Layout, EPage::Equipment, Memory) == FSlotMove::EResult::Submit &&
                Page.Positions[Blank].Instance == Expected.InstanceId);
            UE_LOG(LogTemp, Display, TEXT("NetworkAllItems OK capacity=%d"), Layout.Capacity());
            return true;
        }
        TestFalse(TEXT("沿用正常采集上限"), Stock.bFreeTerrain);
        TestTrue(TEXT("开局仍穿普通背包"), Layout.Slots[Back].Item() == EEntry::Pack && !Layout.BonusSlots());
        int32 Items = 0, LargestBonus = 0;
        EEntry Largest = EEntry::Empty;
        for (int32 Id = 0; Id <= MAX_uint8; ++Id)
        {
            const auto Entry = EEntry(Id);
            const auto* Definition = FindItem(Entry);
            if (!Definition) continue;
            if (Definition->ExtraSlots > LargestBonus)
            {
                Largest = Entry;
                LargestBonus = Definition->ExtraSlots;
            }
            ++Items;
            const auto Material = MaterialIndex(Entry);
            const int32 ExpectedCount = Material == GH::Inventory::ResourceCount ? 1 : FMath::Max(1, Stock.Limit(Material) / 2);
            int32 Count = 0;
            for (const auto& Slot : Layout.Slots)
                if (Slot.Item() == Entry) Count += Slot.Count;
            TestEqual(FString::Printf(TEXT("物品 %d 的数量"), Id), Count, ExpectedCount);
            if (Material != GH::Inventory::ResourceCount)
                TestEqual(TEXT("材料库存与格子一致"), Stock.Quantity(Material), Count);
        }
        const int32 From = Layout.Slots.IndexOfByPredicate([Largest](const FGHBagSlot& Slot) {
            return Slot.Count == 1 && Slot.InstanceId && Slot.Item() == Largest;
        });
        FSlotMove Equip{From, Back, 1, Layout.Version, INDEX_NONE};
        if (!TestTrue(TEXT("最大扩容装备有实例编号且能拖到背部穿戴位"), Layout.IsBagSlot(From) &&
            Equip.Prepare(Layout, EPage::Equipment, Memory) == FSlotMove::EResult::Submit)) return true;
        UE_LOG(LogTemp, Display, TEXT("NetworkAllItems entries=%d"), Items);
        Expected = Layout.Slots[From];
        Bag->ServerMove(From, Back, 1, Layout.Version);
        return false;
    }));
    return true;
}
#endif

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
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Start, Expected = FGHBagSlot(), Original = FGHBagSlot(),
        Memory = GH::Pack::FPackMemory{}, Blank = int32(INDEX_NONE), Revision = 0, Version = 0]() mutable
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
        const int32 Back = BackSlot;
        if (Layout.Slots.Num() != Total) return false;
        if (Expected.Count)
        {
            auto& Page = Memory.Pages[int32(EPage::Equipment)];
            const bool Removing = Blank != INDEX_NONE;
            const int32 Writes = Removing ? 2 : 1;
            if (Layout.Version < Version + Writes || Stock.Revision < Revision + Writes) return false;
            const auto* Definition = FindItem(Expected.Item());
            if (!TestTrue(TEXT("穿脱各提交一次，保留原装备实例"), Layout.Version == Version + Writes &&
                Stock.Revision == Revision + Writes && Layout.Slots.Contains(Original) && Definition)) return true;
            if (Removing)
            {
                Page.Refresh(EPage::Equipment, Layout);
                if (!TestTrue(TEXT("卸装后容量复原，分类页保留同一实例"), !Layout.Slots[Back].Count &&
                    Layout.Capacity() == Cells && Page.Positions.Num() == Cells && Page.Positions.IsValidIndex(Blank) &&
                    Page.Positions[Blank].Instance == Expected.InstanceId && Layout.IsBagSlot(Page.Positions[Blank].Index) &&
                    Layout.Slots[Page.Positions[Blank].Index] == Expected)) return true;
                UE_LOG(LogTemp, Display, TEXT("NetworkAllItems OK base=%d bonus=%d removed=1 version=%d"),
                    Cells, Definition->ExtraSlots, ItemCatalogVersion());
                return true;
            }
            if (!TestTrue(TEXT("换装实际扩容与定义一致"), Layout.Slots[Back] == Expected &&
                Layout.BonusSlots() == Definition->ExtraSlots && Layout.Capacity() == Cells + Definition->ExtraSlots)) return true;
            Page.Refresh(EPage::Equipment, Layout);
            TestTrue(TEXT("分类页仅开放当前容量内的格位"), Page.Positions.Num() == Layout.Capacity() &&
                Layout.IsBagSlot(BagSlot(Layout.Capacity() - 1)) && !Layout.IsBagSlot(BagSlot(Layout.Capacity())));
            Blank = Page.Positions.IndexOfByPredicate([](const FPageSlot& Cell){ return Cell.Index == INDEX_NONE; });
            FSlotMove Remove{Back, INDEX_NONE, 1, Layout.Version, Blank};
            if (!TestTrue(TEXT("装备页卸装预览保留实例与显示位置"), Blank != INDEX_NONE &&
                Remove.Prepare(Layout, EPage::Equipment, Memory) == FSlotMove::EResult::Submit &&
                Page.Positions[Blank].Instance == Expected.InstanceId)) return true;
            Bag->ServerMove(FGHActorIntent::From(Bag->GetOwner()), Remove.From, Remove.To, Remove.Count, Remove.Version);
            return false;
        }
        TestFalse(TEXT("沿用正常采集上限"), Stock.bFreeTerrain);
        Original = Layout.Slots[Back];
        if (!TestTrue(TEXT("独立物品夹具开局穿戴普通背包，并为卸装留出空格"),
            Original.Count == 1 && Original.InstanceId && !Layout.BonusSlots() && Layout.FreeSlot() != INDEX_NONE)) return true;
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
        Revision = Stock.Revision;
        Version = Layout.Version;
        Bag->ServerMove(FGHActorIntent::From(Bag->GetOwner()), Equip.From, Equip.To, Equip.Count, Equip.Version);
        return false;
    }));
    return true;
}
#endif

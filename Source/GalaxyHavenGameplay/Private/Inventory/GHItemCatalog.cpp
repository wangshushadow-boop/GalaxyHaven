#include "Inventory/GHItemCatalog.h"
#include "Data/GHDataTables.h"
#include "Data/GHItemRows.h"
#include "Inventory/GHHandSlots.h"
#include "Misc/CommandLine.h"

const TCHAR* GH::Inventory::MaterialName(int32 Index)
{
    if (Index < 0 || Index >= ResourceCount) return TEXT("");
    const auto* Item = GH::Pack::FindItem(GH::Pack::MaterialEntries[Index]);
    return Item ? *Item->Label : Resources[Index].Name;
}

namespace GH::Pack
{
    namespace Items
    {
        // 旧手持格、建造格和私人箱子不移动。预留每种材料各一格，避免初始化部分入包。
        constexpr int32 FirstVariantSlot = FirstBuildSlot + int32(EEntry::Block) - int32(EEntry::Foundation) + 2;
        constexpr int32 MaxStarterVariants = Cells - FirstVariantSlot - (Inventory::ResourceCount - FirstToolSlot);
        constexpr int32 FixedCount = Inventory::ResourceCount + Wearables + 1 + UE_ARRAY_COUNT(HandEntries) - 1;
        constexpr int32 FirstVariantId = 128;
        constexpr int32 LastVariantId = 191;
        static_assert(MaxStarterVariants >= 0);

        static bool Key(const FString& Value, FName& Out)
        {
            if (Value == TEXT("-")) return true;
            if (Value.IsEmpty() || Value.Len() > 64) return false;
            Out = FName(*Value);
            return !Out.IsNone();
        }

        static const TCHAR* Parse(const FGHItemRow& Row, const FItemCatalog& Profiles, FItemDefinition& Item)
        {
            const int32 Id = Row.Id;
            if (Id < 0 || Id > LastVariantId) return TEXT("Id");
            Item.Entry = EEntry(Id);
            if (Row.Label.IsEmpty() || Row.Label.Len() > 32) return TEXT("Label");
            Item.Label = Row.Label;
            Item.bStarter = Row.bStarter;

            // 旧编号与槽位绑定，不能通过配置把材料改成武器或把头盔装在其他部位。
            constexpr const TCHAR* Hands[] = {
                TEXT("-"), TEXT("Pickaxe"), TEXT("Shovel"), TEXT("Drill"), TEXT("BlockGun"), TEXT("Sword"), TEXT("Bow"), TEXT("Firearm")
            };
            constexpr const TCHAR* Slots[] = {
                TEXT("Helmet"), TEXT("Armor"), TEXT("Gloves"), TEXT("Guards"),
                TEXT("Pendant"), TEXT("Pack"), TEXT("Shield"), TEXT("Boots")
            };
            static_assert(UE_ARRAY_COUNT(Hands) == int32(EGHHeldItem::Firearm) + 1 && UE_ARRAY_COUNT(Slots) == Wearables);
            const TCHAR* RequiredSlot = TEXT("Bag");
            if (MaterialIndex(Item.Entry) != Inventory::ResourceCount)
            {
                if (Item.bStarter) return TEXT("bStarter");
            }
            else if ((Item.Entry >= EEntry::Helmet && Item.Entry <= EEntry::Boots) || Item.Entry == EEntry::SurveyPack)
            {
                const bool bSurvey = Item.Entry == EEntry::SurveyPack;
                if (bSurvey && Item.bStarter) return TEXT("bStarter");
                const int32 Index = int32(bSurvey ? EEntry::Pack : Item.Entry) - int32(EEntry::Helmet);
                RequiredSlot = Slots[Index];
                Item.Slot = Cells + Index;
            }
            else if (Item.Entry >= EEntry::Rifle && Item.Entry <= EEntry::LongPistol)
            {
                RequiredSlot = TEXT("Hand");
                Item.Hand = EGHHeldItem::Firearm;
            }
            else if (Id >= FirstVariantId && Row.Slot != TEXT("Hand"))
            {
                // 同类穿戴件复用基础外观。背包槽涉及扩容与回收，只能由原配方生成。
                for (int32 I = 0; I < Wearables; ++I)
                    if (I != int32(EEntry::Pack) - int32(EEntry::Helmet) && Row.Slot == Slots[I])
                        Item.Slot = Cells + I;
                if (Item.Slot == INDEX_NONE) return TEXT("Slot");
                RequiredSlot = Slots[Item.Slot-Cells];
            }
            else
            {
                RequiredSlot = TEXT("Hand");
                for (int32 I = 1; I < UE_ARRAY_COUNT(HandEntries); ++I)
                    if (HandEntries[I] == Item.Entry) Item.Hand = EGHHeldItem(I);
                if (Id >= FirstVariantId) Item.Hand = EGHHeldItem::Sword;
                if (Item.Hand == EGHHeldItem::Empty) return TEXT("Id");
            }
            if (Row.Slot != RequiredSlot) return TEXT("Slot");
            if (Row.Hand != Hands[int32(Item.Hand)]) return TEXT("Hand");
            if (!Key(Row.Attack, Item.Attack)) return TEXT("Attack");
            if (!Key(Row.Visual, Item.Visual)) return TEXT("Visual");
            if (Item.Hand == EGHHeldItem::Sword ? !Profiles.Weapons.Rows.Contains(Item.Attack) : !Item.Attack.IsNone())
                return TEXT("Attack");
            if (Item.Hand == EGHHeldItem::Sword || Item.Hand == EGHHeldItem::Bow)
            {
                const auto* Model = Profiles.Visuals.Find(Item.Visual);
                if (!Model || Model->Hand != Item.Hand) return TEXT("Visual");
            }
            else if (!Item.Visual.IsNone()) return TEXT("Visual");
            return nullptr;
        }
    }

    FString LoadItemRows(FItemRows& Rows, const TCHAR* Fixture)
    {
        if (FString Error = Data::Read(TEXT("Items/Items"), Rows.Items, Fixture); !Error.IsEmpty()) return Error;
        if (FString Error = Data::Read(TEXT("Items/Weapons"), Rows.Weapons); !Error.IsEmpty()) return Error;
        if (FString Error = Data::Read(TEXT("Items/RangedWeapons"), Rows.Ranged); !Error.IsEmpty()) return Error;
        return Data::Read(TEXT("Items/WeaponVisuals"), Rows.Visuals);
    }

    FString BuildItemCatalog(const FItemRows& Rows, FItemCatalog& Out)
    {
        if (Rows.Items.Num() > Items::FixedCount + Items::LastVariantId - Items::FirstVariantId + 1)
            return TEXT("Items/Items 条目过多");
        FItemCatalog Candidate;
        if (FString Error = Melee::BuildWeaponProfiles(Rows.Weapons, Candidate.Weapons); !Error.IsEmpty()) return Error;
        if (FString Error = BuildWeaponVisuals(Rows.Visuals, Candidate); !Error.IsEmpty()) return Error;
        TArray<uint32> Hashes;
        int32 Fixed = 0, Starters = 0;
        for (const auto& Row : Rows.Items)
        {
            FItemDefinition Item;
            const TCHAR* Error = Items::Parse(Row, Candidate, Item);
            if (!Error && Candidate.Items.Contains(Item.Entry)) Error = TEXT("Id 重复");
            if (int32(Item.Entry) < Items::FirstVariantId) ++Fixed;
            else if (!Error && Item.bStarter && ++Starters > Items::MaxStarterVariants)
                Error = TEXT("bStarter 初始背包容量不足");
            if (Error) return FString::Printf(TEXT("Items/Items Id=%d 字段 %s 无效"), Row.Id, Error);
            Candidate.Items.Add(Item.Entry, MoveTemp(Item));
            Hashes.Add(Data::ItemFieldsHash({*Row.Label, *Row.Slot, *Row.Hand, *Row.Attack, *Row.Visual},
                HashCombine(Row.Id, Row.bStarter)));
        }
        if (Fixed != Items::FixedCount) return TEXT("Items/Items 缺少固定编号");
        if (FString Error = BuildRangedProfiles(Rows.Ranged, Candidate); !Error.IsEmpty()) return Error;
        Candidate.Items.KeySort([](EEntry A, EEntry B){ return A < B; });
        Candidate.Version = Data::ItemTableVersion(Hashes, Candidate.Version);
        Out = MoveTemp(Candidate);
        return {};
    }

    const FItemCatalog& ItemCatalog()
    {
        static const FItemCatalog Catalog = []
        {
            const TCHAR* Fixture = nullptr;
#if WITH_DEV_AUTOMATION_TESTS
            if (FParse::Param(FCommandLine::Get(), TEXT("GHItemVariantTest"))) Fixture = TEXT("ItemVariant/Items");
#endif
            FItemCatalog Result;
            FItemRows Rows;
            FString Error = LoadItemRows(Rows, Fixture);
            if (Error.IsEmpty()) Error = BuildItemCatalog(Rows, Result);
            if (!Error.IsEmpty()) UE_LOG(LogTemp, Error, TEXT("物品目录加载失败 %s"), *Error);
            return Result;
        }();
        return Catalog;
    }

    const FItemDefinition* FindItem(EEntry Entry)
    {
        return ItemCatalog().Items.Find(Entry);
    }

    int32 ItemCatalogVersion()
    {
        return ItemCatalog().Version;
    }

    int32 WearSlot(EEntry Entry)
    {
        // 背槽也是固定布局的访问下标，目录加载失败仍然可读。穿戴提交另查版本。
        if (Entry == EEntry::Pack) return Cells + int32(EEntry::Pack) - int32(EEntry::Helmet);
        const auto* Item = FindItem(Entry);
        return Item ? Item->Slot : INDEX_NONE;
    }

    bool IsHandItem(EEntry Entry)
    {
        return HandItem(Entry) != EGHHeldItem::Empty;
    }

    void InitializeEquipment(FGHBagLayout& Bag)
    {
        int32 NextVariant = Items::FirstVariantSlot;
        for (const auto& Pair : ItemCatalog().Items)
        {
            const auto& Item = Pair.Value;
            // 保留旧镐的固定编号和槽位布局，普通挖掘已合并到钻机，不再发放镐。
            if (!Item.bStarter || Item.Entry == EEntry::Dig) continue;
            if (int32(Item.Entry) >= Items::FirstVariantId)
                Bag.Slots[NextVariant++] = FGHBagSlot(Item.Entry, 1, Bag.NextInstance++);
            else if (Item.Slot != INDEX_NONE)
                Bag.Slots[Item.Slot] = FGHBagSlot(Item.Entry, 1, Bag.NextInstance++);
            else
                Bag.Slots[FirstToolSlot + int32(Item.Hand) - 1] = FGHBagSlot(Item.Entry);
        }
    }
}

namespace GH::Data
{
    void RegisterItems(FRegistry& Registry)
    {
        Registry.Add<FGHItemRow>(TEXT("Items/Items"));
        Registry.Add<FGHWeaponRow>(TEXT("Items/Weapons"));
        Registry.Add<FGHRangedWeaponRow>(TEXT("Items/RangedWeapons"));
        Registry.Add<FGHWeaponVisualRow>(TEXT("Items/WeaponVisuals"));
    }

    FString ValidateItems()
    {
        Pack::FItemRows Rows;
        if (FString Error = Pack::LoadItemRows(Rows); !Error.IsEmpty()) return Error;
        Pack::FItemCatalog Candidate;
        return Pack::BuildItemCatalog(Rows, Candidate);
    }
}

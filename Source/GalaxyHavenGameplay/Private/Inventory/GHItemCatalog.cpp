#include "Inventory/GHItemCatalog.h"
#include "Data/GHCatalogInteger.h"
#include "Data/GHDataTables.h"
#include "Data/GHCatalogLimits.h"
#include "Data/GHItemRows.h"

namespace GH::Inventory
{
    FString MaterialSummary(TConstArrayView<int32> Amounts)
    {
        FString Items;
        for (int32 Item = 0; Item < Amounts.Num(); ++Item)
        {
            if (!Amounts[Item]) continue;
            if (!Items.IsEmpty()) Items += TEXT(" + ");
            Items += FString::Printf(TEXT("%s ×%d"), MaterialName(Item), Amounts[Item]);
        }
        return Items;
    }

    int32 MaterialCount()
    {
        return Pack::MaterialEntries().Num();
    }

    uint8 MaterialIndex(const FString& Key)
    {
        const auto* Item = Pack::FindItem(Key);
        return Item ? Item->Material : uint8(ResourceCount);
    }

    const TCHAR* MaterialName(int32 Index)
    {
        const auto Entries = Pack::MaterialEntries();
        const auto* Item = Entries.IsValidIndex(Index) ? Pack::FindItem(Entries[Index]) : nullptr;
        return Item ? *Item->Label : TEXT("");
    }
}

namespace GH::Pack
{
    namespace Items
    {
        constexpr int32 FixedCount = Inventory::BaseResourceCount + Wearables + int32(EGHHeldItem::Bow);

        static bool ValidKey(const FString& Value)
        {
            if (Value.IsEmpty() || Value.Len() > 64 || !FChar::IsAlpha(Value[0])) return false;
            for (TCHAR Ch : Value)
                if (Ch > 127 || (!FChar::IsAlnum(Ch) && Ch != TEXT('_'))) return false;
            return true;
        }

        static bool Key(const FString& Value, FName& Out)
        {
            if (Value == TEXT("-")) return true;
            if (Value.IsEmpty() || Value.Len() > 64) return false;
            Out = FName(*Value);
            return !Out.IsNone();
        }

        static const TCHAR* ApplyRule(const FString& Slot, const FGHItemRule* Rule,
            const FItemCatalog& Catalog, FItemDefinition& Item)
        {
            const bool bMaterial = Slot == TEXT("Bag");
            const bool bPack = Slot == TEXT("Pack");
            const bool bGun = Item.Hand == EGHHeldItem::Firearm;
            if (!Rule) return bMaterial || bPack || bGun ? TEXT("Rules") : nullptr;
            if (Item.Hand != EGHHeldItem::Empty && !bGun) return TEXT("Rules.Id");
            if (bGun != (Rule->GunStyle != EGHFirearmStyle::None) ||
                Rule->GunStyle >= EGHFirearmStyle::Count) return TEXT("Rules.GunStyle");
            if (!bGun && Rule->bHeavyHit) return TEXT("Rules.bHeavyHit");
            if (!ValidKey(Rule->Key) || Catalog.ByKey.Contains(Rule->Key)) return TEXT("Rules.Key");
            if (Rule->bStackable != bMaterial) return TEXT("Rules.bStackable");
            if (Rule->ExtraSlots < 0 || Rule->ExtraSlots > (bPack ? MaxBonusCells : 0))
                return TEXT("Rules.ExtraSlots");
            if ((bMaterial || Rule->ExtraSlots) && Item.bStarter) return TEXT("bStarter");
            Item.Key = Rule->Key;
            Item.GunStyle = Rule->GunStyle;
            Item.bHeavyHit = Rule->bHeavyHit;
            Item.bStackable = Rule->bStackable;
            Item.ExtraSlots = Rule->ExtraSlots;
            return nullptr;
        }

        static const TCHAR* Parse(const FGHItemRow& Row, const FItemCatalog& Profiles, FItemDefinition& Item)
        {
            const int32 Id = Row.Id;
            if (Id < 0 || Id > LastVariantId) return TEXT("Id");
            Item.Entry = EEntry(Id);
            if (!GH::Data::ValidLabel(Row.Label)) return TEXT("Label");
            Item.Label = Row.Label;
            Item.bStarter = Row.bStarter;

            // 固定编号与槽位绑定，不能通过配置把材料改成武器或把头盔装在其他部位。
            constexpr const TCHAR* Hands[] = {
                TEXT("-"), TEXT("Shovel"), TEXT("Drill"), TEXT("BlockGun"), TEXT("Sword"), TEXT("Bow"), TEXT("Firearm")
            };
            constexpr const TCHAR* Slots[] = {
                TEXT("Helmet"), TEXT("Armor"), TEXT("Gloves"), TEXT("Guards"),
                TEXT("Pendant"), TEXT("Pack"), TEXT("Shield"), TEXT("Boots")
            };
            static_assert(UE_ARRAY_COUNT(Hands) == int32(EGHHeldItem::Firearm) + 1 && UE_ARRAY_COUNT(Slots) == Wearables);
            const TCHAR* RequiredSlot = TEXT("Bag");
            const bool bVariant = Item.IsVariant();
            const bool bMaterial = Item.Entry <= EEntry::Copper ||
                (Item.Entry >= EEntry::Plank && Item.Entry <= EEntry::Brick) ||
                (bVariant && Row.Slot == TEXT("Bag"));

            if (Item.Entry >= EEntry::Helmet && Item.Entry <= EEntry::Boots)
            {
                const int32 Index = Id - int32(EEntry::Helmet);
                RequiredSlot = Slots[Index];
                Item.Slot = EWearSlot(Index);
            }
            else if (bVariant && !bMaterial && Row.Slot != TEXT("Hand"))
            {
                for (int32 I = 0; I < Wearables; ++I)
                    if (Row.Slot == Slots[I]) Item.Slot = EWearSlot(I);
                if (!Item.IsWearable()) return TEXT("Slot");
                RequiredSlot = Slots[int32(Item.Slot)];
            }
            else if (!bMaterial)
            {
                RequiredSlot = TEXT("Hand");
                if (Item.Entry == EEntry::Fill) Item.Hand = EGHHeldItem::Shovel;
                else if (Item.Entry == EEntry::Tunnel) Item.Hand = EGHHeldItem::Drill;
                else if (Item.Entry == EEntry::Gun) Item.Hand = EGHHeldItem::BlockGun;
                else if (Item.Entry == EEntry::Bow) Item.Hand = EGHHeldItem::Bow;
                else if (bVariant && Row.Hand == TEXT("Firearm")) Item.Hand = EGHHeldItem::Firearm;
                else if (Item.Entry == EEntry::Sword || bVariant) Item.Hand = EGHHeldItem::Sword;
                else return TEXT("Id");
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

    FString LoadItemRows(FItemRows& Rows, bool bVariant)
    {
#if WITH_DEV_AUTOMATION_TESTS
        // 独立测试表不占用正式物品编号、规则键、材料上限或初始格位。
        if (bVariant)
        {
            if (auto Error = Data::ReadFixture(TEXT("ItemVariant/Items"), Rows.Items); !Error.IsEmpty()) return Error;
            if (auto Error = Data::ReadFixture(TEXT("ItemVariant/Rules"), Rows.Rules); !Error.IsEmpty()) return Error;
            if (auto Error = Data::ReadFixture(TEXT("ItemVariant/Weapons"), Rows.Weapons); !Error.IsEmpty()) return Error;
            if (auto Error = Data::ReadFixture(TEXT("ItemVariant/RangedWeapons"), Rows.Ranged); !Error.IsEmpty()) return Error;
            return Data::ReadFixture(TEXT("ItemVariant/WeaponVisuals"), Rows.Visuals);
        }
#endif
        if (FString Error = Data::Read(TEXT("Items/Items"), Rows.Items); !Error.IsEmpty()) return Error;
        Rows.Rules = GetDefault<UGHItemRules>()->Rules;
        if (FString Error = Data::Read(TEXT("Items/Weapons"), Rows.Weapons); !Error.IsEmpty()) return Error;
        if (FString Error = Data::Read(TEXT("Items/RangedWeapons"), Rows.Ranged); !Error.IsEmpty()) return Error;
        return Data::Read(TEXT("Items/WeaponVisuals"), Rows.Visuals);
    }

    FString BuildItemCatalog(const FItemRows& Rows, FItemCatalog& Out)
    {
        TMap<int32, const FGHItemRule*> Rules;
        for (const auto& Rule : Rows.Rules)
        {
            if (Rules.Contains(Rule.Id)) return FString::Printf(TEXT("GHItemRules Id=%d 重复"), Rule.Id);
            Rules.Add(Rule.Id, &Rule);
        }
        FItemCatalog Candidate;
        if (FString Error = Melee::BuildWeaponProfiles(Rows.Weapons, Candidate.Weapons); !Error.IsEmpty()) return Error;
        if (FString Error = BuildWeaponVisuals(Rows.Visuals, Candidate); !Error.IsEmpty()) return Error;
        TArray<uint32> Hashes, IndexHashes;
        int32 Fixed = 0, Starters = 0;
        for (const auto& Row : Rows.Items)
        {
            FItemDefinition Item;
            const TCHAR* Error = Items::Parse(Row, Candidate, Item);
            if (!Error && Candidate.Items.Contains(Item.Entry)) Error = TEXT("Id 重复");
            if (!Error) Error = Items::ApplyRule(Row.Slot, Rules.FindRef(Row.Id), Candidate, Item);
            if (Error) return FString::Printf(TEXT("Items/Items Id=%d 字段 %s 无效"), Row.Id, Error);
            if (!Item.IsVariant()) ++Fixed;
            else if (Item.bStarter) ++Starters;
            if (!Item.Key.IsEmpty()) Candidate.ByKey.Add(Item.Key, Item.Entry);
            if (Item.bStackable || Item.Hand == EGHHeldItem::Firearm)
                IndexHashes.Add(Data::ItemFieldsHash({*Item.Key, *Row.Slot}, Row.Id));
            Hashes.Add(Data::ItemFieldsHash({*Row.Label, *Row.Slot, *Row.Hand, *Row.Attack, *Row.Visual, *Item.Key},
                HashCombine(HashCombine(Row.Id, Row.bStarter), HashCombine(Item.bStackable, Item.ExtraSlots))));
            Candidate.Items.Add(Item.Entry, MoveTemp(Item));
        }
        if (Fixed != Items::FixedCount) return TEXT("Items/Items 缺少固定编号");
        if (Candidate.ByKey.Num() != Rules.Num()) return TEXT("GHItemRules 引用了不存在的物品 Id");
        // 基础材料编号均小于扩展编号，按物品编号排序后原有下标保持不变。
        Candidate.Items.KeySort([](EEntry A, EEntry B){ return A < B; });
        if (FString Error = BuildRangedProfiles(Rows.Ranged, Candidate); !Error.IsEmpty()) return Error;
        for (auto& Pair : Candidate.Items)
        {
            auto& Item = Pair.Value;
            if (!Item.bStackable) continue;
            if (Candidate.Materials.Num() >= Inventory::ResourceCount) return TEXT("GHItemRules 材料种类超过上限");
            Item.Material = uint8(Candidate.Materials.Add(Item.Entry));
        }
        if (Starters + Candidate.Materials.Num() > MaxStarterStacks)
            return TEXT("Items/Items bStarter 初始背包容量不足");
        Candidate.IndexVersion = Data::ItemTableVersion(IndexHashes);
        Candidate.Version = Data::ItemTableVersion(Hashes, Candidate.Version);
        Out = MoveTemp(Candidate);
        return {};
    }

#if WITH_EDITOR
    static const FItemCatalog* PendingItems = nullptr;
#endif

    const FItemCatalog& ItemCatalog()
    {
#if WITH_EDITOR
        if (PendingItems) return *PendingItems;
#endif
        static const FItemCatalog Catalog = []
        {
            bool bVariant = false;
#if WITH_DEV_AUTOMATION_TESTS
            bVariant = Data::UseItemFixture();
#endif
            FItemCatalog Result;
            FItemRows Rows;
            FString Error = LoadItemRows(Rows, bVariant);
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

    const FItemDefinition* FindItem(const FString& Key)
    {
        int32 Id = INDEX_NONE;
        if (Data::ParseInteger(Key, 0, LastVariantId, Id)) return FindItem(EEntry(Id));
        const auto& Catalog = ItemCatalog();
        const auto* Entry = Catalog.ByKey.Find(Key);
        const auto* Item = Entry ? Catalog.Items.Find(*Entry) : nullptr;
        return Item && Item->Key.Equals(Key, ESearchCase::CaseSensitive) ? Item : nullptr;
    }

    TConstArrayView<EEntry> MaterialEntries()
    {
        return ItemCatalog().Materials;
    }

    Inventory::EResource MaterialIndex(EEntry Entry)
    {
        const auto* Item = FindItem(Entry);
        return Item ? Inventory::EResource(Item->Material) : Inventory::ResourceCount;
    }

    int32 ItemCatalogVersion()
    {
        return ItemCatalog().Version;
    }

    int32 ItemIndexVersion()
    {
        return ItemCatalog().IndexVersion;
    }

    bool IsHandItem(EEntry Entry)
    {
        return HandItem(Entry) != EGHHeldItem::Empty;
    }

    void ForEachStarter(TFunctionRef<void(const FItemDefinition&)> Visit)
    {
        for (const auto& Pair : ItemCatalog().Items)
            if (Pair.Value.bStarter) Visit(Pair.Value);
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

#if WITH_EDITOR
    FString ValidateItems(TFunctionRef<FString()> CheckReferences)
    {
        Pack::FItemRows Rows;
        if (FString Error = Pack::LoadItemRows(Rows); !Error.IsEmpty()) return Error;
        Pack::FItemCatalog Candidate;
        if (FString Error = Pack::BuildItemCatalog(Rows, Candidate); !Error.IsEmpty()) return Error;
        // 后续掉落、商品和配方须引用本批物品，校验退出后立即恢复正式目录。
        TGuardValue<const Pack::FItemCatalog*> Guard(Pack::PendingItems, &Candidate);
        return CheckReferences();
    }
#endif
}

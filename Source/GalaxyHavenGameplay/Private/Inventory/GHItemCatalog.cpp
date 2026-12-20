#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHHandSlots.h"
#include "Inventory/GHItemProfiles.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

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

        static const TCHAR* Parse(const TArray<FString>& V, FItemDefinition& Item)
        {
            if (V.Num() != 7) return TEXT("Fields");
            if (V[0].IsEmpty() || V[0].Len() > 3) return TEXT("Id");
            int32 Id = 0;
            for (TCHAR Digit : V[0])
            {
                if (Digit < '0' || Digit > '9') return TEXT("Id");
                Id = 10 * Id + Digit - '0';
            }
            if (Id > LastVariantId) return TEXT("Id");
            Item.Entry = EEntry(Id);
            if (V[1].IsEmpty() || V[1].Len() > 32) return TEXT("Label");
            Item.Label = V[1];
            if (V[6] != TEXT("On") && V[6] != TEXT("Off")) return TEXT("Starter");
            Item.bStarter = V[6] == TEXT("On");

            // 旧编号与槽位绑定，不能通过配置把材料改成武器或把头盔装在其他部位。
            constexpr const TCHAR* Hands[] = {
                TEXT("-"), TEXT("Pickaxe"), TEXT("Shovel"), TEXT("Drill"), TEXT("BlockGun"), TEXT("Sword"), TEXT("Bow")
            };
            constexpr const TCHAR* Slots[] = {
                TEXT("Helmet"), TEXT("Armor"), TEXT("Gloves"), TEXT("Guards"),
                TEXT("Pendant"), TEXT("Pack"), TEXT("Shield"), TEXT("Boots")
            };
            static_assert(UE_ARRAY_COUNT(Hands) == UE_ARRAY_COUNT(HandEntries) && UE_ARRAY_COUNT(Slots) == Wearables);
            const TCHAR* RequiredSlot = TEXT("Bag");
            if (MaterialIndex(Item.Entry) != Inventory::ResourceCount)
            {
                if (Item.bStarter) return TEXT("Starter");
            }
            else if ((Item.Entry >= EEntry::Helmet && Item.Entry <= EEntry::Boots) || Item.Entry == EEntry::SurveyPack)
            {
                const bool bSurvey = Item.Entry == EEntry::SurveyPack;
                if (bSurvey && Item.bStarter) return TEXT("Starter");
                const int32 Index = int32(bSurvey ? EEntry::Pack : Item.Entry) - int32(EEntry::Helmet);
                RequiredSlot = Slots[Index];
                Item.Slot = Cells + Index;
            }
            else if (Id >= FirstVariantId && V[2] != TEXT("Hand"))
            {
                // 同类穿戴件复用基础外观。背包槽涉及扩容与回收，只能由原配方生成。
                for (int32 I = 0; I < Wearables; ++I)
                    if (I != int32(EEntry::Pack) - int32(EEntry::Helmet) && V[2] == Slots[I])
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
            if (V[2] != RequiredSlot) return TEXT("Slot");
            if (V[3] != Hands[int32(Item.Hand)]) return TEXT("Hand");
            if (!Key(V[4], Item.Attack) || !Key(V[5], Item.Visual) ||
                !ValidItemProfiles(Item.Hand, Item.Attack, Item.Visual)) return TEXT("Attack/Visual");
            return nullptr;
        }

        static FItemCatalog Load()
        {
            TArray<FString> Rows = GetDefault<UGHItemSettings>()->Entries;
#if WITH_DEV_AUTOMATION_TESTS
            if (FParse::Param(FCommandLine::Get(), TEXT("GHItemVariantTest")))
            {
                TArray<FString> Extra;
                if (!FFileHelper::LoadFileToStringArray(Extra, *(FPaths::ProjectDir() / TEXT("Tests/ItemVariant.txt"))))
                {
                    UE_LOG(LogTemp, Error, TEXT("物品测试配置 Tests/ItemVariant.txt 读取失败"));
                    return {};
                }
                Rows.Append(Extra);
            }
#endif
            FItemCatalog Catalog;
            const FString Error = BuildItemCatalog(Rows, Catalog);
            if (!Error.IsEmpty()) UE_LOG(LogTemp, Error, TEXT("物品目录加载失败 %s"), *Error);
            return Catalog;
        }

        static const FItemCatalog& Get()
        {
            static const FItemCatalog Catalog = Load();
            return Catalog;
        }
    }

    FString BuildItemCatalog(TConstArrayView<FString> Rows, FItemCatalog& Out)
    {
        if (Rows.Num() > Items::FixedCount + Items::LastVariantId - Items::FirstVariantId + 1)
            return TEXT("GHItemSettings.Entries 条目过多");
        FItemCatalog Candidate;
        TArray<FString> Canonical;
        int32 Fixed = 0, Starters = 0;
        for (int32 I = 0; I < Rows.Num(); ++I)
        {
            TArray<FString> Fields;
            Rows[I].ParseIntoArray(Fields, TEXT("|"), false);
            for (auto& Field : Fields) Field.TrimStartAndEndInline();
            FItemDefinition Item;
            const TCHAR* Error = Items::Parse(Fields, Item);
            if (!Error && Candidate.Items.Contains(Item.Entry)) Error = TEXT("Id 重复");
            if (int32(Item.Entry) < Items::FirstVariantId) ++Fixed;
            else if (!Error && Item.bStarter && ++Starters > Items::MaxStarterVariants)
                Error = TEXT("Starter 初始背包容量不足");
            if (Error)
                return FString::Printf(TEXT("GHItemSettings.Entries[%d] Id=%s 字段 %s 无效"),
                    I, Fields.IsEmpty() ? TEXT("?") : *Fields[0], Error);
            Candidate.Items.Add(Item.Entry, MoveTemp(Item));
            Canonical.Add(FString::Join(Fields, TEXT("|")));
        }
        if (Fixed != Items::FixedCount) return TEXT("GHItemSettings.Entries 缺少固定编号");
        Candidate.Items.KeySort([](EEntry A, EEntry B){ return A < B; });
        Canonical.Sort();
        Candidate.Version = int32(FCrc::StrCrc32(*FString::Join(Canonical, TEXT("\n")), ItemProfilesHash()) & MAX_int32);
        if (!Candidate.Version) Candidate.Version = 1;
        Out = MoveTemp(Candidate);
        return {};
    }

    const FItemDefinition* FindItem(EEntry Entry)
    {
        return Items::Get().Items.Find(Entry);
    }

    int32 ItemCatalogVersion()
    {
        return Items::Get().Version;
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
        for (const auto& Pair : Items::Get().Items)
        {
            const auto& Item = Pair.Value;
            if (!Item.bStarter) continue;
            if (int32(Item.Entry) >= Items::FirstVariantId)
                Bag.Slots[NextVariant++] = FGHBagSlot(Item.Entry, 1, Bag.NextInstance++);
            else if (Item.Slot != INDEX_NONE)
                Bag.Slots[Item.Slot] = FGHBagSlot(Item.Entry, 1, Bag.NextInstance++);
            else
                Bag.Slots[FirstToolSlot + int32(Item.Hand) - 1] = FGHBagSlot(Item.Entry);
        }
    }
}

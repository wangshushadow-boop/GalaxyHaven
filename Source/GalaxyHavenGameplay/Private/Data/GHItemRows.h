#pragma once

#include "Combat/GHWeaponProfiles.h"
#include "Combat/GHRangedWeapons.h"
#include "Engine/DataTable.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHItemProfiles.h"
#include "Data/GHCatalogLimits.h"
#include "Misc/Crc.h"
#include <initializer_list>
#include "GHItemRows.generated.h"

USTRUCT()
struct FGHItemRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = INDEX_NONE;
    UPROPERTY() FString Label;
    UPROPERTY() FString Slot;
    UPROPERTY() FString Hand;
    UPROPERTY() FString Attack;
    UPROPERTY() FString Visual;
    UPROPERTY() bool bStarter = false;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

// 通过稳定的物品编号与 Items 行合并，正式配置和自动化变体共用同一结构。
USTRUCT()
struct FGHItemRule : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() int32 Id = INDEX_NONE;
    UPROPERTY() FString Key;
    UPROPERTY() bool bStackable = false;
    UPROPERTY() int32 ExtraSlots = 0;
    UPROPERTY() EGHFirearmStyle GunStyle = EGHFirearmStyle::None;
    UPROPERTY() bool bHeavyHit = false;
};

UCLASS(Config=Game)
class UGHItemRules final : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY(Config) TArray<FGHItemRule> Rules;
};

// 距离、半角和偏移接受常量或对应的 F10 参数键。吸血比例只接受整数基点。
USTRUCT()
struct FGHWeaponRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() FString Key;
    UPROPERTY() FString ReachCm;
    UPROPERTY() FString HalfAngleDeg;
    UPROPERTY() FString OffsetMs;
    UPROPERTY() int32 DrainBp = 0;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

// 已注册调参键按物品规则键绑定。新枪可直接配常量，无关列填 -。
USTRUCT()
struct FGHRangedWeaponRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() int32 ItemId = INDEX_NONE;
    UPROPERTY() FString Damage;
    UPROPERTY() FString IntervalMs;
    UPROPERTY() FString Capacity;
    UPROPERTY() FString ReloadMs;
    UPROPERTY() FString RangeCm;
    UPROPERTY() FString RadiusCm;
    UPROPERTY() FString HeightCm;
    UPROPERTY() FString BackToleranceDeg;
    UPROPERTY() FString Bonus;
    UPROPERTY() FString DrawMs;
    UPROPERTY() FString HoldMs;
    UPROPERTY() FString SpeedCmS;
    UPROPERTY() FString Bundle;
    UPROPERTY() FString Wood;
    UPROPERTY() FString ArrowEffect;
    UPROPERTY() FString PoisonPower;
    UPROPERTY() FString PoisonDurationMs;
    UPROPERTY() FString PoisonIntervalMs;
    UPROPERTY() FString PoisonMaxStacks;
    UPROPERTY() FString FirePower;
    UPROPERTY() FString FireDurationMs;
    UPROPERTY() FString FireIntervalMs;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

USTRUCT()
struct FGHWeaponVisualRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() FString Key;
    UPROPERTY() FString Hand;
    UPROPERTY() FString Mesh;
    UPROPERTY() FString Texture;
    UPROPERTY() float Scale = 1.f;
    UPROPERTY(VisibleAnywhere) FString Comment;
};

namespace GH::Data
{
    // 对字段分开取校验值，避开进程内 FName 索引和 DataTable 的迭代顺序。
    inline uint32 ItemFieldsHash(std::initializer_list<const TCHAR*> Fields, uint32 Seed = 0)
    {
        for (const TCHAR* Field : Fields) Seed = HashCombine(Seed, FCrc::StrCrc32(Field));
        return Seed;
    }

    inline int32 ItemTableVersion(TArray<uint32>& Hashes, uint32 Seed = 0)
    {
        Hashes.Sort();
        for (uint32 Hash : Hashes) Seed = HashCombine(Seed, Hash);
        return CatalogVersion(Seed);
    }
}

namespace GH::Melee
{
    struct FWeaponProfiles
    {
        TMap<FName, FWeaponProfile> Rows;
        int32 Version = 0;
    };
    FString BuildWeaponProfiles(TConstArrayView<FGHWeaponRow> Rows, FWeaponProfiles& Out);
}

namespace GH::Pack
{
    struct FItemRows
    {
        TArray<FGHItemRow> Items;
        TArray<FGHItemRule> Rules;
        TArray<FGHWeaponRow> Weapons;
        TArray<FGHRangedWeaponRow> Ranged;
        TArray<FGHWeaponVisualRow> Visuals;
    };

    // 物品、近战、远程与外观一起校验、发布，不与旧目录混读。
    struct FItemCatalog
    {
        TMap<EEntry, FItemDefinition> Items;
        TMap<FString, EEntry> ByKey;
        TArray<EEntry> Materials;
        Melee::FWeaponProfiles Weapons;
        TMap<EEntry, FRangedProfile> Ranged;
        int32 MagazineCount = 0;
        int32 IndexVersion = 0;
        TMap<FName, FWeaponVisual> Visuals;
        int32 Version = 0;
    };
    FString LoadItemRows(FItemRows& Rows, bool bVariant = false);
    FString BuildItemCatalog(const FItemRows& Rows, FItemCatalog& Out);
    FString BuildWeaponVisuals(TConstArrayView<FGHWeaponVisualRow> Rows, FItemCatalog& Candidate);
    FString BuildRangedProfiles(TConstArrayView<FGHRangedWeaponRow> Rows, FItemCatalog& Candidate);
    const FItemCatalog& ItemCatalog();
}

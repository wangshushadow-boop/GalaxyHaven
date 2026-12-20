#pragma once

#include "Combat/GHWeaponProfiles.h"
#include "Engine/DataTable.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHItemProfiles.h"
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

// 三项数值分别接受常量或对应的 F10 参数键。
USTRUCT()
struct FGHWeaponRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY() FString Key;
    UPROPERTY() FString ReachCm;
    UPROPERTY() FString HalfAngleDeg;
    UPROPERTY() FString OffsetMs;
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
        return FMath::Max(1, int32(Seed & MAX_int32));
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
        TArray<FGHWeaponRow> Weapons;
        TArray<FGHWeaponVisualRow> Visuals;
    };

    // 三张表一起校验、发布，导入检查与游戏启动均从同一批候选行解析引用。
    struct FItemCatalog
    {
        TMap<EEntry, FItemDefinition> Items;
        Melee::FWeaponProfiles Weapons;
        TMap<FName, FWeaponVisual> Visuals;
        int32 Version = 0;
    };
    FString LoadItemRows(FItemRows& Rows, const TCHAR* Fixture = nullptr);
    FString BuildItemCatalog(const FItemRows& Rows, FItemCatalog& Out);
    FString BuildWeaponVisuals(TConstArrayView<FGHWeaponVisualRow> Rows, FItemCatalog& Candidate);
    const FItemCatalog& ItemCatalog();
}

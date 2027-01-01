#pragma once

#include "CoreMinimal.h"

namespace GH::Data
{
    // 清单随 GameState 复制。只给生效条目计数，停用行仍逐行检查格式和引用。
    inline constexpr int32 PublicRows = 128;
    // 以下明细只参与规则解析，不向客户端逐项复制。
    inline constexpr int32 EffectRows = PublicRows * 2;
    inline constexpr int32 LootTables = PublicRows * 2;
    inline constexpr int32 LootEntriesPerTable = 64;

    inline FString CheckRows(const TCHAR* Name, int32 Count, int32 Limit = PublicRows)
    {
        return Count <= Limit ? FString() :
            FString::Printf(TEXT("%s 有 %d 条，超过上限 %d"), Name, Count, Limit);
    }

    inline int32 CatalogVersion(uint32 Hash)
    {
        return FMath::Max(1, int32(Hash & MAX_int32));
    }

    inline bool EnabledFlag(const FString& Text)
    {
        return Text == TEXT("On") || Text == TEXT("Off");
    }

    inline bool ValidLabel(const FString& Label)
    {
        return !Label.TrimStartAndEnd().IsEmpty() && Label.Len() <= 32;
    }

    inline FString RowError(const TCHAR* Table, int32 Id, const TCHAR* Field)
    {
        return FString::Printf(TEXT("%s Id=%d 字段 %s 无效"), Table, Id, Field);
    }
}

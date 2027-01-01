#pragma once

#include "Misc/Crc.h"
#include "SQLitePreparedStatement.h"

// 参数按 SQL 占位符从 1 绑定，列按 SELECT 顺序从 0 读取。失败即停，事务仍由存档层管理。
namespace GH::Sql
{
    constexpr int32 MaxRecordBytes = 16 * 1024 * 1024;
    constexpr int32 MaxHomeBytes = 16 * 1024 * 1024;
    constexpr int32 MaxCoopBytes = 1024 * 1024;

    inline bool CheckedBlob(const TArray<uint8>& Data, int32 CRC, int32 MaxBytes)
    {
        return !Data.IsEmpty() && Data.Num() <= MaxBytes &&
            uint32(CRC) == FCrc::MemCrc32(Data.GetData(), Data.Num());
    }

    inline bool AcceptBlob(const TArray<uint8>& Data, int32 MaxBytes, const TCHAR* Label, bool bAllowEmpty = false)
    {
        if (Data.Num() > MaxBytes)
        {
            UE_LOG(LogTemp, Error, TEXT("%s 数据块 %d 字节超过上限 %d，拒绝写入"), Label, Data.Num(), MaxBytes);
            return false;
        }
        return bAllowEmpty || !Data.IsEmpty();
    }

    bool Bind(FSQLitePreparedStatement& Query, const auto&... Values)
    {
        int32 Index = 0;
        return (Query.SetBindingValueByIndex(++Index, Values) && ...);
    }

    bool Prepare(FSQLitePreparedStatement& Query, FSQLiteDatabase& Db, const TCHAR* Statement, const auto&... Values)
    {
        return Query.Create(Db, Statement, ESQLitePreparedStatementFlags::None) && Bind(Query, Values...);
    }

    bool Execute(FSQLiteDatabase& Db, const TCHAR* Statement, const auto&... Values)
    {
        FSQLitePreparedStatement Query;
        return Prepare(Query, Db, Statement, Values...) && Query.Execute();
    }

    bool Read(FSQLitePreparedStatement& Query, auto&... Values)
    {
        int32 Index = 0;
        return (Query.GetColumnValueByIndex(Index++, Values) && ...);
    }
}

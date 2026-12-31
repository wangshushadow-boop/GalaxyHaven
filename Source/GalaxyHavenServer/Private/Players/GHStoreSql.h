#pragma once

#include "SQLitePreparedStatement.h"

// 参数按 SQL 占位符从 1 绑定，列按 SELECT 顺序从 0 读取。失败即停，事务仍由存档层管理。
namespace GH::Sql
{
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

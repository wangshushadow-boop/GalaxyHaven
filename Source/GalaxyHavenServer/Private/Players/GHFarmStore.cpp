#include "Players/GHCharacterStore.h"
#include "Players/GHCharacterRecord.h"
#include "Players/GHStoreSql.h"

// 一次离线补算可能跨多个批次。只准备一次语句，随角色、仓库及产权事务一起提交。
bool FGHCharacterStore::WriteFarmEvents(int32 Slot, const FGHCharacterRecord& Record)
{
    FSQLitePreparedStatement Insert;
    if (Record.FarmPlanet.IsEmpty() || !Insert.Create(Database,
        TEXT("INSERT INTO FarmLedger(player,planet,revision,seq,action,at_sec,batch,input,output,cost,recovery) ")
        TEXT("VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11)"), ESQLitePreparedStatementFlags::None)) return false;
    const int32 Recovery = Record.Planet != Record.FarmPlanet;
    int32 Seq = 0;
    for (const auto& Event : Record.FarmEvents)
    {
        const FString Action = StaticEnum<EGHFarmAction>()->GetNameStringByValue(int64(Event.Action));
        if (Action.IsEmpty() || Event.At <= 0 || Event.Batch < 0 || Event.Input < 0 || Event.Output < 0 || Event.Cost < 0 ||
            !GH::Sql::Bind(Insert, Players[Slot], Record.FarmPlanet, Record.Journal.Revision, Seq++, Action,
                Event.At, Event.Batch, Event.Input, Event.Output, Event.Cost, Recovery) || !Insert.Execute()) return false;
        Insert.Reset();
    }
    return true;
}

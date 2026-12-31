#pragma once

#include "SQLiteDatabase.h"
#include "Home/GHHomeStore.h"
#include "Players/GHBootClock.h"

struct FGHCharacterRecord;
struct FGHCommerceRequest;
struct FGHJournal;
struct FGHMarketEntry;
enum class EGHCoopTopic : uint8;
struct FGHCoopState;
struct FGHGuild;
namespace GH::Coop { struct FContext; struct FEffect; }

// 本机专服只使用一份已验证名单。客户端不能指定存档键或文件位置。
class FGHCharacterStore
{
public:
    explicit FGHCharacterStore(const FString& Names);
    ~FGHCharacterStore() { Close(); }
    bool Close()
    {
        if (!Galaxy) return true;
        const bool bSaved = Calendar.Stop(Database) && ChangedOne();
        Expiries.Close();
        Database.Close();
        Galaxy.Reset();
        return bSaved;
    }
    int64 ServerSeconds() const { return Calendar.Now(); }
    bool Read(uint32 Seed, int32 Slot, FGHCharacterRecord& Out);
    bool Write(uint32 Seed, int32 Slot, FGHCharacterRecord Record);
    bool SealHome(const GH::Home::FDeed& Site);
    bool LoadHomes(uint32 Seed, GH::Home::FRegistry& Out);
    bool ReadWorld(uint32 Seed, const GH::Home::FDeed& Site, TArray<uint8>& Out);
    bool CommitHome(uint32 Seed, int32 Slot, FGHCharacterRecord& Record, const GH::Home::FCommit& Change);
    bool ReadCoop(uint32 Seed, EGHCoopTopic Topic, FGHCoopState& Out);
    bool ReadGuildLedger(uint32 Seed, int32 Slot, int32 Page, FGHGuild& View);
    bool WriteCoop(uint32 Seed, EGHCoopTopic Topic, FGHCoopState& Next, int32 Slot,
        const GH::Coop::FContext& Context, const GH::Coop::FEffect& Effect, FGHCharacterRecord* Record);
    bool ReadMarket(uint32 Seed, int32 Slot, const FString& Planet, TArray<FGHMarketEntry>& Out);
    FString TradeMarket(uint32 Seed, int32 Slot, const FString& Planet, const FGHCommerceRequest& Request,
        FGHCharacterRecord& Record, const FGHJournal& Live);
private:
    friend class FGHSaveIsolation;
    bool OpenFiles(const FString& Dir, uint32 Seed);
    bool OpenGuildLedger();
    bool WriteGuildLedger(const FGHGuild& Guild, int64 Revision);
    static bool SerializeRecord(FArchive& Stream, UScriptStruct* Type, void* Data);
    static bool SerializeCoop(FArchive& Stream, EGHCoopTopic Topic, FGHCoopState& Data);
    bool ChangedOne();
    bool CommitChange(uint32 Seed, int32 Slot, FGHCharacterRecord* Record, TFunction<bool()> Change = {});
    bool WriteFarmEvents(int32 Slot, const FGHCharacterRecord& Record);
    bool CreateMarket(bool bInterrupted);
    bool CreateHomes(bool bInterrupted);
    bool OpenMarket(uint32 Seed, int32 Slot, int64 Now);
    GH::Time::FServerCalendar Calendar;
    bool WriteRow(int32 Slot, FGHCharacterRecord& Record);
    FSQLiteDatabase Database;
    FSQLiteDatabase Expiries;
    TArray<FString> Players;
    bool Open(uint32 Seed);
    TOptional<uint32> Galaxy;
};

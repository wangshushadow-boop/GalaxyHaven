#pragma once

#include "SQLiteDatabase.h"
#include "Home/GHHomeStore.h"

struct FGHCharacterRecord;
struct FGHCommerceRequest;
struct FGHJournal;
struct FGHMarketEntry;

// 本机专服只使用一份已验证名单。客户端不能指定存档键或文件位置。
class FGHCharacterStore
{
public:
    explicit FGHCharacterStore(const FString& Names);
    ~FGHCharacterStore()
    {
        if (!Galaxy) return;
        Expiries.Close();
        Database.Close();
    }
    bool Read(uint32 Seed, int32 Slot, FGHCharacterRecord& Out);
    bool Write(uint32 Seed, int32 Slot, FGHCharacterRecord Record);
    bool SealHome(const GH::Home::FDeed& Site);
    bool LoadHomes(uint32 Seed, GH::Home::FRegistry& Out);
    bool ReadWorld(uint32 Seed, const GH::Home::FDeed& Site, TArray<uint8>& Out);
    bool CommitHome(uint32 Seed, int32 Slot, FGHCharacterRecord& Record, const GH::Home::FCommit& Change);
    bool ReadMarket(uint32 Seed, int32 Slot, const FString& Planet, TArray<FGHMarketEntry>& Out);
    FString TradeMarket(uint32 Seed, int32 Slot, const FString& Planet, const FGHCommerceRequest& Request,
        FGHCharacterRecord& Record, const FGHJournal& Live);
private:
    bool ChangedOne();
    bool CommitChange(uint32 Seed, int32 Slot, FGHCharacterRecord& Record, TFunction<bool()> Change = {});
    bool WriteFarmEvents(int32 Slot, const FGHCharacterRecord& Record);
    bool OpenMarket(uint32 Seed, int32 Slot);
    bool bMarketReady = false;
    bool WriteRow(int32 Slot, FGHCharacterRecord& Record);
    bool OpenHomeExpiry(const FString& File);
    FSQLiteDatabase Database;
    FSQLiteDatabase Expiries;
    TArray<FString> Players;
    bool Open(uint32 Seed);
    TOptional<uint32> Galaxy;
};

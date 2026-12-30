#pragma once

#include "SQLiteDatabase.h"

struct FGHCharacterRecord;

// 本机专服只使用一份已验证名单。客户端不能指定存档键或文件位置。
class FGHCharacterStore
{
public:
    explicit FGHCharacterStore(const FString& Names);
    ~FGHCharacterStore() { if (Galaxy) Database.Close(); }
    bool Read(uint32 Seed, int32 Slot, FGHCharacterRecord& Out);
    bool Write(uint32 Seed, int32 Slot, FGHCharacterRecord Record);
private:
    FSQLiteDatabase Database;
    TArray<FString> Players;
    bool Open(uint32 Seed);
    TOptional<uint32> Galaxy;
};

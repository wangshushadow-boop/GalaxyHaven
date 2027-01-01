#pragma once

class AGHInventoryPlayerController;
class AGHHomeScene;
struct FGHInventorySnapshot;
struct FGHJournal;
struct FGHPlayerSlot;
struct FGHGalaxyHost;

// 到站先提交候选归属，地形与建筑追平后才分配角色。重试落点不会再次结算航班。
class FGHPlayerAuthority
{
public:
    static bool CommitLanding(AGHInventoryPlayerController& PC);
    static bool Land(AGHInventoryPlayerController& PC, AGHHomeScene& Scene);
    static bool Save(AGHInventoryPlayerController& PC, const FGHInventorySnapshot& Bag, const FGHJournal& Journal, bool bForce);
private:
    static bool Persist(FGHGalaxyHost& Host, AGHInventoryPlayerController& PC, const FGHPlayerSlot& Slot,
        const FGHInventorySnapshot& Bag, const FGHJournal& Journal, bool bForce);
};

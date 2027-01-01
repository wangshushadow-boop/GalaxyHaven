#pragma once

#include "CoreMinimal.h"
#include "GHPlayerIdentity.generated.h"

class AActor;
struct FGHActorAuthority;
struct FGHInventorySnapshot;
struct FGHJournal;
class UNetConnection;
class APlayerController;

// 角色、物资与格位可独立变化。一次柜台操作必须基于同一份预览。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHAssetVersion
{
    GENERATED_BODY()
    FGHAssetVersion() = default;
    FGHAssetVersion(const FGHJournal& Log, const FGHInventorySnapshot& Bag);
    UPROPERTY() int32 Journal = 0;
    UPROPERTY() int32 Inventory = 0;
    UPROPERTY() int32 Layout = 0;
    bool operator==(const FGHAssetVersion&) const = default;
};

namespace GH::Players
{
    // 本机地址只限制开发凭据的使用范围。玩家编号必须由专服验证后给出。
    GALAXYHAVENGAMEPLAY_API bool IsLoopback(UNetConnection* Connection);
    // 现场尚未改变，候选写入失败时由调用方放弃本次操作。
    GALAXYHAVENGAMEPLAY_API bool SaveCandidate(AActor* Owner, const FGHInventorySnapshot& Bag, const FGHJournal& Journal);
    GALAXYHAVENGAMEPLAY_API bool SaveCandidate(const FGHActorAuthority& Author, const FGHInventorySnapshot& Bag);
    // 成功回执或公共物品交接前先保存角色。写入失败时关闭会话，下一次从已提交状态恢复。
    GALAXYHAVENGAMEPLAY_API bool CommitCharacter(const FGHActorAuthority& Author);
    DECLARE_DELEGATE_RetVal_TwoParams(int32, FIdentify, const APlayerController&, const FString&);
    extern GALAXYHAVENGAMEPLAY_API FIdentify Identify;
}

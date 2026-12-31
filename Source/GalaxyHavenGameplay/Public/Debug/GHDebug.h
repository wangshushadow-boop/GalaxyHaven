#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Subsystems/WorldSubsystem.h"
#include "Action/GHActorIntent.h"
#include "Debug/GHParamId.h"
#include "GHDebug.generated.h"

UENUM()
enum class EGHOfferField : uint8
{
    None, BuyPrice, SellPrice, BuyQuantity, SellQuantity, WorkOutput, WorkDuration, WorkInput, CraftInput, FacilityInput
};

namespace GH::Debug
{
    using P = EGHParam;
    inline constexpr int32 MaxBatchChanges = 64;

    struct FDef
    {
        P Id;
        const TCHAR* Key;
        const TCHAR* Label;
        const TCHAR* Domain;
        const TCHAR* Unit;
        // 业务键无内建数值，统一从 DataTable 取得基线。
        TOptional<double> Setting;
        double Min, Max, Step;
        bool Integer;
        const TCHAR* Policy;
        EGHOfferField Field = EGHOfferField::None;
        const TCHAR* Material = nullptr;
        bool Business() const { return !Setting.IsSet(); }
        bool Local() const { return FCString::Strcmp(Policy, TEXT("本机")) == 0; }
        bool SameDomain(const FDef& Other) const { return !FCString::Strcmp(Domain, Other.Domain); }
        bool SameGroup(const FDef& Other) const { return SameDomain(Other) && !FCString::Strcmp(Policy, Other.Policy); }
        bool ParseConstant(const FString& Text, double& Value) const
        {
            return Text.IsNumeric() && LexTryParseString(Value, *Text) && Accepts(Value);
        }
        bool Accepts(double Value) const
        {
            return FMath::IsFinite(Value) && Value >= Min && Value <= Max &&
                (!Integer || FMath::FloorToDouble(Value) == Value);
        }
    };
    GALAXYHAVENGAMEPLAY_API TConstArrayView<FDef> Definitions();
    inline bool Valid(P Id) { return uint16(Id) < Definitions().Num(); }
    GALAXYHAVENGAMEPLAY_API const FDef* Find(const FString& Key);
    GALAXYHAVENGAMEPLAY_API const FDef& Def(P Id);
    GALAXYHAVENGAMEPLAY_API bool Enabled();
    GALAXYHAVENGAMEPLAY_API bool Persistent(P Id);
    GALAXYHAVENGAMEPLAY_API double Read(const UWorld* World, P Id);
}

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHDebugChange
{
    GENERATED_BODY()
    UPROPERTY() uint16 Index = 0;
    UPROPERTY() double Value = 0;
    UPROPERTY() bool Reset = false;
    FGHDebugChange() = default;
    FGHDebugChange(EGHParam Id, double InValue, bool bReset=false)
        : Index(uint16(Id)), Value(InValue), Reset(bReset) {}
    EGHParam Id() const { return EGHParam(Index); }
    bool operator==(const FGHDebugChange&) const = default;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHDebugBatch
{
    GENERATED_BODY()
    UPROPERTY() int32 Session = 0;
    UPROPERTY() int32 Request = 0;
    UPROPERTY() int32 Base = 0;
    UPROPERTY() TArray<FGHDebugChange> Changes;
    UPROPERTY() FString Command;
    UPROPERTY() int32 Target = -1;
    UPROPERTY() FGHActorIntent Actor;
    UPROPERTY() double Argument = 0;
    bool operator==(const FGHDebugBatch&) const = default;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHDebugReply
{
    GENERATED_BODY()
    UPROPERTY() int32 Session = 0;
    UPROPERTY() int32 Request = 0;
    UPROPERTY() int32 Revision = 0;
    UPROPERTY() bool bReplay = false;
    UPROPERTY() FString Status;
    UPROPERTY() FString Detail;
    UPROPERTY() TArray<FGHDebugChange> Values;
    bool Ok() const { return Status == TEXT("Applied") || Status == TEXT("Unchanged"); }
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHDebugSnapshot
{
    GENERATED_BODY()
    // 顺序编号只在同一套参数定义内有意义。普通联机快照的 Session 始终为零。
    UPROPERTY() uint32 Schema = 0;
    UPROPERTY() int32 Session = 0;
    UPROPERTY() TArray<FGHDebugChange> Values;
    UPROPERTY() TArray<int32> Revisions;
    UPROPERTY() TArray<double> Baselines;
    // 只传服务端实际采用的共享 INI 键，本机设置和文件内容留在各端。
    UPROPERTY() TArray<uint16> ProjectKeys;
    UPROPERTY() bool bPractice = false;
};

// 仅保存本世界的数值。每个参数的 Revision 为其所属领域的版本。
UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHDebugTuning : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override
    {
        return Type == EWorldType::Game || Type == EWorldType::PIE || Type == EWorldType::GamePreview;
    }
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    double Get(EGHParam Id) const { return Values[uint16(Id)]; }
    double Baseline(EGHParam Id) const { return Defaults[uint16(Id)]; }
    int32 Revision(EGHParam Id) const { return Revisions[uint16(Id)]; }
    bool HasOverride(EGHParam Id) const { return Overridden[uint16(Id)]; }
    bool UsesProjectFile(EGHParam Id) const { return FromProject[uint16(Id)]; }
    bool PracticeEnabled() const { return bPractice; }
    template<class T> T Configured(EGHParam Id, T Fallback) const
    {
        const auto* Value = Project.Find(Id);
        return Value ? static_cast<T>(*Value) : Fallback;
    }
    double SavedDefault(EGHParam Id) const
    {
        const auto* Value = Saved.Find(Id);
        return Value ? *Value : Baseline(Id);
    }
    void SetBaseline(EGHParam Id, double Value);
    FGHDebugReply Apply(const FGHDebugBatch& Batch, bool bLocal, bool bPreview=false);
    FGHDebugSnapshot Snapshot(int32 Session) const;
    bool Receive(const FGHDebugSnapshot& State);
    bool ReceivePatch(int32 Version, TConstArrayView<FGHDebugChange> Changes);
    DECLARE_MULTICAST_DELEGATE_OneParam(FChanged, EGHParam);
    FChanged Changed;
private:
    friend class UGHDebugComponent;
    FString LoadProject();
    FString SaveProject();
    FString ValidateRules(TConstArrayView<double> Candidate, const TBitArray<>& Seen, UWorld* World) const;
    void PublishDomain(const GH::Debug::FDef& First, int32 Version, TConstArrayView<EGHParam> Dirty);
    // 本局基线与本次保存的下局默认值分开，避免修改专服已发布的版本。
    TMap<EGHParam, double> Project, Saved;
    FString SourceText;
    bool bLoadFailed = false;
    TArray<double> Defaults, Values;
    TArray<int32> Revisions;
    TBitArray<> Overridden;
    TBitArray<> FromProject;
    bool bPractice = false;
};

UCLASS()
class GALAXYHAVENGAMEPLAY_API UGHDebugComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UGHDebugComponent();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    UGHDebugTuning* Tuning() const;
    bool CanWrite() const { return bWriter && Session != 0; }
    FString SaveDefaults();
    int32 SessionId() const { return Session; }
    int32 Submit(const TArray<FGHDebugChange>& Changes, int32 Base = INDEX_NONE);
    int32 Command(const FString& Name, int32 Target, const FGHActorIntent& Actor, double Argument);
    void Inspect(AGHPlanetCharacter& Pawn);
    const FGHActorIntent& Inspected() const { return Selection; }
    const FGHDebugReply& Last() const { return LastReply; }
    DECLARE_MULTICAST_DELEGATE_OneParam(FReceipt, const FGHDebugReply&);
    FReceipt Receipt;

    // 仅专服模块绑定裁决。授权成功后由该模块维护每连接的请求记录。
    DECLARE_DELEGATE_RetVal_TwoParams(bool, FAuthorize, UGHDebugComponent&, const FString&);
    DECLARE_DELEGATE_RetVal_TwoParams(FGHDebugReply, FDecide, UGHDebugComponent&, const FGHDebugBatch&);
    DECLARE_DELEGATE_OneParam(FClosed, UGHDebugComponent&);
    static FAuthorize Authorize;
    static FDecide Decide;
    static FClosed Closed;
    UFUNCTION(Server, Reliable) void ServerHello(const FString& Ticket);
    UFUNCTION(Server, Reliable) void ServerApply(const FGHDebugBatch& Batch);
    UFUNCTION(Server, Reliable) void ServerRefresh(int32 ExpectedSession);
    UFUNCTION(Client, Reliable) void ClientPatch(int32 ExpectedSession, int32 Version, const TArray<FGHDebugChange>& Changes);
    UFUNCTION(Client, Reliable) void ClientSnapshot(const FGHDebugSnapshot& State, bool bWritable);
    UFUNCTION(Client, Reliable) void ClientReply(const FGHDebugReply& Reply);
private:
    UFUNCTION(Server, Reliable) void ServerInspect(AGHPlanetCharacter* Pawn);
    UFUNCTION(Client, Reliable) void ClientInspected(const FGHActorIntent& Actor);
    FGHActorIntent Selection;
    int32 Session = 0;
    int32 Sequence = 0;
    double RefreshAfter = 0;
    bool bWriter = false;
    FGHDebugReply LastReply;
};

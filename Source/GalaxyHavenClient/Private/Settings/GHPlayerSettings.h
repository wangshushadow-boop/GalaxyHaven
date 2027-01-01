#pragma once

#include "Settings/GHOptionTypes.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "GHPlayerSettings.generated.h"

// 偏好归本地玩家所有。只从项目配置取默认值，不写回调参表，也不参与网络复制。
UCLASS()
class UGHPlayerSettings final : public ULocalPlayerSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    static UGHPlayerSettings* For(const UWorld* World);
    int32 SelectedDash = 0; // 本地玩家本次运行的快捷选择，换星保留，技能归属仍以服务端为准。
    double Get(GH::Options::EId Id) const;
    bool On(GH::Options::EId Id) const { return Get(Id)!=0; }
    double ComfortScale() const 
    {
        const double Level = Get(GH::Options::EId::Comfort);
        return Level == 0 ? 1. : Level == 1 ? .3 : 0.;
    }
    bool English() const { return On(GH::Options::EId::Language); }
    bool Set(GH::Options::EId Id, double Value, bool bSave=true);
    bool Modified(GH::Options::EId Id) const;
    void Reset(GH::Options::EId Id);
    void ResetPage(GH::Options::EPage Page);
    const GH::Options::FWindowLayout* WindowLayout(FName Id) const { return WindowLayouts.Find(Id); }
    void SetWindowLayout(FName Id, const GH::Options::FWindowLayout& Layout);
    void ResetWindowLayouts();
    bool Flush();
    bool Failed() const { return bFailed; }
    static FInputChord MakeChord(FKey Key, const FModifierKeysState& Mods);
    FKey Resolve(FKey Key, const FModifierKeysState& Mods) const;
    FText ChordLabel(const FInputChord& Chord) const;
    FText Label(FKey Logical) const;
    FText Hint(const FText& Text,bool bAlways=false) const;
    const FInputChord& Binding(int32 Slot) const { return Bindings[Slot]; }
    int32 Conflict(const FInputChord& Chord) const;
    bool UsesModifier(FKey Key) const;
    bool Bind(int32 Slot, const FInputChord& Chord, bool bReplace=false);
    bool ResetAction(int32 Index, bool bReplace=false);
private:
    FString Path;
    TArray<TOptional<double>> Overrides;
    TMap<FName,GH::Options::FWindowLayout> WindowLayouts;
    TArray<FInputChord> Bindings;
    bool bDirty = false, bFailed = false;
    void ApplyLanguage();
    void DefaultKeys();
};

#include "Debug/GHDebug.h"
#include "Data/GHDataTables.h"
#include "HAL/FileManager.h"
#include "Journey/GHJourneyPlans.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include <charconv>
#include <filesystem>

namespace GH::Debug
{
    bool Persistent(P Id)
    {
        return Id < P::Count && !Def(Id).Business() &&
            Id != P::FrameCap && Id != P::NetDelay && Id != P::NetVariance &&
            Id != P::NetLoss && Id != P::InspectShot;
    }

    static FString ProjectFile()
    {
#if WITH_DEV_AUTOMATION_TESTS
        // 联机回归只读写本次用例的副本，不能改动开发者的工作区。
        FString Test;
        FGuid Id;
        if (FApp::IsUnattended() && FParse::Value(FCommandLine::Get(), TEXT("GHTestTuning="), Test) &&
            FGuid::ParseExact(Test, EGuidFormats::Digits, Id))
            return FPaths::ProjectSavedDir() / TEXT("Automation") / Id.ToString() / TEXT("DefaultTuning.ini");
#endif
        return FPaths::ProjectConfigDir() / TEXT("DefaultTuning.ini");
    }
}

static FString ParseProjectTuning(const FString& SourceText, TArray<double>& Candidate, TBitArray<>& Seen)
{
    using namespace GH::Debug;
    TArray<FString> Lines;
    SourceText.ParseIntoArrayLines(Lines, true);
    if (Lines.IsEmpty() || Lines[0].TrimStartAndEnd() != TEXT("[Tuning]")) return TEXT("缺少 [Tuning]");
    for (int32 I = 1; I < Lines.Num(); ++I)
    {
        FString Key, Text;
        if (!Lines[I].Split(TEXT("="), &Key, &Text)) return FString::Printf(TEXT("第 %d 行格式错误"), I+1);
        Key.TrimStartAndEndInline();
        const auto* D = Find(Key);
        if (D && D->Business())
        {
            UE_LOG(LogTemp, Warning, TEXT("DefaultTuning.ini 忽略旧业务键 %s，默认值来自 Tuning/Business.csv"), D->Key);
            continue;
        }
        if (!D || !Persistent(D->Id) || Seen[uint16(D->Id)]) return TEXT("未知、临时或重复的参数 ") + Key;
        Text.TrimStartAndEndInline();
        const auto Number = StringCast<ANSICHAR>(*Text);
        const auto* End = Number.Get() + Number.Length();
        double Value = 0;
        const auto Parsed = std::from_chars(Number.Get(), End, Value);
        if (Parsed.ec != std::errc{} || Parsed.ptr != End || !FMath::IsFinite(Value) || Value < D->Min || Value > D->Max ||
            (D->Integer && FMath::FloorToDouble(Value) != Value)) return TEXT("参数类型或范围错误 ") + Key;
        Seen[uint16(D->Id)] = true;
        Candidate[uint16(D->Id)] = Value;
    }
    return {};
}

FString GH::Data::ValidateProjectCapacity(const FString& Settings)
{
    // 保存时会话内临时调低的单价或用料不随 INI 落盘。按下次启动的 CSV 重新核对。
    TArray<double> Candidate = ParameterDefaults();
    TBitArray<> Seen(false, Candidate.Num());
    if (auto Error = ParseProjectTuning(Settings, Candidate, Seen); !Error.IsEmpty()) return Error;
    return Journey::Validate(Candidate, Seen, nullptr);
}

FString GH::Data::ValidateStoredCapacity()
{
    FString Settings;
    if (!FFileHelper::LoadFileToString(Settings, *Debug::ProjectFile())) return TEXT("无法读取 DefaultTuning.ini");
    auto Error = ValidateProjectCapacity(Settings);
    return Error.IsEmpty() ? FString() : TEXT("DefaultTuning.ini ") + Error;
}

FString UGHDebugTuning::LoadProject()
{
    using namespace GH::Debug;
    if (!FFileHelper::LoadFileToString(SourceText, *ProjectFile())) return TEXT("无法读取默认配置");
    TArray<double> Candidate = Defaults;
    TBitArray<> Seen(false, Defaults.Num());
    if (auto Error = ParseProjectTuning(SourceText, Candidate, Seen); !Error.IsEmpty()) return Error;
    if (auto Error = ValidateRules(Candidate, Seen, nullptr); !Error.IsEmpty()) return Error;
    for (TConstSetBitIterator<> It(Seen); It; ++It)
        Project.Add(P(It.GetIndex()), Candidate[It.GetIndex()]);
    Defaults = MoveTemp(Candidate);
    Values = Defaults;
    return {};
}

FString UGHDebugComponent::SaveDefaults()
{
    if (!GH::Debug::Enabled() || !CanWrite() || GetNetMode() != NM_Client ||
        FPlatformProperties::RequiresCookedData() || !Tuning()) return TEXT("仅本机开发联调的授权客户端可保存配置");
    return Tuning()->SaveProject();
}

FString UGHDebugTuning::SaveProject()
{
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
    return TEXT("此构建禁止写入默认配置");
#else
    using namespace GH::Debug;
    if (bLoadFailed) return TEXT("启动时默认配置无效，请先修复文件并重启");
    const FString Path = FPaths::ConvertRelativePathToFull(ProjectFile());
    FString Current;
    if (!FFileHelper::LoadFileToString(Current, *Path) || !Current.Equals(SourceText, ESearchCase::CaseSensitive))
        return TEXT("配置已被外部修改或无法读取，请核对文件后重启");
    // 保留没有调过的键。场景、控制台和启动参数提供的动态基线不写入仓库。
    auto Next = Saved;
    bool bChanged = false;
    for (const auto& D : Definitions())
    {
        if (!Persistent(D.Id) || Get(D.Id) == SavedDefault(D.Id)) continue;
        Next.Add(D.Id, Get(D.Id));
        bChanged = true;
    }
    if (!bChanged) return {};
    TArray<FString> Entries;
    for (const auto& D : Definitions())
    {
        if (!Persistent(D.Id)) continue;
        const double* Value = Next.Find(D.Id);
        if (!Value) Value = Project.Find(D.Id);
        if (!Value) continue;
        char Number[64]{};
        const auto Result = std::to_chars(Number, Number + sizeof(Number) - 1, *Value);
        if (Result.ec != std::errc{}) return TEXT("无法格式化参数 ") + FString(D.Key);
        Entries.Add(FString::Printf(TEXT("%s=%s\n"), D.Key, UTF8_TO_TCHAR(Number)));
    }
    Entries.Sort();
    const FString Content = TEXT("[Tuning]\n") + FString::Join(Entries, TEXT(""));
    if (Content != Current)
    {
        if (auto Error = GH::Data::ValidateProjectCapacity(Content); !Error.IsEmpty()) return Error;
        const FString Temp = Path + TEXT(".") + FGuid::NewGuid().ToString() + TEXT(".tmp");
        const bool bWritten = FFileHelper::SaveStringToFile(Content, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        // IFileManager::Move 在替换前会先删除旧文件。同目录 rename 失败时保留原文件。
        std::error_code Error;
        if (bWritten) std::filesystem::rename(*Temp, *Path, Error);
        if (!bWritten || Error)
        {
            IFileManager::Get().Delete(*Temp);
            return TEXT("写入 Config/DefaultTuning.ini 失败，请检查权限或文件占用");
        }
        SourceText = Content;
    }
    Saved = MoveTemp(Next);
    return {};
#endif
}

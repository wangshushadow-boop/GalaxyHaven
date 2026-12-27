#include "Building/GHBlueprintLibrary.h"
#include "Dom/JsonObject.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace GH::Building
{
    namespace
    {
        // 设计为 Base64，另留标题和 JSON 元数据空间。
        constexpr int32 FileLimit = (MaxDesignBytes + 2) / 3 * 4 + 1024;
        constexpr int32 EntryLimit = 32;

        TArray<FGuid> EntryIds(const FString& Folder)
        {
            TArray<FString> Names;
            IFileManager::Get().FindFiles(Names, *(Folder / TEXT("*.json")), true, false);
            TSet<FGuid> Unique;
            for (const FString& Name : Names)
            {
                FGuid Id;
                if (!FGuid::ParseExact(FPaths::GetBaseFilename(Name), EGuidFormats::Digits, Id) || !Id.IsValid()) continue;
                Unique.Add(Id);
            }
            auto Ids = Unique.Array();
            Ids.Sort();
            return Ids;
        }

        bool ValidTitle(const FString& Name)
        {
            if (Name.IsEmpty() || Name.Len() > 32 || Name.TrimStartAndEnd() != Name) return false;
            for (const TCHAR Ch : Name)
                if (FChar::IsControl(Ch)) return false;
            return true;
        }

        // 只接受一层对象。先拒绝重复键，再使用 DOM，避免同名字段被静默覆盖。
        bool FlatObject(const FString& Json)
        {
            auto Reader = TJsonReaderFactory<>::Create(Json);
            EJsonNotation Token;
            if (!Reader->ReadNext(Token) || Token != EJsonNotation::ObjectStart) return false;
            TSet<FString> Keys;
            while (Reader->ReadNext(Token))
            {
                if (Token == EJsonNotation::ObjectEnd)
                    return Keys.Num() == 6 && !Reader->ReadNext(Token) && Reader->GetErrorMessage().IsEmpty();
                if (Token != EJsonNotation::Number && Token != EJsonNotation::String) return false;
                const FString& Key = Reader->GetIdentifier();
                if (Keys.Num() >= 6 || Key.IsEmpty() || Keys.Contains(Key)) return false;
                Keys.Add(Key);
            }
            return false;
        }

        bool ReadEntry(const FString& Filename, FGuid Id, FBlueprintEntry& Out, TArray<uint8>* Encoded = nullptr)
        {
            const auto Reject = [Id](const TCHAR* Reason)
            {
                UE_LOG(LogTemp, Log, TEXT("跳过本地构件 %s，%s"), *Id.ToString(), Reason);
                return false;
            };
            TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Filename));
            if (!File) return Reject(TEXT("无法打开文件"));
            if (File->TotalSize() <= 0 || File->TotalSize() > FileLimit) return Reject(TEXT("文件为空或超出大小限制"));
            TArray<uint8> Buffer;
            Buffer.SetNumUninitialized(int32(File->TotalSize()));
            File->Serialize(Buffer.GetData(), Buffer.Num());
            if (File->IsError() || Buffer.Contains(0)) return Reject(TEXT("读取失败或文件包含空字符"));
            const FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR*>(Buffer.GetData()), Buffer.Num());
            const FString Json(Decoded.Length(), Decoded.Get());
            const FTCHARToUTF8 Utf8(*Json);
            if (Utf8.Length() != Buffer.Num() || FMemory::Memcmp(Utf8.Get(), Buffer.GetData(), Buffer.Num()))
                return Reject(TEXT("UTF-8 编码无效"));

            TSharedPtr<FJsonObject> Object;
            if (!FlatObject(Json) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object))
                return Reject(TEXT("JSON 结构无效"));
            for (const TCHAR* Key : {TEXT("version"), TEXT("revision"), TEXT("digest")})
                if (!Object->HasTypedField<EJson::Number>(Key)) return Reject(TEXT("数字字段缺失或类型错误"));
            for (const TCHAR* Key : {TEXT("id"), TEXT("name"), TEXT("design")})
                if (!Object->HasTypedField<EJson::String>(Key)) return Reject(TEXT("文本字段缺失或类型错误"));

            FBlueprintEntry Item;
            Item.Id = Id;
            Item.Name = Object->GetStringField(TEXT("name"));
            const double Revision = Object->GetNumberField(TEXT("revision"));
            if (Object->GetNumberField(TEXT("version")) != 1) return Reject(TEXT("文件版本不支持"));
            if (!(Revision >= 1 && Revision <= MAX_int32) || double(int32(Revision)) != Revision || !ValidTitle(Item.Name) ||
                !Object->GetStringField(TEXT("id")).Equals(Id.ToString(), ESearchCase::CaseSensitive))
                return Reject(TEXT("修订、名称或标识无效"));
            Item.Revision = int32(Revision);
            const FString Payload = Object->GetStringField(TEXT("design"));
            TArray<uint8> Data;
            if (Payload.IsEmpty() || !FBase64::Decode(Payload, Data) || FBase64::Encode(Data) != Payload)
                return Reject(TEXT("设计编码无效"));
            Item.Digest = FCrc::MemCrc32(Data.GetData(), Data.Num());
            if (Object->GetNumberField(TEXT("digest")) != Item.Digest) return Reject(TEXT("设计摘要不匹配"));
            if (!DecodeBlueprint(Data, Item.Design)) return Reject(TEXT("蓝图格式不支持或结构校验失败"));
            if (Encoded) *Encoded = MoveTemp(Data);
            Out = MoveTemp(Item);
            return true;
        }

        // IFileManager::Move 在覆盖时会先删除原文件。使用同一目录内的原子替换保留失败前的版本。
        bool PublishEntry(const FString& From, const FString& To)
        {
#if PLATFORM_WINDOWS
            return !!::MoveFileExW(*From, *To, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
#else
            return ::rename(TCHAR_TO_UTF8(*From), TCHAR_TO_UTF8(*To)) == 0;
#endif
        }

        FString LocalProfile()
        {
            FString Profile;
            if (!FParse::Value(FCommandLine::Get(), TEXT("GHBlueprintProfile="), Profile))
                return TEXT("Local");
            return Profile;
        }
    }

    FBlueprintLibrary::FBlueprintLibrary() : FBlueprintLibrary(LocalProfile()) {}

    FBlueprintLibrary::FBlueprintLibrary(const FString& Profile)
    {
        FGuid Id;
        const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Building/Blueprints"));
        if (Profile == TEXT("Local")) Directory = Root / TEXT("Local");
        else if ((FGuid::ParseExact(Profile, EGuidFormats::Digits, Id) ||
                  FGuid::ParseExact(Profile, EGuidFormats::DigitsWithHyphens, Id)) && Id.IsValid())
            Directory = Root / Id.ToString();
    }

    FString FBlueprintLibrary::File(FGuid Id) const
    {
        return Directory / (Id.ToString() + TEXT(".json"));
    }

    TArray<FBlueprintEntry> FBlueprintLibrary::List() const
    {
        TArray<FBlueprintEntry> Entries;
        if (Directory.IsEmpty()) return Entries;
        for (FGuid Id : EntryIds(Directory))
        {
            FBlueprintEntry Item;
            if (!ReadEntry(File(Id),Id,Item)) continue;
            Entries.Add(MoveTemp(Item));
            if (Entries.Num() == EntryLimit) break;
        }
        return Entries;
    }

    bool FBlueprintLibrary::IsFull() const
    {
        // 新建时在目录锁内复核。文件不足上限可直接放行，否则逐份校验，不缓存整库。
        const auto Ids = EntryIds(Directory);
        int32 Candidates = Ids.Num(), Valid = 0;
        for (FGuid Id : Ids)
        {
            if (Candidates < EntryLimit) return false;
            FBlueprintEntry Item;
            if (!ReadEntry(File(Id),Id,Item)) --Candidates;
            else if (++Valid == EntryLimit) return true;
        }
        return false;
    }

    bool FBlueprintLibrary::Read(FGuid Id, int32 Revision, uint32 Digest, FBlueprintEntry& Entry) const
    {
        // 快捷格可能仍指向被替换前的内容。身份、修订和摘要全部匹配才切换当前草稿。
        FBlueprintEntry Current;
        if (Directory.IsEmpty() || !Id.IsValid() || !ReadEntry(File(Id),Id,Current) ||
            Current.Revision != Revision || Current.Digest != Digest) return false;
        Entry = MoveTemp(Current);
        return true;
    }

    bool FBlueprintLibrary::Matches(const FBlueprintEntry& Entry, TArray<uint8>* Previous) const
    {
        if (!Entry.Id.IsValid()) return false;
        FBlueprintEntry Current;
        return ReadEntry(File(Entry.Id), Entry.Id, Current, Previous) && Current.Name == Entry.Name &&
            Current.Revision == Entry.Revision && Current.Digest == Entry.Digest;
    }

    bool FBlueprintLibrary::Save(FBlueprintEntry& Entry, const FString& Name, const FBlueprintDesign& Design, FString& Error) const
    {
        Error = TEXT("档位无效或名称不符合要求，请输入 1 至 32 个字符");
        const FString Title = Name.TrimStartAndEnd();
        if (Directory.IsEmpty() || !ValidTitle(Title)) return false;
        Error = TEXT("构件无效或规格超限，请检查成员、切口和位置");
        TArray<uint8> Data;
        if (!EncodeBlueprint(Design, Data) ||
            Entry.Revision < 0 || Entry.Revision == MAX_int32) return false;
        FSystemWideCriticalSection Lock(TEXT("GalaxyHavenBlueprints_") + FPaths::GetCleanFilename(Directory));
        Error = TEXT("构件列表正被使用或条目已更改，请刷新后重试");
        TArray<uint8> Previous;
        if (!Lock.IsValid() || (Entry.Id.IsValid() && !Matches(Entry,&Previous))) return false;
        Error = TEXT("自定义构件已满，请移除不需要的构件后重试");
        if (!Entry.Id.IsValid() && IsFull()) return false;

        const FGuid Id = Entry.Id.IsValid() ? Entry.Id : FGuid::NewGuid();
        const uint32 Digest = FCrc::MemCrc32(Data.GetData(), Data.Num());
        auto Object = MakeShared<FJsonObject>();
        Object->SetNumberField(TEXT("version"), 1);
        Object->SetStringField(TEXT("id"), Id.ToString());
        Object->SetStringField(TEXT("name"), Title);
        // 锁内已校验旧文件，逐字节比较，单改标题不会使快捷格失效。
        const bool bSameContent = Entry.Id.IsValid() && Previous == Data;
        const int32 NextRevision = Entry.Revision + (bSameContent ? 0 : 1);
        Object->SetNumberField(TEXT("revision"), NextRevision);
        Object->SetNumberField(TEXT("digest"), Digest);
        Object->SetStringField(TEXT("design"), FBase64::Encode(Data));
        FString Json;
        auto& Files = IFileManager::Get();
        Error = TEXT("保存失败，请检查目录权限与磁盘空间");
        if (!FJsonSerializer::Serialize(Object, TJsonWriterFactory<>::Create(&Json)) ||
            !Files.MakeDirectory(*Directory, true)) return false;
        const FString Temp = File(Id) + TEXT(".") + FGuid::NewGuid().ToString() + TEXT(".tmp");
        FBlueprintEntry Verified;
        if (!FFileHelper::SaveStringToFile(Json, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
            !ReadEntry(Temp, Id, Verified) || Verified.Digest != Digest || Verified.Name != Title ||
            Verified.Revision != NextRevision || (Entry.Id.IsValid() && Files.IsReadOnly(*File(Id))) ||
            !PublishEntry(Temp, File(Id)))
        {
            Files.Delete(*Temp);
            return false;
        }
        Entry = MoveTemp(Verified);
        Error.Reset();
        return true;
    }

    bool FBlueprintLibrary::Remove(const FBlueprintEntry& Entry, FString& Error) const
    {
        FSystemWideCriticalSection Lock(TEXT("GalaxyHavenBlueprints_") + FPaths::GetCleanFilename(Directory));
        Error = TEXT("移除失败，请刷新列表或检查目录权限");
        if (!Lock.IsValid() || Directory.IsEmpty() || !Matches(Entry) ||
            !IFileManager::Get().Delete(*File(Entry.Id), true)) return false;
        Error.Reset();
        return true;
    }
}

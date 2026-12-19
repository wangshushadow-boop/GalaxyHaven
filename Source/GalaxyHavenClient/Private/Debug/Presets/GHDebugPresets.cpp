#include "Debug/Presets/GHDebugPresets.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"

namespace GH::Debug::Presets
{
    static constexpr int32 MaxBytes = 256 * 1024;

    bool NeedsReview(P Id)
    {
        const FString Policy=Def(Id).Policy;
        return Policy.StartsWith(TEXT("重算")) || Policy.StartsWith(TEXT("重建")) || Policy==TEXT("新世界");
    }

    bool SameGroup(P A, P B)
    {
        return !FCString::Strcmp(Def(A).Domain, Def(B).Domain) && !FCString::Strcmp(Def(A).Policy, Def(B).Policy);
    }

    static FGHDebugBatch& GroupFor(FGroups& Groups, const UGHDebugTuning& Store, P Id)
    {
        for (auto& Group : Groups)
            if (SameGroup(Group.Changes[0].Id(),Id)) return Group;
        auto& Group = Groups.AddDefaulted_GetRef();
        Group.Base = Store.Revision(Id);
        return Group;
    }

    FString Encode(const UGHDebugTuning& Store, bool bWriter, const FString& Name)
    {
        FGroups Groups;
        for (const auto& Item : Definitions())
            if (bWriter || Item.Local()) GroupFor(Groups,Store,Item.Id).Changes.Emplace(Item.Id,Store.Get(Item.Id));

        const auto Root = MakeShared<FJsonObject>();
        Root->SetNumberField(TEXT("schemaVersion"),1);
        Root->SetStringField(TEXT("name"),Name);
        TArray<TSharedPtr<FJsonValue>> Items;
        for (const auto& Group : Groups)
        {
            const auto& First = Def(Group.Changes[0].Id());
            const auto Obj = MakeShared<FJsonObject>();
            Obj->SetStringField(TEXT("domain"),First.Domain);
            Obj->SetStringField(TEXT("scope"),First.Local() ? TEXT("Local") : TEXT("World"));
            Obj->SetStringField(TEXT("policy"),First.Policy);
            const auto Values = MakeShared<FJsonObject>();
            const auto Notes = MakeShared<FJsonObject>();
            for (const auto& Change : Group.Changes)
            {
                const auto& D = Def(Change.Id());
                Values->SetNumberField(D.Key,Change.Value);
                Notes->SetStringField(D.Key,FString::Printf(TEXT("%s  %s  基线 %.10g  差值 %+.10g"),
                    D.Unit,Store.HasOverride(D.Id) ? TEXT("覆盖") : TEXT("本局"),Store.Baseline(D.Id),
                    Change.Value-Store.Baseline(D.Id)));
            }
            Obj->SetObjectField(TEXT("values"),Values);
            Obj->SetObjectField(TEXT("notes"),Notes);
            Items.Add(MakeShared<FJsonValueObject>(Obj));
        }
        Root->SetArrayField(TEXT("groups"),Items);
        FString Text;
        FJsonSerializer::Serialize(Root,TJsonWriterFactory<>::Create(&Text));
        return Text;
    }

    // DOM 解析会用后值覆盖重名字段，因此先检查原始记号，包含转义后同名的键。
    static bool UniqueFields(const FString& Json)
    {
        if (Json.IsEmpty() || Json.Len() > MaxBytes) return false;
        const auto Reader = TJsonReaderFactory<>::Create(Json);
        TArray<TSet<FString>> Keys;
        EJsonNotation Kind;
        while (Reader->ReadNext(Kind))
        {
            if (Kind == EJsonNotation::Error) return false;
            if (Kind == EJsonNotation::ObjectEnd)
            {
                if (Keys.IsEmpty()) return false;
                Keys.Pop();
                continue;
            }
            const auto& Key = Reader->GetIdentifier();
            if (!Key.IsEmpty() && !Keys.IsEmpty())
            {
                if (Keys.Last().Contains(Key)) return false;
                Keys.Last().Add(Key);
            }
            if (Kind == EJsonNotation::ObjectStart)
            {
                if (Keys.Num() >= 4) return false;
                Keys.AddDefaulted();
            }
        }
        return Keys.IsEmpty() && Reader->GetErrorMessage().IsEmpty();
    }

    bool Validate(const FGroups& Groups, UGHDebugTuning& Store, bool bWriter, FString& Error)
    {
        for (const auto& Group : Groups)
        {
            if (Group.Changes.IsEmpty() || Group.Changes.Num()>64 || Group.Changes[0].Id()>=P::Count)
            {
                Error = TEXT("分组为空、超限或参数无效");
                return false;
            }
            const auto& D = Def(Group.Changes[0].Id());
            if (!bWriter && !D.Local())
            {
                Error = FString::Printf(TEXT("%s 只读，当前连接没有全服写权限"),D.Domain);
                return false;
            }
            const auto Result = Store.Apply(Group,D.Local(),true);
            if (!Result.Ok())
            {
                Error = FString::Printf(TEXT("%s  %s  %s  草稿 v%d，当前 v%d"),D.Domain,*Result.Status,
                    *Result.Detail,Group.Base,Store.Revision(D.Id));
                return false;
            }
        }
        Error.Reset();
        return true;
    }

    bool Decode(const FString& Json, UGHDebugTuning& Store, bool bWriter, FGroups& Out, FString& Error)
    {
        Error = TEXT("预设格式无效，检查文件完整性、重复字段和 schemaVersion");
        TSharedPtr<FJsonObject> Root;
        if (!UniqueFields(Json) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root) || !Root)
            return false;
        const TArray<TSharedPtr<FJsonValue>>* Groups = nullptr;
        if (!Root->HasTypedField<EJson::Number>(TEXT("schemaVersion")) || Root->GetNumberField(TEXT("schemaVersion"))!=1 ||
            !Root->HasTypedField<EJson::String>(TEXT("name")) || Root->Values.Num()!=3 ||
            !Root->TryGetArrayField(TEXT("groups"),Groups) || Groups->IsEmpty() || Groups->Num()>int32(P::Count))
            return false;

        TSet<P> Seen;
        FGroups Candidate;
        for (const auto& Entry : *Groups)
        {
            Error = TEXT("每组需要 domain、scope 和非空 values");
            const TSharedPtr<FJsonObject>* Group = nullptr;
            const TSharedPtr<FJsonObject>* Values = nullptr;
            FString Domain, Scope, Policy;
            if (!Entry->TryGetObject(Group) || !(*Group)->TryGetStringField(TEXT("domain"),Domain) ||
                !(*Group)->TryGetStringField(TEXT("scope"),Scope) || !(*Group)->TryGetObjectField(TEXT("values"),Values) ||
                (*Values)->Values.IsEmpty()) return false;
            const bool bPolicy = (*Group)->HasField(TEXT("policy"));
            const bool bNotes = (*Group)->HasTypedField<EJson::Object>(TEXT("notes"));
            if ((bPolicy && !(*Group)->TryGetStringField(TEXT("policy"),Policy)) ||
                (*Group)->Values.Num() != 3 + int32(bPolicy) + int32(bNotes)) return false;
            for (const auto& Pair : (*Values)->Values)
            {
                const FString Key{FStringView(Pair.Key)};
                const auto* D = GH::Debug::Find(Key);
                if (!D || Seen.Contains(D->Id) || Domain != D->Domain || Scope != (D->Local()?TEXT("Local"):TEXT("World")) ||
                    (bPolicy && Policy != D->Policy) || Pair.Value->Type != EJson::Number)
                {
                    Error = Key + TEXT(" 未知、重复、类型或分组不符");
                    return false;
                }
                Seen.Add(D->Id);
                GroupFor(Candidate,Store,D->Id).Changes.Emplace(D->Id,Pair.Value->AsNumber());
            }
        }
        if (!Validate(Candidate,Store,bWriter,Error)) return false;
        Out = MoveTemp(Candidate);
        return true;
    }

    FString Describe(const FGroups& Groups, const UGHDebugTuning& Store)
    {
        FString Text;
        for (const auto& Group : Groups)
        {
            const auto& First = Def(Group.Changes[0].Id());
            Text += FString::Printf(TEXT("%s  %s  v%d  %s\n"),First.Local()?TEXT("本机"):TEXT("全服"),
                First.Domain,Group.Base,First.Policy);
            for (const auto& Change : Group.Changes)
            {
                const auto& D = Def(Change.Id());
                const double Next = Change.Reset ? Store.Baseline(D.Id) : Change.Value;
                Text += FString::Printf(TEXT("  %s   %.10g → %.10g %s\n"),D.Label,Store.Get(D.Id),Next,D.Unit);
            }
        }
        return Text;
    }

    FString FFile::Path(const FString& Name)
    {
        if (Name.IsEmpty() || Name.Len() > 64 || Name.Contains(TEXT(".")) || Name.TrimStartAndEnd() != Name ||
            FPaths::MakeValidFileName(Name) != Name || Name.Contains(TEXT("/")) || Name.Contains(TEXT("\\")))
            return {};
        return FPaths::ProjectSavedDir()/TEXT("DebugTools/Presets")/(Name+TEXT(".json"));
    }

    bool FFile::Save(const FString& Name, const FString& Json, FString& Error)
    {
        Error = TEXT("导出失败，请检查预设名称、大小和目录权限");
        const FString Dest = Path(Name);
        if (Dest.IsEmpty() || Json.IsEmpty()) return false;
        auto& Files = IFileManager::Get();
        Files.MakeDirectory(*FPaths::GetPath(Dest),true);
        const FString Temp = Dest + TEXT(".") + FGuid::NewGuid().ToString() + TEXT(".tmp");
        if (!FFileHelper::SaveStringToFile(Json,*Temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
            Files.FileSize(*Temp)>MaxBytes || !Files.Move(*Dest,*Temp,true,false,false,true))
        {
            Files.Delete(*Temp);
            return false;
        }
        LastText = Json;
        Observed = Dest;
        Modified = Files.GetTimeStamp(*Dest);
        Size = Files.FileSize(*Dest);
        bPending = false;
        Error.Reset();
        return true;
    }

    bool FFile::Read(const FString& Name, FString& Json, FString& Error)
    {
        const auto Src = Path(Name);
        if (Src.IsEmpty()) { Error = TEXT("仅输入预设名，不含目录、点号或扩展名"); return false; }
        auto& Files = IFileManager::Get();
        const int64 Length = Files.FileSize(*Src);
        if (Length<=0 || Length>MaxBytes || !FFileHelper::LoadFileToString(Json,*Src))
        {
            Error = FString::Printf(TEXT("无法读取 %s，文件须完整且小于 256 KiB"),*Src);
            return false;
        }
        Observed = Src;
        Size = Length;
        Modified = Files.GetTimeStamp(*Src);
        LastText = Json;
        bPending = false;
        Error.Reset();
        return true;
    }

    bool FFile::Poll(const FString& Name, FString& Json, FString& Error)
    {
        const auto Src = Path(Name);
        if (Src.IsEmpty()) { Error = TEXT("无效的监听名称"); return false; }
        auto& Files = IFileManager::Get();
        const auto Time = Files.GetTimeStamp(*Src);
        const int64 Length = Files.FileSize(*Src);
        if (Observed != Src || Time != Modified || Size != Length)
        {
            if (Observed != Src) LastText.Reset();
            Observed = Src;
            Modified = Time;
            Size = Length;
            bPending = true;
            return false;
        }
        if (!bPending) return false;
        bPending = false;
        const FString Previous = LastText;
        return Read(Name,Json,Error) && Previous != Json;
    }
}

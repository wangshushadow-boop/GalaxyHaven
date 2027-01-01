#include "Debug/Bridge/GHDebugBridge.h"
#include "UI/GHParse.h"
#include "Debug/GHDebug.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"

namespace GH::Debug
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
    namespace
    {
        using FObject = TSharedRef<FJsonObject>;

        UGHDebugComponent* Service(const UWorld* World)
        {
            auto* PC = World && World->GetNetMode()==NM_Client ? World->GetFirstPlayerController() : nullptr;
            return PC && PC->GetPawn() ? PC->FindComponentByClass<UGHDebugComponent>() : nullptr;
        }

        // 控制台同样仅接受注册键和值。批次由领域校验器整笔裁决。
        void SetValues(const TArray<FString>& Args,UWorld* World)
        {
            auto* Component = Service(World);
            if (!Component || Args.IsEmpty()) return;
            TArray<FGHDebugChange> Changes;
            for (const FString& Pair : Args)
            {
                FString Key, Text;
                if (!Pair.Split(TEXT("="),&Key,&Text)) return;
                const auto* D = Find(Key);
                const bool Reset = Text==TEXT("reset");
                double N = 0;
                if (!D || (!Reset && !GH::UI::ParseNumber(Text,N))) return;
                Changes.Emplace(D->Id,N,Reset);
            }
            const int32 Id = Component->Submit(Changes);
            UE_LOG(LogTemp,Display,TEXT("GHDebug console request=%d"),Id);
        }

        FString Encode(const FObject& Object)
        {
            FString Json;
            const auto Writer = TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
            FJsonSerializer::Serialize(Object,Writer);
            return Json;
        }

        bool Publish(const FString& Path,const FObject& Content)
        {
            const FString Temp = Path + TEXT(".tmp");
            return FFileHelper::SaveStringToFile(Encode(Content),*Temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
                IFileManager::Get().Move(*Path,*Temp,true);
        }

        FObject Result(const FGHDebugReply& Reply)
        {
            auto Obj = MakeShared<FJsonObject>();
            Obj->SetNumberField(TEXT("request"),Reply.Request);
            Obj->SetStringField(TEXT("status"),Reply.Status);
            Obj->SetStringField(TEXT("detail"),Reply.Detail);
            Obj->SetNumberField(TEXT("revision"),Reply.Revision);
            return Obj;
        }

        // 同一时刻只接受一笔来自本机适配器的请求。文件目录由启动器随机分配。
        struct FBridge
        {
            FString Root, Recording, LastId;
            TWeakObjectPtr<UGHDebugComponent> Owner;
            TWeakObjectPtr<UGHDebugTuning> Source;
            int32 Pending = 0;
            bool Dirty = true;
            double Started = 0;
            FTSTicker::FDelegateHandle Timer;

            void SaveState(UGHDebugComponent& Component)
            {
                auto State = MakeShared<FJsonObject>();
                State->SetNumberField(TEXT("session"),Component.SessionId());
                State->SetStringField(TEXT("build"),FApp::GetBuildVersion());
                if (const auto* Galaxy = Component.GetWorld()->GetGameState<AGHGalaxyGameState>())
                    State->SetNumberField(TEXT("seed"),Galaxy->GetChart().Generation.TerrainSeed);
                State->SetBoolField(TEXT("writer"),Component.CanWrite());
                State->SetObjectField(TEXT("last"),Result(Component.Last()));
                const auto* Store = Component.Tuning();
                TArray<TSharedPtr<FJsonValue>> Rows;
                for (const auto& D : Definitions())
                {
                    auto Row = MakeShared<FJsonObject>();
                    Row->SetStringField(TEXT("key"),D.Key);
                    Row->SetStringField(TEXT("label"),D.Label);
                    Row->SetStringField(TEXT("domain"),D.Domain);
                    Row->SetStringField(TEXT("unit"),D.Unit);
                    Row->SetStringField(TEXT("policy"),D.Policy);
                    Row->SetNumberField(TEXT("min"),D.Min);
                    Row->SetNumberField(TEXT("max"),D.Max);
                    Row->SetNumberField(TEXT("step"),D.Step);
                    Row->SetBoolField(TEXT("integer"),D.Integer);
                    Row->SetBoolField(TEXT("local"),D.Local());
                    Row->SetBoolField(TEXT("business"),D.Business());
                    Row->SetBoolField(TEXT("persistent"),Persistent(D.Id));
                    Row->SetNumberField(TEXT("baseline"),Store->Baseline(D.Id));
                    Row->SetNumberField(TEXT("value"),Store->Get(D.Id));
                    Row->SetNumberField(TEXT("revision"),Store->Revision(D.Id));
                    Rows.Add(MakeShared<FJsonValueObject>(Row));
                }
                State->SetArrayField(TEXT("parameters"),Rows);
                Dirty = !Publish(Root/TEXT("state.json"),State);
            }

            void Received(const FGHDebugReply& Reply)
            {
                Dirty = true;
                if (!Recording.IsEmpty() && Reply.Ok() && !Reply.Values.IsEmpty() && !Reply.bReplay && Owner.IsValid())
                {
                    auto Entry = Result(Reply);
                    auto Values = MakeShared<FJsonObject>();
                    auto Baseline = MakeShared<FJsonObject>();
                    for (const auto& Item : Reply.Values)
                    {
                        if (!GH::Debug::Valid(Item.Id())) continue;
                        const auto* Key = Def(Item.Id()).Key;
                        Values->SetNumberField(Key,Item.Value);
                        Baseline->SetNumberField(Key,Owner->Tuning()->Baseline(Item.Id()));
                    }
                    Entry->SetNumberField(TEXT("time"),FPlatformTime::Seconds()-Started);
                    Entry->SetStringField(TEXT("build"),FApp::GetBuildVersion());
                    if (const auto* State = Owner->GetWorld()->GetGameState<AGHGalaxyGameState>())
                        Entry->SetNumberField(TEXT("seed"),State->GetChart().Generation.TerrainSeed);
                    Entry->SetObjectField(TEXT("values"),Values);
                    Entry->SetObjectField(TEXT("baseline"),Baseline);
                    FFileHelper::SaveStringToFile(Encode(Entry)+LINE_TERMINATOR,*Recording,
                        FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,&IFileManager::Get(),FILEWRITE_Append);
                }
                if (Pending && Reply.Request==Pending) Respond(Reply);
            }

            void Respond(const FGHDebugReply& Reply)
            {
                Pending = 0;
                const auto Obj = Result(Reply);
                Obj->SetStringField(TEXT("id"),LastId);
                if (Owner.IsValid()) SaveState(*Owner);
                Publish(Root/TEXT("response.json"),Obj);
            }

            void ReadRequest(UGHDebugComponent& Component)
            {
                const FString Path = Root/TEXT("request.json");
                const int64 Size = IFileManager::Get().FileSize(*Path);
                if (Size <= 0 || Size > 32768) return;
                FString Text;
                TSharedPtr<FJsonObject> Obj;
                FString Id;
                if (!FFileHelper::LoadFileToString(Text,*Path) ||
                    !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Obj) || !Obj ||
                    !Obj->TryGetStringField(TEXT("id"),Id) || Id.IsEmpty() || Id==LastId || Id.Len()>64) return;
                LastId = Id;
                IFileManager::Get().Delete(*Path);
                const auto Reject = [this]()
                {
                    FGHDebugReply Reply;
                    Reply.Status = TEXT("Invalid");
                    Reply.Detail = TEXT("未知参数、批次格式或权限错误");
                    Respond(Reply);
                };
                int32 Base, Session;
                const TSharedPtr<FJsonObject>* Values = nullptr;
                if (!Obj->TryGetNumberField(TEXT("session"),Session) || Session!=Component.SessionId() ||
                    !Obj->TryGetNumberField(TEXT("base"),Base) || Base<0 ||
                    !Obj->TryGetObjectField(TEXT("values"),Values) || (*Values)->Values.Num()>MaxBatchChanges) return Reject();
                TArray<FGHDebugChange> Changes;
                for (const auto& Pair : (*Values)->Values)
                {
                    const auto* D = Find(FString(FStringView(Pair.Key)));
                    double Value = 0;
                    if (!D || (!Pair.Value->IsNull() && (Pair.Value->Type!=EJson::Number ||
                        !Pair.Value->TryGetNumber(Value)))) return Reject();
                    Changes.Emplace(D->Id,Value,Pair.Value->IsNull());
                }
                Pending = Component.Submit(Changes,Base);
                if (!Pending) return Reject();
                if (Component.Last().Request==Pending) Respond(Component.Last());
            }

            bool Tick(float)
            {
                auto* View = GEngine ? GEngine->GameViewport.Get() : nullptr;
                auto* Current = Service(View ? View->GetWorld() : nullptr);
                if (Owner.Get()!=Current || (Source.IsValid() && !Current))
                {
                    Detach();
                    if (!Current || !Current->SessionId()) return true;
                    Owner = Current;
                    Owner->Receipt.AddRaw(this,&FBridge::Received);
                    Source = Owner->Tuning();
                    Source->Changed.AddRaw(this,&FBridge::Changed);
                    Started = FPlatformTime::Seconds();
                    Dirty = true;
                }
                if (Current && !Root.IsEmpty())
                {
                    if (Dirty) SaveState(*Current);
                    if (!Pending) ReadRequest(*Current);
                }
                return true;
            }

            void Changed(P) { Dirty = true; }

            void Detach()
            {
                if (Owner.IsValid()) Owner->Receipt.RemoveAll(this);
                if (Source.IsValid()) Source->Changed.RemoveAll(this);
                Source.Reset();
                Owner.Reset();
                Pending = 0;
            }
        };

        TUniquePtr<FBridge> Bridge;
        IConsoleObject* SetCommand = nullptr;
    }
#endif

    void StartBridge()
    {
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
        if (!Enabled() || IsRunningDedicatedServer()) return;
        SetCommand = IConsoleManager::Get().RegisterConsoleCommand(TEXT("gh.Debug.Set"),
            TEXT("按同域键值批量调参，例 Camera.BaseFovDeg=100"),
            FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SetValues),ECVF_Cheat);
        FString Folder;
        FGuid Guid;
        const bool Web = FParse::Value(FCommandLine::Get(),TEXT("GHDebugBridge="),Folder) &&
            FGuid::ParseExact(Folder,EGuidFormats::Digits,Guid);
        const bool Record = FParse::Param(FCommandLine::Get(),TEXT("GHDebugRecord"));
        if (!Web && !Record) return;
        Bridge = MakeUnique<FBridge>();
        const auto Base = FPaths::ProjectSavedDir()/TEXT("DebugTools");
        if (Web)
        {
            Bridge->Root = Base/TEXT("Bridge")/Folder;
            IFileManager::Get().MakeDirectory(*Bridge->Root,true);
        }
        if (Record)
        {
            const auto Directory = Base/TEXT("Records");
            IFileManager::Get().MakeDirectory(*Directory,true);
            Bridge->Recording = Directory/(FGuid::NewGuid().ToString()+TEXT(".jsonl"));
            UE_LOG(LogTemp,Display,TEXT("GHDebug recording %s"),*Bridge->Recording);
        }
        Bridge->Timer = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(Bridge.Get(),&FBridge::Tick),.1f);
#endif
    }

    void StopBridge()
    {
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
        if (SetCommand) IConsoleManager::Get().UnregisterConsoleObject(SetCommand);
        SetCommand = nullptr;
        if (Bridge)
        {
            FTSTicker::GetCoreTicker().RemoveTicker(Bridge->Timer);
            Bridge->Detach();
            Bridge.Reset();
        }
#endif
    }
}

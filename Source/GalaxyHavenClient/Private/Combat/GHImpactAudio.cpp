#include "Combat/GHImpactRouter.h"
#include "Components/AudioComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWaveProcedural.h"

namespace
{
    TAutoConsoleVariable<float> GFeedbackVolume(TEXT("gh.FeedbackVolume"),1.f,TEXT("本机挥击、命中与格挡音量倍率，0 到 1。"));
}

void UGHImpactRouter::UpdateVoices()
{
    const float Master = FMath::Clamp(GFeedbackVolume.GetValueOnGameThread(),0.f,1.f);
    Voices.RemoveAllSwap([&](const FVoice& Voice)
    {
        auto* Component = Voice.Component.Get();
        if (!Component || !Component->IsPlaying()) return true;
        const float Level = Value(Voice.Volume)*Master;
        if (Level<=0)
        {
            Component->Stop();
            return true;
        }
        if (!FMath::IsNearlyEqual(Level,Component->VolumeMultiplier)) Component->SetVolumeMultiplier(Level);
        return false;
    },EAllowShrinking::No);
}

void UGHImpactRouter::Sound(EAudio Kind, FVector Point, int32 Grade, bool bOwner)
{
    using P = EGHParam;
    auto* World = GetWorld();
    if (!World->AllowAudioPlayback()) return;
    const bool bWind = Kind==EAudio::Swing || Kind==EAudio::Slash;
    const P Id = bWind ? P::SwingVolume : Kind==EAudio::Block || Kind==EAudio::Break ? P::GuardVolume : P::ContactVolume;
    const float Level = Value(Id)*FMath::Clamp(GFeedbackVolume.GetValueOnGameThread(),0.f,1.f);
    if (Level<=0) return;
    const int32 Limit = int32(Value(P::HitVoices));
    while (Voices.Num()>=Limit)
    {
        const int32 Remote = Voices.IndexOfByPredicate([](const FVoice& V){return !V.bOwner;});
        if (!bOwner && Remote==INDEX_NONE) return;
        const int32 Old = Remote==INDEX_NONE ? 0 : Remote;
        if (Voices[Old].Component.IsValid()) Voices[Old].Component->Stop();
        Voices.RemoveAt(Old,1,EAllowShrinking::No);
    }

    // 一次性合成原创单声道采样。扑空只有风噪，接触增加低频冲击，剑锋和格挡各有不同谐振。
    constexpr int32 Rate = 24000;
    const auto Render = [](EAudio Cue)
    {
        const bool bSwing = Cue==EAudio::Swing || Cue==EAudio::Slash;
        const bool bGuard = Cue==EAudio::Block || Cue==EAudio::Break;
        const float Seconds = Cue==EAudio::Break ? .36f : bGuard ? .24f :
            Cue==EAudio::Swing ? .11f : .18f;
        TArray<int16> Data;
        Data.SetNumUninitialized(FMath::RoundToInt(Seconds*Rate));
        FRandomStream Noise(427+int32(Cue));
        float Low = 0.f;
        for (int32 I=0; I<Data.Num(); ++I)
        {
            const float Time = float(I)/Rate;
            const float Phase = Time*UE_TWO_PI;
            const float Air = Noise.FRandRange(-1.f,1.f);
            Low += (Cue==EAudio::Slash ? .55f : .18f)*(Air-Low);
            float Wave;
            if (bSwing)
            {
                const float Body = FMath::Sin(UE_PI*Time/Seconds);
                Wave = Body*Body*(Low*1.5f+.18f*FMath::Sin(Phase*(95.f+740.f*Time)));
            }
            else if (Cue==EAudio::Metal)
            {
                Wave = .56f*(Air-Low)*FMath::Exp(-92.f*Time) +
                    (.33f*FMath::Sin(2710.f*Phase)+.24f*FMath::Sin(4183.f*Phase))*FMath::Exp(-23.f*Time);
            }
            else if (Cue==EAudio::Wood)
            {
                Wave = (.52f*FMath::Sin(394.f*Phase)+.28f*FMath::Sin(928.f*Phase))*FMath::Exp(-44.f*Time)
                    + .6f*Air*FMath::Exp(-135.f*Time);
            }
            else if (Cue==EAudio::Rock || Cue==EAudio::Soil)
            {
                const bool Hard = Cue==EAudio::Rock;
                Wave = (.28f*FMath::Sin(Phase*(Hard ? 235.f : 96.f)) + Low)*FMath::Exp(-32.f*Time);
                if (Hard) Wave += .63f*Air*(.65f+.35f*FMath::Cos(Phase*76.f))*FMath::Exp(-41.f*Time);
            }
            else
            {
                Wave = .7f*FMath::Exp(-24.f*Time)*FMath::Sin(Phase*(125.f-240.f*Time))
                    + .48f*Air*FMath::Exp(-95.f*Time);
                if (bGuard)
                {
                    Wave += (.36f*FMath::Sin(1320.f*Phase)+.21f*FMath::Sin(2243.f*Phase))*FMath::Exp(-15.f*Time);
                    if (Cue==EAudio::Break) Wave += .65f*Low*FMath::Sin(123.f*Time)*FMath::Exp(-8.f*Time);
                }
                else if (Cue==EAudio::Slice || Cue==EAudio::Ranged)
                {
                    const float Hz = Cue==EAudio::Slice ? 830.f : 1550.f;
                    Wave += (.46f*(Air-Low)+.18f*FMath::Sin(Phase*Hz))*FMath::Exp(-29.f*Time);
                }
                else Wave += .45f*Low*FMath::Exp(-38.f*Time);
            }
            const float Fade = FMath::Min(1.f,FMath::Min(Time,Seconds-Time)*650.f);
            Data[I] = int16(28500.f*Fade*FMath::Clamp(Wave,-1.f,1.f));
        }
        return Data;
    };
    static const TArray<int16> Bank[]{Render(EAudio::Swing),Render(EAudio::Slash),Render(EAudio::Punch),
        Render(EAudio::Slice),Render(EAudio::Block),Render(EAudio::Break),Render(EAudio::Ranged),
        Render(EAudio::Rock),Render(EAudio::Soil),Render(EAudio::Metal),Render(EAudio::Wood)};
    if (!bOwner && !Falloff)
    {
        Falloff = NewObject<USoundAttenuation>(this);
        auto& Settings = Falloff->Attenuation;
        Settings.bAttenuate = true;
        Settings.bSpatialize = true;
        Settings.AttenuationShapeExtents.X = 320;
        Settings.FalloffDistance = 2200;
    }
    const auto& Data = Bank[int32(Kind)];
    const float Pitch = Value(Grade==2 ? P::StrongHitPitch : Grade==1 ? P::MidHitPitch : P::WeakHitPitch);
    auto* Wave = NewObject<USoundWaveProcedural>();
    Wave->SetSampleRate(Rate);
    Wave->NumChannels = 1;
    Wave->QueueAudio(reinterpret_cast<const uint8*>(Data.GetData()),Data.Num()*sizeof(int16));
    auto* Audio = bOwner ? UGameplayStatics::SpawnSound2D(World,Wave,Level,Pitch) :
        UGameplayStatics::SpawnSoundAtLocation(World,Wave,Point,FRotator::ZeroRotator,Level,Pitch,0.f,Falloff);
    if (!Audio) return;
    Audio->StopDelayed(float(Data.Num())/(Rate*Pitch));
    Voices.Add(FVoice{Audio,Id,bOwner});
    ++Counts.Sounds;
}

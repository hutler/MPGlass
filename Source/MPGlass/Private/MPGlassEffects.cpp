#include "MPGlassEffects.h"
#include "MPGlassPane.h"
#include "Features/IModularFeatures.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundConcurrency.h"
#include "TimerManager.h"

IMPGlassFragmentRenderer* IMPGlassFragmentRenderer::Find()
{
    auto& Registry=IModularFeatures::Get();
    return Registry.IsModularFeatureAvailable(Feature()) ?
        &Registry.GetModularFeature<IMPGlassFragmentRenderer>(Feature()):nullptr;
}

bool AMPGlassPane::PreloadGlassEffects()
{
    if (FragmentMode==EMPGlassEffect::Native || FragmentMode==EMPGlassEffect::Disabled) return true;
    if (GetNetMode()==NM_DedicatedServer || !FApp::CanEverRender()) return false;
    auto* Backend=IMPGlassFragmentRenderer::Find();
    if (Backend && Backend->Ready(*this)) return true;
    if (!bWarnedFallback)
    {
        UE_LOG(LogTemp,Warning,TEXT("MPGlassNiagara unavailable for %s. Using native fragments."),*GetName());
        bWarnedFallback=true;
    }
    return false;
}

void AMPGlassPane::ClearGlassEffects()
{
    ++LocalSerial;
    if (GetWorld()) GetWorldTimerManager().ClearTimer(DebrisSoundTimer);
    NextLandingSound=0;
    Landings.Reset();
    if (bUsedNiagara)
    {
        if (auto* Backend=IMPGlassFragmentRenderer::Find()) Backend->Clear(*this);
        bUsedNiagara=false;
    }
}

void AMPGlassPane::EndPlay(const EEndPlayReason::Type Reason)
{
    ClearGlassEffects();
    Super::EndPlay(Reason);
}

void AMPGlassPane::DispatchReset()
{
    if (!OnGlassReset.IsBound()) return;
    FMPGlassEventData Data;
    Data.Pane=this;
    Data.bRemote=IsGlassReplica();
    Data.HitLocation=GetActorLocation();
    OnGlassReset.Broadcast(Data);
}

void AMPGlassPane::PlayGlassSound(USoundBase* Sound,const FVector& Location,float Gain)
{
    if (!Sound || !AudioProfile || !GetWorld()->AllowAudioPlayback() || GetNetMode()==NM_DedicatedServer) return;
    const float Variation=FMath::Clamp(AudioProfile->PitchVariation,0.f,.5f);
    UGameplayStatics::PlaySoundAtLocation(this,Sound,Location,FRotator::ZeroRotator,
        Gain*FMath::Clamp(AudioProfile->Volume,0.f,3.f),FMath::FRandRange(1.f-Variation,1.f+Variation),0.f,
        AudioProfile->Attenuation,AudioProfile->Concurrency,this);
}

void AMPGlassPane::FinishDebrisSound()
{
    if (Landings.IsEmpty()) return;
    auto Data=Landings[0].Value;
    Landings.RemoveAt(0);
    const double Now=GetWorld()->GetTimeSeconds();
    NextLandingSound=Now+(AudioProfile?FMath::Clamp(AudioProfile->LandingInterval,0.f,.5f):.09f);
    if (!Landings.IsEmpty()) GetWorldTimerManager().SetTimer(DebrisSoundTimer,this,&AMPGlassPane::FinishDebrisSound,
        float(FMath::Max(.001,FMath::Max(NextLandingSound,Landings[0].Key)-Now)),false);
    if (AudioProfile) PlayGlassSound(AudioProfile->LandingSound,Data.LandingLocation,
        FMath::Clamp(.2f+.1f*FMath::Sqrt(float(Data.ShardCount)),.2f,1.f));
    OnGlassDebrisLanded.Broadcast(Data);
}

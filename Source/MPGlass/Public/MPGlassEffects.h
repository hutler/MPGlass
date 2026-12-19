#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Features/IModularFeature.h"
#include "MPGlassEffects.generated.h"

class AMPGlassPane;
class USoundBase;
class USoundAttenuation;
class USoundConcurrency;

UENUM(BlueprintType)
enum class EMPGlassEffect : uint8 { Native, Niagara, Hybrid, Disabled };

USTRUCT(BlueprintType)
struct MPGLASS_API FMPGlassEventData
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly,Category="Glass")
    TObjectPtr<AMPGlassPane> Pane=nullptr;
    UPROPERTY(BlueprintReadOnly,Category="Glass")
    FVector HitLocation=FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly,Category="Glass")
    FVector HitNormal=FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly,Category="Glass")
    FVector ShotDirection=FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly,Category="Glass")
    FVector LandingLocation=FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly,Category="Glass")
    float Energy=0;
    UPROPERTY(BlueprintReadOnly,Category="Glass")
    int32 HitCount=0;
    /** Area detached by this update in local square centimetres. */
    UPROPERTY(BlueprintReadOnly,Category="Glass")
    float DetachedArea=0;
    UPROPERTY(BlueprintReadOnly,Category="Glass")
    float RemainingGlassFraction=1;
    UPROPERTY(BlueprintReadOnly,Category="Glass")
    int32 ShardCount=0;
    UPROPERTY(BlueprintReadOnly,Category="Glass")
    bool bFullyShattered=false;
    UPROPERTY(BlueprintReadOnly,Category="Glass")
    bool bRemote=false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMPGlassEvent,const FMPGlassEventData&,Data);

UCLASS(BlueprintType)
class MPGLASS_API UMPGlassAudioProfile : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Audio")
    TObjectPtr<USoundBase> ImpactSound;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Audio")
    TObjectPtr<USoundBase> CrackSound;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Audio")
    TObjectPtr<USoundBase> ChipSound;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Audio")
    TObjectPtr<USoundBase> CollapseSound;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Audio")
    TObjectPtr<USoundBase> LandingSound;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Audio",meta=(ClampMin="0",ClampMax="3"))
    float Volume=1.f;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Audio",meta=(ClampMin="0",ClampMax="0.5"))
    float PitchVariation=.08f;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Audio")
    TObjectPtr<USoundAttenuation> Attenuation;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Audio")
    TObjectPtr<USoundConcurrency> Concurrency;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Audio",meta=(ClampMin="0",ClampMax="0.5"))
    float LandingInterval=.09f;
};

/** Value payload prepared on workers. All renderer calls run on the game thread. */
struct FMPGlassFragment
{
    FVector Origin,Velocity,Spin;
    FVector4 SizeFloorDelay;
    FLinearColor Tint;
    int32 Shape;
};

/** Borrowed for the duration of PublishBatch. All entries belong to the same world. */
struct FMPGlassFragmentBatch
{
    AMPGlassPane* Pane;
    TConstArrayView<FMPGlassFragment> Fragments;
};

class MPGLASS_API IMPGlassFragmentRenderer : public IModularFeature
{
public:
    static FName Feature() { return TEXT("MPGlassFragmentRenderer"); }
    static IMPGlassFragmentRenderer* Find();
    virtual bool Ready(AMPGlassPane& Pane)=0;
    virtual void Publish(AMPGlassPane& Pane,TConstArrayView<FMPGlassFragment> Fragments)=0;
    virtual void Clear(AMPGlassPane& Pane)=0;
    virtual void PublishBatch(TConstArrayView<FMPGlassFragmentBatch> Batches)
    {
        for (const auto& Batch:Batches) Publish(*Batch.Pane,Batch.Fragments);
    }
};

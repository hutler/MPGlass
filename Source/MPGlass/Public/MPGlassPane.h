#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MPGlassProfile.h"
#include "MPGlassEffects.h"
#include "MPGlassPane.generated.h"

class UGlassRenderComponent;
class UMaterialInterface;
struct FMPGlassState;
struct FMPGlassWork;
class AMPGlassPane;

UENUM(BlueprintType)
enum class EMPGlassOptics : uint8 { Original, Sky, Probe, Far };

struct FMPGlassShot
{
    AMPGlassPane* Pane;
    FVector Start, End;
    float Energy=1.f;
};

UENUM(BlueprintType)
enum class EMPGlassDebris : uint8
{
    FullFlight,      // All fly, only selected pieces stay on the ground.
    SparseFlight,    // Only selected pieces are emitted.
    Adaptive         // Full flight near any local player, sparse in the distance.
};

UENUM(BlueprintType)
enum class EMPGlassPhase : uint8 { Intact, Damaged, Shattered };

/** Replicated only on setup/reset. No UObject references or visual settings. */
USTRUCT()
struct FMPGlassNetSetup
{
    GENERATED_BODY()
    UPROPERTY()
    uint32 Generation=0;
    UPROPERTY()
    FVector2D Size=FVector2D(124,220);
    UPROPERTY()
    int32 Seed=47;
    UPROPERTY()
    FMPGlassWebSettings Web;
};

/** Latest authoritative result. Multiple hits may coalesce between net updates. */
USTRUCT()
struct FMPGlassNetHit
{
    GENERATED_BODY()
    UPROPERTY()
    uint32 Generation=0;
    UPROPERTY()
    int32 Count=0;
    UPROPERTY()
    EMPGlassPhase Phase=EMPGlassPhase::Intact;
    UPROPERTY()
    uint16 X=0;
    UPROPERTY()
    uint16 Z=0;
    UPROPERTY()
    uint8 Energy=0;
    UPROPERTY()
    bool bReverse=false;
    // 0 is a bullet. 1..129 encodes a blast's cosmetic allowance + 1.
    UPROPERTY()
    uint8 BlastBurst=0;
};

/** Local XZ pane centered on the actor. Dimensions are in centimetres. */
UCLASS(Blueprintable)
class MPGLASS_API AMPGlassPane : public AActor
{
    GENERATED_BODY()
public:
    AMPGlassPane();
    virtual void PostLoad() override;
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    /** Native is the original procedural renderer. Niagara requires the optional MPGlassNiagara plugin. */
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Glass|Effects")
    EMPGlassEffect FragmentMode=EMPGlassEffect::Native;
    /** Hybrid uses fewer native shards at LOD1, Niagara at LOD2 and no debris at LOD3. */
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Glass|Effects")
    bool bUseEffectLOD=true;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Glass|Effects",meta=(ClampMin="0",ClampMax="1"))
    float HybridNativeFraction=.35f;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Glass|Audio")
    TObjectPtr<UMPGlassAudioProfile> AudioProfile;
    UFUNCTION(BlueprintPure,Category="Glass|Effects")
    EMPGlassEffect GetActiveFragmentMode() const;
    UFUNCTION(BlueprintPure,Category="Glass|Effects")
    int32 GetNiagaraShardCount() const;
    UFUNCTION(BlueprintCallable,Category="Glass|Effects")
    bool PreloadGlassEffects();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    UPROPERTY(BlueprintAssignable,Category="Glass|Events")
    FMPGlassEvent OnGlassHit;
    UPROPERTY(BlueprintAssignable,Category="Glass|Events")
    FMPGlassEvent OnGlassCracked;
    UPROPERTY(BlueprintAssignable,Category="Glass|Events")
    FMPGlassEvent OnGlassChipped;
    UPROPERTY(BlueprintAssignable,Category="Glass|Events")
    FMPGlassEvent OnGlassShattered;
    UPROPERTY(BlueprintAssignable,Category="Glass|Events")
    FMPGlassEvent OnGlassDebrisLanded;
    UPROPERTY(BlueprintAssignable,Category="Glass|Events")
    FMPGlassEvent OnGlassReset;

    /** Optional shared preset. Web properties take effect on reset. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Profile")
    TObjectPtr<UMPGlassProfile> Profile;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Profile")
    bool bOverrideWeb=false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Profile")
    FMPGlassWebSettings Web;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Profile")
    bool bOverrideShards=false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Profile")
    FMPGlassShardSettings Shards;

    UFUNCTION(BlueprintPure, Category="Glass")
    EMPGlassPhase GetGlassPhase() const;

    UFUNCTION(BlueprintPure, Category="Glass")
    FMPGlassWebSettings GetActiveWeb() const;

    UFUNCTION(BlueprintPure, Category="Glass")
    FMPGlassShardSettings GetShardSettings() const;

    UFUNCTION(BlueprintPure, Category="Glass|Network")
    int32 GetGlassGeneration() const { return int32(NetHit.Generation); }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass", meta=(ClampMin="10",ClampMax="1000"))
    FVector2D Size = FVector2D(124,220);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass")
    int32 Seed = 47;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass")
    float FloorWorldZ = 0.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Performance")
    EMPGlassDebris DebrisMode = EMPGlassDebris::SparseFlight;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Performance", meta=(ClampMin="0",Units="cm"))
    float SparseDistance = 1500.f;

    /** In-plane size about the shard pivot. Does not scale thickness or the hole. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Performance", meta=(ClampMin="0.1",ClampMax="4"))
    float ShardScale = 2.f;

    /** Additional percentage removed after the Keep One In selection. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass|Performance", meta=(ClampMin="0",ClampMax="99"))
    int32 ExtraCullPercent = 20;

    /** Queue only the surviving pane mesh. Damage, traces and collapse stay synchronous. */
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Glass|Performance")
    bool bAsyncSurface=false;

    /** With Probe optics and a bound cube, drop refraction at LOD2/3. */
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Glass|Performance")
    bool bFarOptics=false;

    UFUNCTION(BlueprintPure,Category="Glass|Performance")
    bool IsUsingFarOptics() const { return bUsingFar; }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass")
    FLinearColor Tint = FLinearColor(.24f,.56f,.68f,.135f);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass")
    TObjectPtr<UMaterialInterface> GlassMaterial;

    /** Choose before grouping and assigning a custom MID. Probe and Far need GlassEnvironment. */
    UFUNCTION(BlueprintCallable, Category="Glass")
    bool SetGlassOptics(EMPGlassOptics Variant);

    UPROPERTY()
    TArray<TObjectPtr<UMaterialInterface>> OpticsMaterials;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Glass")
    TObjectPtr<UMaterialInterface> EdgeMaterial;

    UFUNCTION(BlueprintCallable, Category="Glass")
    void ResetGlass();

    /** Returns false for empty space, including existing holes. */
    UFUNCTION(BlueprintPure, Category="Glass")
    bool TraceGlass(FVector Start, FVector End, FVector& HitPoint) const;

    UFUNCTION(BlueprintCallable, Category="Glass")
    bool ShootGlass(FVector Start, FVector End, float Energy=1.f);

    /** Immediately open this pane. Niagara only, with no CPU debris fallback. */
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Glass|Explosion")
    bool ShatterInstant(FVector ExplosionOrigin,float Strength=1.f,int32 MaxParticles=32);

    /** Open every pane intersecting a sphere. Radius in cm. Budget is shared by the whole blast. */
    UFUNCTION(BlueprintCallable,BlueprintAuthorityOnly,Category="Glass|Explosion",meta=(WorldContext="WorldContextObject"))
    static int32 ShatterInRadius(const UObject* WorldContextObject,FVector ExplosionOrigin,float Radius=350.f,
        float Strength=1.f,int32 ParticleBudget=512);

    /** Share one renderer for 2–16 stationary panes with identical rotation, unit scale and materials. */
    UFUNCTION(BlueprintCallable, Category="Glass|Performance")
    static bool GroupRendering(const TArray<AMPGlassPane*>& Panes);

    /** Ordered neighbors. Adapt proxy sizes as the local camera changes LOD. */
    UFUNCTION(BlueprintCallable, Category="Glass|Performance")
    static bool GroupRenderingAdaptive(const TArray<AMPGlassPane*>& Panes);

    /** Number of panes in this renderer, or zero when rendered independently. */
    UFUNCTION(BlueprintPure, Category="Glass|Performance")
    int32 GetRenderGroupSize() const { return RenderGroupSize; }

    /** Synchronous game-thread entry. Independent panes prepare cuts in parallel. */
    static int32 ShootBatch(TConstArrayView<FMPGlassShot> Shots);

    UFUNCTION(BlueprintPure, Category="Glass")
    int32 GetDetachedCount() const;

    /** Independent rigid pieces emitted, including those already on the floor. */
    UFUNCTION(BlueprintPure, Category="Glass")
    int32 GetShardCount() const;

    /** Pieces selected for the floor, including ones still airborne. */
    UFUNCTION(BlueprintPure, Category="Glass")
    int32 GetRetainedShardCount() const;

    /** Current visual tier. Logical impacts and trace holes are independent of this value. */
    UFUNCTION(BlueprintPure, Category="Glass|Performance")
    int32 GetGlassLOD() const;

    int32 GetFlyingBatchCount() const;
    int32 GetSettledBatchCount() const;
    int32 GetLastUpdatedRegionCount() const;

    /** Number of hits on solid glass since the last reset. */
    UFUNCTION(BlueprintPure, Category="Glass")
    int32 GetImpactCount() const;

    /** Area still carried by the frame, from 1 (intact) to 0 (open). */
    UFUNCTION(BlueprintPure, Category="Glass")
    float GetRemainingGlassFraction() const;

    UFUNCTION(BlueprintPure, Category="Glass")
    bool IsFullyShattered() const;

private:
    friend class UGlassGroupSubsystem;
    UPROPERTY(ReplicatedUsing=OnRep_Glass)
    FMPGlassNetSetup NetSetup;
    UPROPERTY(ReplicatedUsing=OnRep_Glass)
    FMPGlassNetHit NetHit;

    UFUNCTION()
    void OnRep_Glass();

    bool bNetReady=false;
    uint32 AppliedGeneration=0;
    int32 AppliedCount=0;
    bool IsGlassReplica() const;
    void ResetLocal();
    static void BlastInternal(TConstArrayView<AMPGlassPane*> Panes,FVector Origin,float Strength,
        int32 Budget,int32 PerPane,const FMPGlassNetHit* Replay,bool bSilent);
    void NotifyNetHit(FVector Hit,FVector Direction,float Energy);
    static int32 ShootInternal(TConstArrayView<FMPGlassShot> Shots,const FMPGlassNetHit* Replay,bool bSilent);
    double FlightStart() const;
    void ScheduleLanding(double Deadline);
    void AdvanceLandings(double Now);
    UPROPERTY(VisibleAnywhere, Category="Glass")
    TObjectPtr<UGlassRenderComponent> RenderSurface;
    UPROPERTY()
    TObjectPtr<USceneComponent> SheetMesh_DEPRECATED;

    UPROPERTY()
    TObjectPtr<UMaterialInterface> FlightGlass;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> FlightRim;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> FlightInstance;
    UPROPERTY(Transient)
    TObjectPtr<UGlassRenderComponent> FlightMesh;

    UPROPERTY(Transient)
    TObjectPtr<UGlassRenderComponent> Ground;

    TSharedPtr<FMPGlassState> State;
    FTimerHandle ViewTimer;
    int32 RenderGroupSize=0;
    int32 GroupPhase=INDEX_NONE;
    bool bUsingFar=false;
    void ScheduleView();
    void ApplyFragments(FMPGlassWork& Work);
    void RefreshOptics(int32 LOD);
    void SetOpticalPair(UGlassRenderComponent* Mesh,bool Far,bool Cluster);
    int32 EstimateLOD(int32 Previous) const;
    int32 ChooseLOD() const;
    void RefreshLOD();
    void QueueSurface(const FMPGlassWork& Work);
    void PublishSurface(FMPGlassWork& Work);
    void UpdateGround();
    void DispatchHit(const FMPGlassWork& Work);
    void DispatchReset();
    void ClearGlassEffects();
    void PlayGlassSound(USoundBase* Sound,const FVector& Location,float Gain);
    FTimerHandle DebrisSoundTimer;
    TArray<TPair<double,FMPGlassEventData>> Landings;
    double NextLandingSound=0;
    void FinishDebrisSound();
    bool bStartingGlass=false;
    bool bUsedNiagara=false;
    bool bWarnedFallback=false;
    uint32 LocalSerial=0;
    void ApplyHit(FMPGlassWork& Work);
};

/** Opt-in replicated pane. Shoot and reset on the server via an owned weapon or pawn. */
UCLASS(Blueprintable)
class MPGLASS_API AMPGlassReplicatedPane : public AMPGlassPane
{
    GENERATED_BODY()
public:
    AMPGlassReplicatedPane();
};

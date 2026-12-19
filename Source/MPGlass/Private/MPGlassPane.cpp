#include "MPGlassPane.h"
#include "Net/UnrealNetwork.h"
#include "Async/ParallelFor.h"
#include "Async/Async.h"
#include "Tasks/Task.h"
#include "GlassSheet.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Camera/PlayerCameraManager.h"
#include "TimerManager.h"
#include "HAL/IConsoleManager.h"
#include "GlassRenderComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
TAutoConsoleVariable<int32> ForceLOD(TEXT("mp.Glass.ForceLOD"),-1,
    TEXT("-1: screen size, 0: full, 1: medium, 2: flat, 3: distant."));

int32 ScreenTier(double Distance,int32 Previous)
{
    // Distance normalized to a 215 cm pane at 82 degrees horizontal FOV.
    constexpr double Limits[]={500.,1200.,2500.};
    int32 Level=FMath::Max(Previous,0);
    while (Level<3 && Distance>Limits[Level]*(Previous<0?1.:1.15)) ++Level;
    while (Level>0 && Distance<Limits[Level-1]*.85) --Level;
    return Level;
}

bool IsBenchmark()
{
    static const bool Enabled=FParse::Param(FCommandLine::Get(),TEXT("GlassBench"));
    return Enabled;
}

FVector Plane(FVector2D P, double Y=0) { return FVector(P.X,Y,P.Y); }

struct FGlassMeshBatch : FGlassStreams
{
    void ResetStreams()
    {
        V.Reset(); C.Reset(); Basis.Reset(); I.Reset();
    }
    void Reserve(int32 Count)
    {
        V.Reserve(Count);
        C.Reserve(Count);
        Basis.Reserve(2*Count);
        I.Reserve(Count*3/2);
    }
    void Vertex(FVector P,FColor Color,FVector Normal=FVector::RightVector)
    {
        V.Emplace(P);
        C.Add(Color);
        Basis.Emplace(FVector3f::ForwardVector);
        Basis.Emplace(FVector3f(Normal));
        Basis.Last().Vector.W=127;
    }
    void Quad(FVector A,FVector B,FVector D,FVector E,FColor Color)
    {
        const int N=V.Num();
        Vertex(A,Color); Vertex(B,Color); Vertex(D,Color); Vertex(E,Color);
        I.Append({N,N+1,N+2,N,N+2,N+3});
    }
    void Fan(int Start)
    {
        for (int i=Start+2;i<V.Num();++i) I.Append({Start,i-1,i});
    }
    void Bridge(int32 A,int32 B,int32 C0,int32 D)
    {
        I.Append({A,B,C0,A,C0,D});
    }
};

// The optical crack is a pair of facets through the panel thickness. A small
// chip field sits on the main seam and fades out towards the crack tips.
void DrawFracture(FGlassMeshBatch& Mesh,const MPGlass::FBond& Edge,bool bExposed,int32 LOD)
{
    const FVector2D Axis=Edge.B-Edge.A;
    const double Length=Axis.Size();
    if (Length<.01) return;
    const FVector2D D=Axis/Length, N(-D.Y,D.X);
    const bool Ray=Edge.Line==MPGlass::EFractureLine::Ray;
    const bool Split=Edge.Line==MPGlass::EFractureLine::Split;
    if (LOD==2 && Split && !bExposed) return;
    const double V=Edge.Visibility;
    const double Contrast=Ray?.23+.77*Edge.RayWeight:Edge.Variation;
    if (!bExposed && ((Split && Edge.Variation<.69f) || (!Ray && Contrast<.25*(1.-V)))) return;
    const double Width=bExposed?.165:(Ray?.062+.17*Contrast*Contrast:(Split?.05:.07+.069*Contrast))*(.49+.78*V);
    const float Light=bExposed?.94f:float((.34+.5*Contrast+.16*V)*(.46+.54*V));
    auto Color=[](float K){return FLinearColor(K*.79f,K,K*.97f).ToFColor(false);};
    auto Streak=[&](FVector2D A,FVector2D B,double W,double Tip,float Brightness,double Layer)
    {
        const auto Side=FVector2D(A.Y-B.Y,B.X-A.X).GetSafeNormal();
        Mesh.Quad(Plane(A-Side*W,Layer),Plane(B-Side*Tip,Layer),
            Plane(B+Side*Tip,Layer),Plane(A+Side*W,Layer),Color(Brightness));
    };
    FRandomStream Noise(int32(Edge.Variation*16000000.f));
    const double End=bExposed||Ray?1.:Noise.FRandRange(.68f,1.04f);
    const FVector2D B=Edge.A+Axis*End;
    Streak(Edge.A,B,Width,Width*(bExposed?1.:.60),Light,-.205);
    if (LOD==2) return;
    if (bExposed || Ray || V>.65)
        Streak(Edge.A+N*Width,B+N*Width,Width*.6,Width*.32,Light*.73f,.205);
    if (bExposed || (Ray && Contrast>.55))
    {
        Mesh.Quad(Plane(Edge.A,-.21),Plane(B,-.21),Plane(B,.21),Plane(Edge.A,.21),Color(Light*.52f));
        Streak(Edge.A-N*Width*1.35,B-N*Width,Width*.56,Width*.2,.125f,-.213);
    }
    if (LOD==1) return;
    // Intermittent, tapered sister cracks. They are visual fissures only,
    // contained within this real edge's neighbourhood.
    if (Length>2.5 && (Ray || Contrast>.74))
    {
        const auto Branch=Edge.A+Axis*Noise.FRandRange(.05f,.28f);
        const auto Turn=Edge.A+Axis*.55+N*Noise.FRandRange(.28f,.8f);
        Streak(Branch,Turn,.062,.032,Light*.82f,.17);
        Streak(Turn,Edge.A+Axis*.94,.032,.009,Light*.65f,.17);
    }
    const int Count=FMath::Min(6,int(Length*(.12+.32*V)+Noise.FRand()));
    for (int i=0;i<Count;++i)
    {
        const auto P=Edge.A+Axis*Noise.FRandRange(.02f,.97f);
        const auto Side=N*(Noise.FRand()>.5f?1.:-1.);
        const double Scale=Noise.FRandRange(.44f,1.55f)*(bExposed?1.:.42+.83*V);
        const auto Q=P+(D*Noise.FRandRange(-1.3f,1.3f)+Side*Noise.FRandRange(.25f,.89f))*Scale;
        const auto Tip=Q+D*Scale*Noise.FRandRange(.25f,1.04f);
        // Two triangles per glint, sharing the chipped corner.
        const int Base=Mesh.V.Num();
        Mesh.Vertex(Plane(P-D*.08*Scale,-.218),Color(Light));
        Mesh.Vertex(Plane(P+D*.08*Scale,-.218),Color(Light));
        Mesh.Vertex(Plane(Q,-.218),Color(Light*.94f));
        Mesh.Vertex(Plane(Tip,-.218),Color(Light*.68f));
        Mesh.I.Append({Base,Base+1,Base+2,Base+1,Base+2,Base+3});
        if (Noise.FRand()>.68f)
        {
            Streak(P,P+D*Scale*1.5+Side*Scale*.22,.093*Scale,.013,.93f,-.219);
            if (bExposed || Contrast>.62)
                Mesh.Quad(Plane(P,-.20),Plane(P+D*Scale*.36,-.17),Plane(Q,.17),
                    Plane(Q-D*.09,.16),Color(Noise.FRandRange(.16f,.74f)));
        }
    }
}

// Extra chords inside convex, attached cells. Shared spoke endpoints use the
// same deterministic interpolation on both sides, including after a web cut.
void DrawFineWeb(FGlassMeshBatch& Mesh,const MPGlass::FSheet& Sheet,const MPGlass::FCell& Cell)
{
    const MPGlass::FBond* Spoke=nullptr;
    for (int32 Id:Cell.Edges)
    {
        const auto& E=Sheet.Bonds[Id];
        if (E.Line!=MPGlass::EFractureLine::Ray || E.Visibility<=0 || E.Web==INDEX_NONE) continue;
        if (!Spoke) { Spoke=&E; continue; }
        if (Spoke->Web!=E.Web) continue;
        auto ChordPoint=[](const MPGlass::FBond& Ray)
        {
            return FMath::Lerp(Ray.A,Ray.B,.41+.18*Ray.Variation);
        };
        const auto A=ChordPoint(*Spoke),B=ChordPoint(E);
        const auto N=FVector2D(A.Y-B.Y,B.X-A.X).GetSafeNormal();
        const double Strength=FMath::Min(E.Visibility,Spoke->Visibility);
        const double Width=.038+.051*Strength;
        const uint8 L=uint8(52+Strength*(80+70*E.Variation));
        Mesh.Quad(Plane(A-N*Width,-.209),Plane(B-N*Width*.6,-.209),
            Plane(B+N*Width*.6,-.209),Plane(A+N*Width,-.209),FColor(L*4/5,L,L));
        return;
    }
}

struct FShard
{
    TArray<int32> Cells;
    FVector2D Pivot=FVector2D::ZeroVector;
    FVector Center, Velocity;
    double Delay=0,Area=0;
};

constexpr int Columns=3, Rows=4, RegionCount=Columns*Rows;

struct FRegion
{
    // Stable IDs plus their last geometry edit. Signed edge values also encode
    // transitions between an interior seam and the rim of a hole.
    TArray<FIntPoint> Faces, Lines;
    FGlassSnapshot FaceData,LineData,FineData;
};

struct FFlightBatch : FGlassMeshBatch
{
    void Vertex(FVector P,FColor Color) { FGlassMeshBatch::Vertex(P,Color,FVector::UpVector); }
    void Bake(int32 Start,const FShard& S,double Duration,const FVector& Landing)
    {
        const FVector2D Speed(S.Velocity.X,S.Velocity.Y);
        const auto D=Speed.SizeSquared()>.0001?Speed.GetSafeNormal():FVector2D(1,0);
        for (int32 i=Start;i<this->V.Num();++i)
        {
            const FVector Local(V[i]);
            UV.Emplace(Local.X,Local.Z);
            UV.Emplace(Local.Y,S.Delay);
            UV.Emplace(Speed);
            UV.Emplace(S.Velocity.Z,Duration);
            V[i]=FVector3f(Landing+FVector(D.X*Local.X+D.Y*Local.Z,D.Y*Local.X-D.X*Local.Z,Local.Y));
        }
    }
};
}

struct FMPGlassState
{
    MPGlass::FSheet Sheet;
    TArray<FShard> Shards;
    FRandomStream Random;
    FVector InitialScale;
    TArray<int32> ShardForCell;
    FRegion Cached[RegionCount];
    TArray<double> LandTimes;
    double NextLanding=DBL_MAX;
    int32 LOD=INDEX_NONE,Settled=0,LODCredit=0;
    double Launch=0.;
    uint64 FlightId=0;
    FFlightBatch FlightFaces,FlightRims;
    TArray<int32> BackBevels;
    FBox FlightBounds{ForceInit};
    FBox SurfaceBounds{ForceInit};
    // Compact world-space polygon loops can be retessellated after the sheet is released.
    TArray<FVector3f> FloorPoints;
    TArray<int32> FloorEnds;
    FBox GroundBounds{ForceInit};
    int32 PieceCount=0,Retained=0,FinalCells=0,NiagaraCount=0;
    int32 BlastHits=0;
    EMPGlassEffect LastMode=EMPGlassEffect::Native;
    int32 CullRemainder=0;
    int32 UpdatedRegions=0;
    uint64 SurfaceRevision=0;
    UE::Tasks::FTask SurfaceTask;
};

AMPGlassPane::AMPGlassPane()
{
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.bStartWithTickEnabled=false;
    RenderSurface=CreateDefaultSubobject<UGlassRenderComponent>("GlassSurface");
    SetRootComponent(RenderSurface);
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Pane(TEXT("/MPGlass/M_Pane.M_Pane"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Rim(TEXT("/MPGlass/M_Solid.M_Solid"));
    GlassMaterial=Pane.Object;
    EdgeMaterial=Rim.Object;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Flight(TEXT("/MPGlass/M_Flight.M_Flight"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Edge(TEXT("/MPGlass/M_FlightRim.M_FlightRim"));
    FlightGlass=Flight.Object;
    FlightRim=Edge.Object;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Sky(TEXT("/MPGlass/M_Pane_Sky"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> SkyFlight(TEXT("/MPGlass/M_Flight_Sky"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Probe(TEXT("/MPGlass/M_Pane_Probe"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> ProbeFlight(TEXT("/MPGlass/M_Flight_Probe"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Far(TEXT("/MPGlass/M_Pane_Far"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> FarFlight(TEXT("/MPGlass/M_Flight_Far"));
    OpticsMaterials={Pane.Object,Flight.Object,Sky.Object,SkyFlight.Object,Probe.Object,ProbeFlight.Object,Far.Object,FarFlight.Object};
}

bool AMPGlassPane::SetGlassOptics(EMPGlassOptics Variant)
{
    const int32 Slot=int32(Variant)*2;
    if (RenderSurface->IsSourceOnly() || !OpticsMaterials.IsValidIndex(Slot+1) ||
        !OpticsMaterials[Slot] || !OpticsMaterials[Slot+1] || GetFlyingBatchCount()) return false;
    bUsingFar=false;
    GlassMaterial=OpticsMaterials[Slot];
    FlightGlass=OpticsMaterials[Slot+1];
    FlightInstance=nullptr;
    RenderSurface->SetMaterial(0,GlassMaterial);
    if (IsValid(Ground)) Ground->SetMaterial(0,GlassMaterial);
    return true;
}

void AMPGlassPane::PostLoad()
{
    Super::PostLoad();
    if (IsTemplate()) return;
    // The sample map and older placed actors stored their transform on the
    // old "Glass" component. Preserve the placement before retiring it.
    if (USceneComponent* Legacy=SheetMesh_DEPRECATED.Get())
    {
        Legacy->ConditionalPostLoad();
        RenderSurface->SetRelativeTransform(Legacy->GetRelativeTransform());
        SetRootComponent(RenderSurface);
        Legacy->DestroyComponent();
        SheetMesh_DEPRECATED=nullptr;
    }
    ResetGlass();
}

void AMPGlassPane::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    ResetGlass();
}

AMPGlassReplicatedPane::AMPGlassReplicatedPane()
{
    bReplicates=true;
    SetReplicateMovement(false);
    SetNetUpdateFrequency(15.f);
}

void AMPGlassPane::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMPGlassPane,NetSetup);
    DOREPLIFETIME(AMPGlassPane,NetHit);
}

bool AMPGlassPane::IsGlassReplica() const
{
    return GetIsReplicated() && GetNetMode()==NM_Client;
}

EMPGlassPhase AMPGlassPane::GetGlassPhase() const
{
    if (IsGlassReplica()) return NetHit.Phase;
    return IsFullyShattered()?EMPGlassPhase::Shattered:
        (GetImpactCount()?EMPGlassPhase::Damaged:EMPGlassPhase::Intact);
}

FMPGlassWebSettings AMPGlassPane::GetActiveWeb() const
{
    return State?State->Sheet.WebSettings:Web;
}

FMPGlassShardSettings AMPGlassPane::GetShardSettings() const
{
    auto Result=Profile && !bOverrideShards?Profile->Shards:Shards;
    Result.Sanitize();
    return Result;
}

void AMPGlassPane::BeginPlay()
{
    Super::BeginPlay();
    PreloadGlassEffects();
    if (IsGlassReplica())
    {
        ResetLocal();
        bNetReady=true;
        OnRep_Glass();
    }
    else
    {
        bNetReady=true;
        bStartingGlass=true;
        ResetGlass();
        bStartingGlass=false;
    }
}

void AMPGlassPane::ResetGlass()
{
    if (bNetReady && IsGlassReplica()) return;
    ResetLocal();
    if (!bNetReady) return;
    if (!GetIsReplicated() || !HasAuthority())
    {
        if (!bStartingGlass) DispatchReset();
        return;
    }
    FlushNetDormancy();
    if (++NetSetup.Generation==0) ++NetSetup.Generation;
    NetSetup.Size=State->Sheet.HalfSize*2.;
    NetSetup.Seed=Seed;
    NetSetup.Web=State->Sheet.WebSettings;
    NetHit=FMPGlassNetHit{};
    NetHit.Generation=NetSetup.Generation;
    ForceNetUpdate();
    if (!bStartingGlass) DispatchReset();
}

void AMPGlassPane::NotifyNetHit(FVector Hit,FVector Direction,float Energy)
{
    if (!bNetReady || !GetIsReplicated() || !HasAuthority()) return;
    FlushNetDormancy();
    const auto Local=GetActorTransform().InverseTransformPosition(Hit);
    auto Pack=[](double P,double Span)
    {
        return uint16(FMath::RoundToInt(FMath::Clamp(.5+P/Span,0.,1.)*65535.));
    };
    NetHit.X=Pack(Local.X,NetSetup.Size.X);
    NetHit.Z=Pack(Local.Z,NetSetup.Size.Y);
    NetHit.Energy=uint8(FMath::Clamp(FMath::RoundToInt(FMath::Min(Energy,3.f)*85.f),1,255));
    NetHit.bReverse=GetActorTransform().InverseTransformVector(Direction).Y<0;
    NetHit.Count=GetImpactCount();
    NetHit.Phase=GetGlassPhase();
    ForceNetUpdate();
}

void AMPGlassPane::OnRep_Glass()
{
    // Both RepNotifies enter here; never combine a hit with the previous profile.
    if (!bNetReady || !IsGlassReplica() || !NetHit.Generation ||
        NetSetup.Generation!=NetHit.Generation) return;
    const bool bInitial=AppliedGeneration==0;
    if (AppliedGeneration!=NetHit.Generation)
    {
        Size=NetSetup.Size;
        Seed=NetSetup.Seed;
        ResetLocal();
        State->Sheet.WebSettings=NetSetup.Web;
        State->Sheet.WebSettings.Sanitize();
        AppliedGeneration=NetHit.Generation;
        AppliedCount=0;
        if (!bInitial) DispatchReset();
    }
    if (NetHit.Count<=AppliedCount) return;
    AppliedCount=NetHit.Count;
    if (NetHit.BlastBurst)
    {
        AMPGlassPane* Self=this;
        BlastInternal(MakeArrayView(&Self,1),FVector::ZeroVector,NetHit.Energy/85.f,
            NetHit.BlastBurst-1,128,&NetHit,bInitial);
        return;
    }
    const auto H=State->Sheet.HalfSize;
    const auto Unpack=[](uint16 N,double Extent)
    {
        return FMath::Clamp((double(N)/65535.*2.-1.)*Extent,-Extent+.001,Extent-.001);
    };
    const FVector P(Unpack(NetHit.X,H.X),0,Unpack(NetHit.Z,H.Y));
    const FVector D(0,NetHit.bReverse?-10.:10.,0);
    const auto T=GetActorTransform();
    const FMPGlassShot Shot{this,T.TransformPosition(P-D),T.TransformPosition(P+D),NetHit.Energy/85.f};
    ShootInternal(MakeArrayView(&Shot,1),&NetHit,bInitial);
}

void AMPGlassPane::ResetLocal()
{
    ClearGlassEffects();
    if (ViewTimer.IsValid() && GetWorld()) GetWorldTimerManager().ClearTimer(ViewTimer);
    SetActorTickEnabled(false);
    State=MakeShared<FMPGlassState>();
    State->Sheet.HalfSize=FVector2D(FMath::Clamp(Size.X,10.,1000.),FMath::Clamp(Size.Y,10.,1000.))*.5;
    State->Sheet.WebSettings=Profile && !bOverrideWeb?Profile->Web:Web;
    State->Sheet.WebSettings.Sanitize();
    State->Random.Initialize(Seed);
    if (IsValid(FlightMesh))
    {
        FlightMesh->ClearSections();
        FlightMesh->Commit(FBox(ForceInit),false);
    }
    if (IsValid(Ground))
    {
        Ground->ClearSections();
        Ground->Commit(FBox(ForceInit),false);
    }
    bUsingFar=false;
    RenderSurface->ClearSections();
    if (bFarOptics) FlightInstance=nullptr;
    if (FlightInstance && GlassMaterial)
        CastChecked<UMaterialInstanceDynamic>(FlightInstance)->CopyMaterialUniformParameters(GlassMaterial);
    RenderSurface->SetMaterial(0,GlassMaterial);
    RenderSurface->SetMaterial(1,EdgeMaterial);
    FGlassMeshBatch Intact;
    const auto H=State->Sheet.HalfSize;
    Intact.Quad({-H.X,0,-H.Y},{H.X,0,-H.Y},{H.X,0,H.Y},{-H.X,0,H.Y},Tint.ToFColor(false));
    // Include the decorative chips that extend just outside the perimeter.
    State->SurfaceBounds=FBox(FVector(-H.X-5,-1,-H.Y-5),FVector(H.X+5,1,H.Y+5));
    Intact.Seal();
    RenderSurface->SetSection(0,MoveTemp(Intact));
    RenderSurface->Commit(State->SurfaceBounds,false);
    if (bFarOptics && HasActorBegunPlay()) ScheduleView();
}

double AMPGlassPane::FlightStart() const { return State ? State->Launch : 0.; }
int32 AMPGlassPane::GetFlyingBatchCount() const { return State ? State->LandTimes.Num() : 0; }
int32 AMPGlassPane::GetSettledBatchCount() const { return State ? State->Settled : 0; }
int32 AMPGlassPane::GetGlassLOD() const { return State ? FMath::Max(State->LOD,0) : 0; }

int32 AMPGlassPane::ChooseLOD() const
{
    return EstimateLOD(State->LOD);
}

int32 AMPGlassPane::EstimateLOD(int32 Previous) const
{
    const int32 Forced=ForceLOD.GetValueOnGameThread();
    if (Forced>=0) return FMath::Min(Forced,3);
    const double Height=2.*State->Sheet.HalfSize.Y*FMath::Abs(GetActorScale3D().Z);
    double Best=DBL_MAX;
    for (auto It=GetWorld()->GetPlayerControllerIterator();It;++It)
    {
        auto* PC=It->Get();
        if (!PC || !PC->IsLocalController()) continue;
        FVector Eye;
        FRotator Rotation;
        PC->GetPlayerViewPoint(Eye,Rotation);
        const double FOV=PC->PlayerCameraManager ? PC->PlayerCameraManager->GetFOVAngle() : 82.;
        const double Scale=FMath::Tan(FMath::DegreesToRadians(FMath::Clamp(FOV,1.,179.)*.5))
            /FMath::Tan(FMath::DegreesToRadians(41.));
        Best=FMath::Min(Best,FVector::Distance(Eye,GetActorLocation())*Scale*215./FMath::Max(1.,Height));
    }
    return Best==DBL_MAX ? 0 : ScreenTier(Best,Previous);
}

int32 AMPGlassPane::GetDetachedCount() const
{
    if (!State) return 0;
    return State->FinalCells ? State->FinalCells : State->Sheet.Cells.Num()-State->Sheet.AttachedCount;
}

int32 AMPGlassPane::GetNiagaraShardCount() const { return State ? State->NiagaraCount:0; }
EMPGlassEffect AMPGlassPane::GetActiveFragmentMode() const {return State && GetImpactCount()?State->LastMode:FragmentMode;}

int32 AMPGlassPane::GetShardCount() const
{
    return State ? State->PieceCount : 0;
}

int32 AMPGlassPane::GetRetainedShardCount() const
{
    return State ? State->Retained : 0;
}

int32 AMPGlassPane::GetLastUpdatedRegionCount() const
{
    return State ? State->UpdatedRegions : 0;
}

int32 AMPGlassPane::GetImpactCount() const
{
    if (bNetReady && IsGlassReplica()) return AppliedCount;
    return State ? State->BlastHits+State->Sheet.Impacts.Num() : 0;
}

float AMPGlassPane::GetRemainingGlassFraction() const
{
    return State ? float(State->Sheet.RemainingFraction) : 1.f;
}

bool AMPGlassPane::IsFullyShattered() const
{
    return State && (State->BlastHits || State->FinalCells || (!State->Sheet.Cells.IsEmpty() && State->Sheet.AttachedCount==0));
}

bool AMPGlassPane::TraceGlass(FVector Start,FVector End,FVector& HitPoint) const
{
    if (!State || IsFullyShattered()) return false;
    const auto& T=GetActorTransform();
    const FVector A=T.InverseTransformPosition(Start), B=T.InverseTransformPosition(End);
    if (FMath::Abs(B.Y-A.Y)<1.e-7) return false;
    const double Alpha=-A.Y/(B.Y-A.Y);
    if (Alpha<0 || Alpha>1) return false;
    const FVector H=A+(B-A)*Alpha;
    const FVector2D P(H.X,H.Z);
    const auto& Sheet=State->Sheet;
    if (FMath::Abs(P.X)>Sheet.HalfSize.X || FMath::Abs(P.Y)>Sheet.HalfSize.Y) return false;
    if (!Sheet.Cells.IsEmpty() && Sheet.FindCell(P)==INDEX_NONE) return false;
    HitPoint=Start+(End-Start)*Alpha;
    return true;
}

// Worker input is captured on the game thread. No UObject access or mesh
// submission is allowed between dispatch and the ParallelFor join.
struct FMPGlassWork
{
    FGlassMeshBatch Surface,Cracks;
    int32 Updated=0;
    FMPGlassState* State;
    FVector Hit,Direction;
    FTransform T;
    float Energy,FloorWorldZ;
    int32 Seed;
    FColor Color;
    EMPGlassEffect Mode=EMPGlassEffect::Native;
    float NativeFraction=0;
    float Area=0;
    bool bCracked=false;
    int32 Launched=0;
    FVector LandingSum=FVector::ZeroVector;
    double FallTime=0;
    uint32 Serial=0;
    TArray<FMPGlassFragment> Particles;
    bool bSparse=false;
    FMPGlassShardSettings Settings;
    bool bReplica=false,bFinish=false,bSilent=false;
    float ShardScale=1.f;
    int32 ExtraCullPercent=0;
    bool bLODChange=false,bDeferred=false;
    FFlightBatch Faces,Rims;
    FBox Travel{ForceInit},Rest{ForceInit};
    double LaunchOffset=0,LastLanding=0,GeometryMs=0,SurfaceMs=0;

    void PrepareGeometry();
    void PrepareSheet();
    void PrepareFlight();
};

bool AMPGlassPane::ShatterInstant(FVector ExplosionOrigin,float Strength,int32 MaxParticles)
{
    if (!State || !GetWorld() || GetNetMode()==NM_Client || IsFullyShattered() ||
        ExplosionOrigin.ContainsNaN() || !FMath::IsFinite(Strength) || Strength<=0) return false;
    AMPGlassPane* Self=this;
    BlastInternal(MakeArrayView(&Self,1),ExplosionOrigin,Strength,MaxParticles,128,nullptr,false);
    return true;
}

int32 AMPGlassPane::ShatterInRadius(const UObject* WorldContextObject,FVector ExplosionOrigin,
    float Radius,float Strength,int32 ParticleBudget)
{
    auto* World=GEngine?GEngine->GetWorldFromContextObject(WorldContextObject,EGetWorldErrorMode::ReturnNull):nullptr;
    if (!World || World->GetNetMode()==NM_Client || ExplosionOrigin.ContainsNaN() ||
        !FMath::IsFinite(Radius) || Radius<=0 || !FMath::IsFinite(Strength) || Strength<=0) return 0;
    TArray<AMPGlassPane*> Targets;
    for (TActorIterator<AMPGlassPane> It(World);It;++It)
    {
        auto* P=*It;
        if (!IsValid(P) || !P->State || P->IsFullyShattered()) continue;
        // Panes have no collision body. Test the closest point of the rotated
        // rectangle, including edge hits where its centre is outside the blast.
        const auto& T=P->GetActorTransform();
        const auto H=P->State->Sheet.HalfSize;
        const auto L=T.InverseTransformPosition(ExplosionOrigin);
        const auto Nearest=T.TransformPosition({FMath::Clamp(L.X,-H.X,H.X),0,FMath::Clamp(L.Z,-H.Y,H.Y)});
        if (FVector::DistSquared(Nearest,ExplosionOrigin)<=FMath::Square(double(Radius))) Targets.Add(P);
    }
    if (Targets.Num()) BlastInternal(Targets,ExplosionOrigin,Strength,ParticleBudget,32,nullptr,false);
    return Targets.Num();
}

void AMPGlassPane::BlastInternal(TConstArrayView<AMPGlassPane*> Panes,FVector Origin,float Strength,
    int32 Budget,int32 PerPane,const FMPGlassNetHit* Replay,bool bSilent)
{
    check(IsInGameThread() && Panes.Num());
    Budget=FMath::Clamp(Budget,0,4096);
    Strength=FMath::Clamp(Strength,1.f/85.f,3.f);
    auto* FX=!bSilent && Budget && FApp::CanEverRender() && Panes[0]->GetNetMode()!=NM_DedicatedServer
        ? IMPGlassFragmentRenderer::Find():nullptr;
    TArray<FMPGlassWork,TInlineAllocator<1>> Jobs;
    TArray<FMPGlassFragmentBatch,TInlineAllocator<1>> Batches;
    Jobs.SetNum(Panes.Num());
    for (int32 I=0;I<Panes.Num();++I)
    {
        auto* P=Panes[I];
        auto& Job=Jobs[I];
        const auto T=P->GetActorTransform();
        const auto H=P->State->Sheet.HalfSize;
        const auto WebSettings=P->State->Sheet.WebSettings;
        const int32 Hits=Replay?Replay->Count:P->GetImpactCount()+1;
        const int32 Cells=P->State->Sheet.Cells.Num();
        const double Fraction=P->GetRemainingGlassFraction();
        const int32 Limit=FMath::Min(PerPane,Budget/Panes.Num()+int32(I<Budget%Panes.Num()));
        const int32 Count=Replay?Limit:FMath::Clamp(FMath::CeilToInt(Fraction*Limit),0,Limit);
        Job.Hit=T.GetLocation();
        Job.Direction=Replay?FRotator(FRotator::DecompressAxisFromShort(Replay->Z),
            FRotator::DecompressAxisFromShort(Replay->X),0.).Vector():(Job.Hit-Origin).GetSafeNormal();
        if (Job.Direction.IsNearlyZero()) Job.Direction=P->GetActorRightVector();
        Job.Energy=Strength;
        Job.Area=4.*H.X*H.Y*Fraction;
        Job.bReplica=Replay!=nullptr;
        Job.bSilent=bSilent;

        // A pending surface worker owns its old snapshot. Invalidate its
        // callback without waiting on the fracture graph or building a reset mesh.
        P->ClearGlassEffects();
        if (P->ViewTimer.IsValid()) P->GetWorldTimerManager().ClearTimer(P->ViewTimer);
        P->SetActorTickEnabled(false);
        if (Cells || P->State->SurfaceTask.IsValid() || P->State->Sheet.Impacts.Num())
            P->State=MakeShared<FMPGlassState>();
        auto& S=*P->State;
        S.Sheet.HalfSize=H;
        S.Sheet.WebSettings=WebSettings;
        S.Sheet.RemainingFraction=0.;
        S.BlastHits=Hits;
        S.FinalCells=Cells;
        S.LOD=P->ChooseLOD();
        S.LastMode=EMPGlassEffect::Disabled;
        Job.Serial=P->LocalSerial;
        for (auto* Part:{P->RenderSurface.Get(),P->FlightMesh.Get(),P->Ground.Get()})
            if (IsValid(Part))
            {
                Part->ClearSections();
                Part->Commit(FBox(ForceInit),false);
            }

        if (!Replay && P->bNetReady && P->GetIsReplicated() && P->HasAuthority())
        {
            P->FlushNetDormancy();
            auto& Hit=P->NetHit;
            Hit.Phase=EMPGlassPhase::Shattered;
            Hit.Count=Hits;
            Hit.BlastBurst=uint8(Count+1);
            Hit.Energy=uint8(FMath::RoundToInt(Strength*85.f));
            const FRotator Rotation=Job.Direction.Rotation();
            Hit.X=FRotator::CompressAxisToShort(Rotation.Yaw);
            Hit.Z=FRotator::CompressAxisToShort(Rotation.Pitch);
            P->ForceNetUpdate();
        }

        if (!Count || !FX || !FX->Ready(*P)) continue;
        S.LastMode=EMPGlassEffect::Niagara;
        FRandomStream Random(HashCombine(GetTypeHash(P->Seed),GetTypeHash(T.GetLocation())));
        const double Width=FMath::Clamp(FMath::Sqrt(Job.Area/Count)*.55,3.,26.);
        Job.Particles.Reserve(Count);
        for (int32 J=0;J<Count;++J)
        {
            const FVector X=T.TransformPosition({H.X*Random.FRandRange(-1,1),0,H.Y*Random.FRandRange(-1,1)});
            const FVector V=(Job.Direction*Random.FRandRange(280,650)+Random.VRand()*250.+
                FVector(0,0,105))*Strength;
            const double Height=FMath::Max(0.,X.Z-P->FloorWorldZ-.25);
            const double Time=(V.Z+FMath::Sqrt(V.Z*V.Z+1960.*Height))/980.;
            const double W=Width*Random.FRandRange(.45,1.35);
            Job.Particles.Add({X,V,Random.VRand()*Random.FRandRange(8,28),
                FVector4(W,W*Random.FRandRange(.35,.94),Height,0),
                FLinearColor(.62f,.85f,.97f,Random.FRandRange(.29,.57)),Random.RandRange(0,2)});
            Job.LandingSum+=X+V*Time-FVector(0,0,490.*Time*Time);
            Job.FallTime+=Time;
        }
        S.PieceCount=S.NiagaraCount=Job.Launched=Count;
        P->bUsedNiagara=true;
        Batches.Add({P,Job.Particles});
    }
    if (Batches.Num()) FX->PublishBatch(Batches);
    for (int32 I=0;I<Panes.Num();++I)
        if (IsValid(Panes[I]) && Panes[I]->LocalSerial==Jobs[I].Serial) Panes[I]->DispatchHit(Jobs[I]);
}

void FMPGlassWork::PrepareGeometry()
{
    const FVector Local=T.InverseTransformPosition(Hit);
    const FVector2D Point(Local.X,Local.Z);
    auto& Sheet=State->Sheet;
    if (Sheet.Cells.IsEmpty())
    {
        Sheet.Generate(Point,Seed);
        State->InitialScale=T.GetScale3D();
    }
    TArray<int32> Detached;
    Sheet.bPreservePane=bReplica && !bFinish;
    const auto Before=Sheet.Impacts.Num();
    Sheet.Impact(Point,Energy,Detached);
    bCracked=Sheet.Impacts.Num()>Before;
    if (bFinish && Sheet.AttachedCount)
    {
        // Even a last hit over an earlier local hole must open the entire pane.
        for (auto& Edge:Sheet.Bonds) if (Edge.bFrame) Edge.Strength=0;
        Sheet.ReleaseUnsupported(Detached);
    }
    for (int32 Id:Detached) Area+=Sheet.Cells[Id].Area;
    if (bSilent || Mode==EMPGlassEffect::Disabled)
    {
        if (!Sheet.AttachedCount)
        {
            State->FinalCells=Sheet.Cells.Num();
            Sheet.Cells.Empty();
            Sheet.Bonds.Empty();
        }
        return;
    }
    State->ShardForCell.Init(INDEX_NONE,Sheet.Cells.Num());
    auto& Rand=State->Random;
    for (auto& Group:Sheet.GroupDebris(Detached,Settings))
    {
        const int32 ShardId=State->Shards.AddDefaulted();
        FShard& S=State->Shards[ShardId];
        S.Cells=MoveTemp(Group);
        double Mass=0;
        for (int32 Id:S.Cells)
        {
            State->ShardForCell[Id]=ShardId;
            const auto& Cell=Sheet.Cells[Id];
            const double Weight=FMath::Max(Cell.Area,.001);
            S.Pivot+=Cell.Center*Weight;
            Mass+=Weight;
        }
        S.Area=Mass;
        S.Pivot/=Mass;
        S.Center=T.TransformPosition(Plane(S.Pivot));
        const FVector Delta=S.Center-Hit;
        const double Distance=Delta.Size();
        const double Kick=FMath::Clamp(1.-Distance/75.,.09,1.)*FMath::Min(3.f,Energy);
        // A brief wave of separation travels out from the hit. TraceGlass already
        // sees the opening during this purely visual delay.
        S.Delay=FMath::Min(.135,Distance*.00085)*Settings.DelayScale*Rand.FRandRange(.7f,1.3f);
        S.Velocity=Kick*(Direction*Rand.FRandRange(60,260)
            +Delta.GetSafeNormal()*Rand.FRandRange(40,190))+Rand.VRand()*Rand.FRandRange(36,90)*Settings.ScatterScale;
        S.Velocity*=Settings.SpeedScale;
    }
}

void FMPGlassWork::PrepareSheet()
{
    const auto& Sheet=State->Sheet;
    const auto H=Sheet.HalfSize;
    const int32 LOD=State->LOD;
    if (bLODChange) for (auto& Zone:State->Cached) Zone={};
    // Reuse immutable region streams. The proxy consumes these in material order.
    FRegion Next[RegionCount];
    auto RegionOf=[H](FVector2D P)
    {
        const int X=FMath::Clamp(int((P.X/H.X+1.)*.5*Columns),0,Columns-1);
        const int Z=FMath::Clamp(int((P.Y/H.Y+1.)*.5*Rows),0,Rows-1);
        return X+Columns*Z;
    };
    for (int Id=0;Id<Sheet.Cells.Num();++Id)
    {
        const auto& Cell=Sheet.Cells[Id];
        if (Cell.bAttached) Next[RegionOf(Cell.Center)].Faces.Emplace(Id,Cell.Revision);
    }
    for (int Id=0;LOD<3 && Id<Sheet.Bonds.Num();++Id)
    {
        const auto& E=Sheet.Bonds[Id];
        if (E.bFrame) continue;
        const int Attached=int(Sheet.Cells[E.First].bAttached)
            +int(E.Second!=INDEX_NONE && Sheet.Cells[E.Second].bAttached);
        if (!Attached || (Attached==2 && E.Visibility<=0)) continue;
        Next[RegionOf((E.A+E.B)*.5)].Lines.Emplace(Id,Attached==1?-1-E.Revision:E.Revision);
    }
    for (int i=0;i<RegionCount;++i)
    {
        auto& Old=State->Cached[i];
        auto& Zone=Next[i];
        const bool bFaces=Old.Faces!=Zone.Faces;
        const bool bLines=Old.Lines!=Zone.Lines;
        if (!bFaces && !bLines) continue;
        ++Updated;
        if (bFaces)
        {
            Old.Faces=MoveTemp(Zone.Faces);
            FGlassMeshBatch Face,Fine;
            Face.Reserve(4*Old.Faces.Num());
            for (const FIntPoint& Key:Old.Faces)
            {
                const auto& Cell=Sheet.Cells[Key.X];
                const int Start=Face.V.Num();
                float Stress=0;
                for (int32 Id:Cell.Edges) Stress=FMath::Max(Stress,Sheet.Bonds[Id].Visibility);
                const double Tilt=.036*Stress*Stress;
                const FVector Normal=FVector(Tilt*FMath::Sin(Cell.Center.Y*1.7),1.,
                    Tilt*FMath::Cos(Cell.Center.X*2.9)).GetSafeNormal();
                FColor Mask=Color;
                if (LOD==3)
                {
                    Mask.A=uint8(FMath::Lerp(float(Color.A),255.f,FMath::Clamp(Stress,0.f,1.f)));
                    Mask.R=uint8(FMath::Lerp(float(Color.R),192.f,FMath::Clamp(Stress,0.f,1.f)));
                }
                for (auto P:Cell.Polygon)
                {
                    Face.Vertex(Plane(P),Mask,Normal);
                }
                Face.Fan(Start);
                if (LOD<2) DrawFineWeb(Fine,Sheet,Cell);
            }
            Old.FaceData=MakeShared<FGlassStreams>(MoveTemp(Face));
            Old.FineData=MakeShared<FGlassStreams>(MoveTemp(Fine));
        }
        if (bLines)
        {
            Old.Lines=MoveTemp(Zone.Lines);
            FGlassMeshBatch Lines;
            Lines.Reserve((LOD==2?4:20)*Old.Lines.Num());
            for (const FIntPoint& Key:Old.Lines) DrawFracture(Lines,Sheet.Bonds[Key.X],Key.Y<0,LOD);
            Old.LineData=MakeShared<FGlassStreams>(MoveTemp(Lines));
        }
    }
    if (!Updated) return;
    Surface.Parts.Reserve(RegionCount);
    Cracks.Parts.Reserve(RegionCount*2);
    for (const auto& Zone:State->Cached)
    {
        Surface.AddRegion(Zone.FaceData);
        Cracks.AddRegion(Zone.LineData);
        Cracks.AddRegion(Zone.FineData);
    }
}

void FMPGlassWork::PrepareFlight()
{
    const auto& Sheet=State->Sheet;
    // Keep one deterministic representative per configurable group.
    // Prefer larger silhouettes, without disturbing the fracture RNG.
    const int32 Count=State->Shards.Num();
    if (!Count) return;
    const int32 LOD=State->LOD;
    TBitArray<> Keep(false,Count);
    TArray<int32,TInlineAllocator<64>> Candidates;
    for (int32 Start=0;Start<Count;Start+=Settings.KeepOneIn)
    {
        int32 Winner=Start;
        double Best=-1.;
        for (int32 i=Start;i<FMath::Min(Start+Settings.KeepOneIn,Count);++i)
        {
            const double Score=State->Shards[i].Area*(.6+.4*Sheet.Bonds[Sheet.Cells[State->Shards[i].Cells[0]].Edges[0]].Variation);
            if (Score>Best) { Best=Score; Winner=i; }
        }
        // Carry the fractional budget between volleys instead of rounding
        // down on each shot. A single small chip still gets a visible piece.
        State->CullRemainder+=ExtraCullPercent;
        if (State->CullRemainder>=100 && Start>0)
        {
            State->CullRemainder-=100;
            continue;
        }
        State->CullRemainder=FMath::Min(199,State->CullRemainder);
        Candidates.Add(Winner);
    }
    // Twenty units per retained shard, including fractional credit across hits.
    // Guarantee one chip on small impacts, then repay its cost on larger ones.
    constexpr int32 Rate[]={20,10,4,1};
    State->LODCredit+=Candidates.Num()*Rate[LOD];
    const int32 Selected=FMath::Clamp(State->LODCredit/20,1,Candidates.Num());
    State->LODCredit=FMath::Max(-100,State->LODCredit-20*Selected);
    for (int32 i=0;i<Selected;++i)
        Keep[Candidates[int32((2LL*i+1)*Candidates.Num()/(2LL*Selected))]]=true;
    // Split only particles that survived the same sparse and visual LOD selection.
    TBitArray<> GPU(false,Count);
    if (Mode==EMPGlassEffect::Hybrid || Mode==EMPGlassEffect::Niagara)
    {
        TArray<int32,TInlineAllocator<64>> Visible;
        for(int32 I=0;I<Count;++I) if (!bSparse || Keep[I]) Visible.Add(I);
        int32 Native=0;
        if (Mode==EMPGlassEffect::Hybrid)
        {
            Visible.Sort([this](int32 A,int32 B){return State->Shards[A].Area>State->Shards[B].Area;});
            Native=FMath::Clamp(FMath::RoundToInt(Visible.Num()*NativeFraction),0,Visible.Num());
        }
        Particles.Reserve(Visible.Num()-Native);
        for (int32 I=Native;I<Visible.Num();++I) GPU[Visible[I]]=true;
    }
    // Unsealed streams share a time origin. Only the immutable render snapshot
    // receives the optional back-face index suffix and 16-bit compression.
    Faces=MoveTemp(State->FlightFaces);
    Rims=MoveTemp(State->FlightRims);
    auto& BackBevels=State->BackBevels;
    int32 Points=0,Edges=0;
    for (int32 i=0;i<Count;++i)
    {
        if (GPU[i] || (bSparse && !Keep[i])) continue;
        for (const int32 Id:State->Shards[i].Cells)
        {
            const auto& Cell=Sheet.Cells[Id];
            Points+=Cell.Polygon.Num();
            if (LOD<2) Edges+=Cell.Polygon.Num()*((LOD==0 && Cell.Area>6.)?4:2);
        }
    }
    const FVector FragmentScale=State->InitialScale*ShardScale;
    Points+=Faces.V.Num();
    Edges+=Rims.V.Num();
    Faces.Reserve(Points);
    Faces.UV.Reserve(4*Points);
    Rims.Reserve(Edges);
    Rims.UV.Reserve(4*Edges);
    Rims.I.Reserve(Edges*4);
    if (LOD==0) BackBevels.Reserve(Edges);
    for (int32 ShardId=0;ShardId<State->Shards.Num();++ShardId)
    {
        if (bSparse && !Keep[ShardId]) continue;
        ++State->PieceCount;
        auto& S=State->Shards[ShardId];
        ++Launched;
        const double Floor=FloorWorldZ+.22+.022*(S.Cells[0]%23);
        const double Height=FMath::Max(0.,S.Center.Z-Floor);
        const double Vz=S.Velocity.Z;
        const double Duration=(Vz+FMath::Sqrt(Vz*Vz+1960.*Height))/980.;
        FVector Landing=S.Center+S.Velocity*Duration;
        Landing.Z=Floor;
        LastLanding=FMath::Max(LastLanding,Duration+S.Delay);
        FallTime+=Duration+S.Delay;
        LandingSum+=Landing;
        if (GPU[ShardId])
        {
            ++State->NiagaraCount;
            const double Width=FMath::Sqrt(S.Area*FMath::Abs(FragmentScale.X*FragmentScale.Z));
            const int32 Key=S.Cells[0];
            const auto Shade=FLinearColor::FromSRGBColor(Color);
            const double Aspect=1.+(Key%7)*.105;
            Particles.Add({S.Center,S.Velocity,FVector(4.+Key%17,-5.-Key%9,8.+Key%11),
                FVector4(Width*Aspect,Width/Aspect,Height,S.Delay),
                FLinearColor(.35f+.5f*Shade.R,.54f+.44f*Shade.G,.67f+.31f*Shade.B,.29f+.07f*(Key%5)),Key%3});
            continue;
        }
        const int32 FaceStart=Faces.V.Num();
        const int32 RimStart=Rims.V.Num();
        for (int32 Id:S.Cells)
        {
            const auto& C=Sheet.Cells[Id];
            const int Start=Faces.V.Num();
            for (auto P:C.Polygon)
                Faces.Vertex(Plane(P-S.Pivot)*FragmentScale,LOD>=2?FColor(146,215,223,174):FColor(76,132,147,35));
            Faces.Fan(Start);
            if (LOD>=2) continue;

            // Share the two sides of the lip between adjacent edges. The
            // smallest splinters use one sloping strip instead of two bevels.
            const int32 Base=Rims.V.Num();
            const bool bBevel=LOD==0 && C.Area>6.;
            const int32 Stride=bBevel?4:2;
            const FVector Pivot=Plane(C.Center-S.Pivot)*FragmentScale;
            const FVector Depth(0,.21,0);
            for (int k=0;k<C.Polygon.Num();++k)
            {
                const auto& E=Sheet.Bonds[C.Edges[k]];
                const FVector A(Faces.V[Start+k]);
                const FVector Inner=FMath::Lerp(A,Pivot,FMath::Min(.32,.17/FMath::Max(.001,(A-Pivot).Size())));
                const float Shine=.50f+.36f*E.Variation;
                Rims.Vertex(A-Depth,FLinearColor(.61f*Shine,Shine,.92f*Shine).ToFColor(false));
                Rims.Vertex((bBevel?A:Inner)+Depth,FColor(121,186,184));
                if (bBevel)
                {
                    Rims.Vertex(Inner-Depth,FColor(183,235,227));
                    Rims.Vertex(Inner+Depth,FColor(166,221,215));
                }
            }
            for (int k=0;k<C.Polygon.Num();++k)
            {
                const auto& E=Sheet.Bonds[C.Edges[k]];
                const int32 Other=E.First==Id?E.Second:E.First;
                const bool bInterior=Other!=INDEX_NONE && State->ShardForCell[Other]==ShardId;
                const int32 A=Base+Stride*k, B=Base+Stride*((k+1)%C.Polygon.Num());
                if (bInterior && (Other<Id || E.Visibility<=0)) continue;
                if (!bInterior) Rims.Bridge(A,B,B+1,A+1);
                if (bBevel)
                {
                    Rims.Bridge(A,B,B+2,A+2);
                    BackBevels.Append({A+1,B+1,B+3,A+1,B+3,A+3});
                }
            }
        }
        double RadiusSq=0;
        for (int32 i=FaceStart;i<Faces.V.Num();++i)
            RadiusSq=FMath::Max(RadiusSq,double(Faces.V[i].SizeSquared()));
        FBox Path(ForceInit);
        Path+=S.Center;
        Path+=Landing;
        if (Vz>0) Path.Max.Z+=Vz*Vz/1960.;
        const double Radius=FMath::Sqrt(RadiusSq)+1.;
        Travel+=Path.ExpandBy(Radius);
        Rest+=FBox(Landing,Landing).ExpandBy(FVector(Radius,Radius,1.));
        S.Delay+=LaunchOffset;
        Faces.Bake(FaceStart,S,Duration,Landing);
        Rims.Bake(RimStart,S,Duration,Landing);
        if (!Keep[ShardId]) continue;
        ++State->Retained;

        int32 Cursor=FaceStart;
        for (int32 Id:S.Cells)
        {
            const int32 N=Sheet.Cells[Id].Polygon.Num();
            State->FloorPoints.Append(Faces.V.GetData()+Cursor,N);
            State->FloorEnds.Add(State->FloorPoints.Num());
            Cursor+=N;
        }
    }
    State->GroundBounds+=Rest;
    State->FlightBounds+=Travel;
    if (Sheet.AttachedCount)
    {
        State->FlightFaces=Faces;
        State->FlightRims=Rims;
    }
    Rims.DistantIndices=Rims.I.Num();
    Rims.I.Append(BackBevels);
    Faces.FlightId=Rims.FlightId=State->FlightId;
    Faces.bLastFlightUpdate=Rims.bLastFlightUpdate=Sheet.AttachedCount==0;
    Faces.Seal();
    Rims.Seal();
    State->Shards.Reset();
    if (State->Sheet.AttachedCount==0)
    {
        // With the final hole open only the counters and render snapshots
        // remain useful. Release the cut graph on this pane's worker.
        State->BackBevels.Empty();
        State->FinalCells=State->Sheet.Cells.Num();
        State->Sheet.Cells.Empty();
        State->Sheet.Bonds.Empty();
        State->ShardForCell.Empty();
        State->Shards.Empty();
        for (auto& Zone:State->Cached) Zone={};
    }
}

bool AMPGlassPane::ShootGlass(FVector Start,FVector End,float Energy)
{
    const FMPGlassShot Shot{this,Start,End,Energy};
    return ShootBatch(MakeArrayView(&Shot,1))==1;
}

int32 AMPGlassPane::ShootBatch(TConstArrayView<FMPGlassShot> Shots)
{
    return ShootInternal(Shots,nullptr,false);
}

int32 AMPGlassPane::ShootInternal(TConstArrayView<FMPGlassShot> Shots,const FMPGlassNetHit* Replay,bool bSilent)
{
    check(IsInGameThread());
    const bool bProfile=IsBenchmark() && Shots.Num()==1;
    const double Begin=bProfile?FPlatformTime::Seconds():0.;
    if (Shots.Num()>1)
    {
        TSet<AMPGlassPane*> Seen;
        for (const auto& Shot:Shots)
        {
            if (Seen.Contains(Shot.Pane))
            {
                // A second bullet must trace against the first bullet's opening.
                int32 Count=0;
                for (const auto& S:Shots)
                    if (IsValid(S.Pane)) Count+=S.Pane->ShootGlass(S.Start,S.End,S.Energy);
                return Count;
            }
            Seen.Add(Shot.Pane);
        }
    }
    TArray<FMPGlassWork,TInlineAllocator<1>> Jobs;
    TArray<AMPGlassPane*,TInlineAllocator<1>> Targets;
    Jobs.Reserve(Shots.Num());
    for (const auto& Shot:Shots)
    {
        AMPGlassPane* Pane=Shot.Pane;
        FVector Hit;
        if (!IsValid(Pane) || !Pane->State || !FMath::IsFinite(Shot.Energy) || Shot.Energy<=0 ||
            Shot.Start.ContainsNaN() || Shot.End.ContainsNaN() || (!Replay && Pane->IsGlassReplica())) continue;
        if (Replay) Hit=(Shot.Start+Shot.End)*.5;
        else if (!Pane->TraceGlass(Shot.Start,Shot.End,Hit)) continue;
        auto& Job=Jobs.AddDefaulted_GetRef();
        Job.State=Pane->State.Get();
        Job.bReplica=Replay!=nullptr;
        Job.bSilent=bSilent;
        Job.bFinish=Replay && Replay->Phase==EMPGlassPhase::Shattered;
        Job.Settings=Pane->GetShardSettings();
        auto& Data=*Job.State;
        // A prior worker only reads the sheet and owns its render caches.
        // Never mutate that graph until the reader has finished. The callback
        // does not need to run first and cannot commit the superseded revision.
        const bool Superseded=Data.SurfaceTask.IsValid();
        ++Data.SurfaceRevision;
        if (Superseded)
        {
            Data.SurfaceTask.Wait();
            Data.SurfaceTask={};
        }
        const int32 LOD=Pane->ChooseLOD();
        Job.bLODChange=Superseded || Data.LOD!=LOD;
        Data.LOD=LOD;
        Job.Serial=Pane->LocalSerial;
        Job.Mode=Pane->FragmentMode;
        Job.NativeFraction=FMath::Clamp(Pane->HybridNativeFraction,0.f,1.f);
        if (Pane->bUseEffectLOD && Job.Mode==EMPGlassEffect::Hybrid)
        {
            if (LOD==1) Job.NativeFraction*=.5f;
            if (LOD==2) Job.Mode=EMPGlassEffect::Niagara;
            if (LOD==3) Job.Mode=EMPGlassEffect::Disabled;
        }
        if ((Job.Mode==EMPGlassEffect::Niagara || Job.Mode==EMPGlassEffect::Hybrid) &&
            FApp::CanEverRender() && !Pane->PreloadGlassEffects()) Job.Mode=EMPGlassEffect::Native;
        Data.LastMode=Job.Mode;
        const double Now=Pane->GetWorld()->GetTimeSeconds();
        if (Data.LandTimes.IsEmpty())
        {
            // Game thread only. Reset and re-fire can coalesce into one render update.
            static uint64 NextFlightId=0;
            Data.FlightId=++NextFlightId;
            Data.Launch=Now;
        }
        Job.LaunchOffset=Now-Data.Launch;
        Job.Hit=Hit;
        Job.Direction=(Shot.End-Shot.Start).GetSafeNormal();
        Job.T=Pane->GetActorTransform();
        Job.ShardScale=FMath::Clamp(Pane->ShardScale,.1f,4.f);
        Job.ExtraCullPercent=FMath::Clamp(Pane->ExtraCullPercent,0,99);
        Job.bSparse=Pane->DebrisMode==EMPGlassDebris::SparseFlight;
        if (Pane->DebrisMode==EMPGlassDebris::Adaptive)
        {
            // Use the nearest local viewer. Headless callers retain full detail.
            for (auto It=Pane->GetWorld()->GetPlayerControllerIterator();It;++It)
            {
                auto* Player=It->Get();
                if (!Player || !Player->IsLocalController()) continue;
                FVector Eye;
                FRotator Rotation;
                Player->GetPlayerViewPoint(Eye,Rotation);
                Job.bSparse=FVector::DistSquared(Eye,Job.T.GetLocation())>FMath::Square(Pane->SparseDistance);
                if (!Job.bSparse) break;
            }
        }
        Job.Seed=Pane->GetIsReplicated() && Pane->bNetReady?Pane->NetSetup.Seed:Pane->Seed;
        Job.Energy=Shot.Energy;
        Job.FloorWorldZ=Pane->FloorWorldZ;
        Job.Color=Pane->Tint.ToFColor(false);
        Targets.Add(Pane);
    }
    if (!Jobs.Num()) return 0;
    static const bool ForceAsync=FParse::Param(FCommandLine::Get(),TEXT("GlassAsync"));
    const bool Defer=Jobs.Num()==1 && !bSilent && (ForceAsync || Targets[0]->bAsyncSurface);
    auto Prepare=[&](int32 Id)
    {
        auto& Work=Jobs[Id];
        Work.PrepareGeometry();
        const double Time=bProfile?FPlatformTime::Seconds():0.;
        Work.bDeferred=Defer && Work.State->Sheet.AttachedCount>0;
        if (!Work.bDeferred) Work.PrepareSheet();
        if (!Work.State->Sheet.AttachedCount && !Work.Updated) Work.Updated=1;
        if (bProfile)
        {
            Work.GeometryMs=1000*(Time-Begin);
            Work.SurfaceMs=1000*(FPlatformTime::Seconds()-Time);
        }
        Work.PrepareFlight();
    };
    if (Jobs.Num()==1) Prepare(0);
    else ParallelFor(Jobs.Num(),Prepare,EParallelForFlags::Unbalanced);
    for (int32 i=0;i<Jobs.Num();++i)
    {
        auto& Job=Jobs[i];
        Targets[i]->ApplyHit(Job);
        if (!Replay) Targets[i]->NotifyNetHit(Job.Hit,Job.Direction,Job.Energy);
    }
    if (FApp::CanEverRender())
    {
        TArray<FMPGlassFragmentBatch,TInlineAllocator<16>> Batches;
        IMPGlassFragmentRenderer* Backend=nullptr;
        for (int32 I=0;I<Jobs.Num();++I)
        {
            if (Jobs[I].Particles.IsEmpty()) continue;
            if (!Backend && !(Backend=IMPGlassFragmentRenderer::Find())) break;
            auto* Pane=Targets[I];
            if (Batches.Num() && Batches[0].Pane->GetWorld()!=Pane->GetWorld())
            {
                Backend->PublishBatch(Batches);
                Batches.Reset();
            }
            Batches.Add({Pane,Jobs[I].Particles});
            Pane->bUsedNiagara=true;
        }
        if (Batches.Num()) Backend->PublishBatch(Batches);
    }
    // Listeners may destroy or reset a neighbour. Complete all commits before callbacks.
    for (int32 I=0;I<Jobs.Num();++I)
        if (IsValid(Targets[I]) && Targets[I]->LocalSerial==Jobs[I].Serial) Targets[I]->DispatchHit(Jobs[I]);
    if (bProfile)
    {
        const double Total=1000*(FPlatformTime::Seconds()-Begin);
        UE_LOG(LogTemp,Display,TEXT("MPBench hit %.5f %.5f %.5f %.5f %d %d"),
            Total,Jobs[0].GeometryMs,Jobs[0].SurfaceMs,Total-Jobs[0].GeometryMs-Jobs[0].SurfaceMs,
            Targets[0]->GetImpactCount(),Targets[0]->GetDetachedCount());
        UE_LOG(LogTemp,Display,TEXT("MPGlass regions updated %d/%d"),Jobs[0].Updated,RegionCount);
    }
    return Jobs.Num();
}

void AMPGlassPane::DispatchHit(const FMPGlassWork& Work)
{
    if (Work.bSilent) return;
    FMPGlassEventData Data;
    Data.Pane=this;
    Data.bRemote=Work.bReplica;
    Data.HitLocation=Work.Hit;
    Data.ShotDirection=Work.Direction;
    Data.HitNormal=GetActorRightVector();
    if ((Data.HitNormal|Data.ShotDirection)>0) Data.HitNormal*=-1.;
    Data.HitCount=GetImpactCount();
    Data.Energy=Work.Energy;
    Data.DetachedArea=Work.Area;
    Data.ShardCount=Work.Launched;
    Data.RemainingGlassFraction=GetRemainingGlassFraction();
    Data.bFullyShattered=IsFullyShattered();
    if (AudioProfile)
    {
        const float Intensity=FMath::Clamp(.2f+.45f*Data.Energy,.15f,1.f);
        const float Weight=FMath::Clamp(.24f+FMath::Sqrt(Work.Area/6000.f),.24f,1.f);
        PlayGlassSound(AudioProfile->ImpactSound,Work.Hit,Intensity);
        if (Data.bFullyShattered) PlayGlassSound(AudioProfile->CollapseSound,GetActorLocation(),Weight);
        else
        {
            if (Work.bCracked) PlayGlassSound(AudioProfile->CrackSound,Work.Hit,Intensity);
            if (Work.Area>0) PlayGlassSound(AudioProfile->ChipSound,Work.Hit,Weight);
        }
    }
    if (Work.Launched>0 && (OnGlassDebrisLanded.IsBound() || (AudioProfile && AudioProfile->LandingSound)))
    {
        const double Now=GetWorld()->GetTimeSeconds();
        const double Time=FMath::Max(NextLandingSound,Now+Work.FallTime/Work.Launched);
        Data.LandingLocation=Work.LandingSum/Work.Launched;
        const double Window=AudioProfile?FMath::Clamp(AudioProfile->LandingInterval,0.f,.5f):.09;
        auto* Existing=Landings.FindByPredicate([&](auto& L){return FMath::Abs(L.Key-Time)<=Window;});
        if (Existing)
        {
            auto& Other=Existing->Value;
            const int32 Total=Other.ShardCount+Data.ShardCount;
            Other.LandingLocation=(Other.LandingLocation*Other.ShardCount+Data.LandingLocation*Data.ShardCount)/Total;
            Other.ShardCount=Total;
            Other.DetachedArea+=Data.DetachedArea;
        }
        else Landings.Emplace(Time,Data);
        Landings.Sort([](const auto& A,const auto& B){return A.Key<B.Key;});
        GetWorldTimerManager().SetTimer(DebrisSoundTimer,this,&AMPGlassPane::FinishDebrisSound,
            float(FMath::Max(.001,Landings[0].Key-Now)),false);
    }
    const auto Serial=LocalSerial;
    OnGlassHit.Broadcast(Data);
    if (Work.bCracked && Serial==LocalSerial) OnGlassCracked.Broadcast(Data);
    if (Work.Area>0 && Serial==LocalSerial) OnGlassChipped.Broadcast(Data);
    if (Data.bFullyShattered && Serial==LocalSerial) OnGlassShattered.Broadcast(Data);
}

void AMPGlassPane::QueueSurface(const FMPGlassWork& Work)
{
    const TWeakObjectPtr<AMPGlassPane> Weak(this);
    auto Snapshot=State;
    const auto Revision=State->SurfaceRevision;
    const auto Serial=LocalSerial;
    const auto Frame=GFrameCounter;
    const double Time=IsBenchmark()?FPlatformTime::Seconds():0.;
    auto Mesh=MakeShared<FMPGlassWork>();
    Mesh->State=Snapshot.Get();
    Mesh->Color=Work.Color;
    Mesh->bLODChange=Work.bLODChange;
    State->SurfaceTask=UE::Tasks::Launch(UE_SOURCE_LOCATION,[Snapshot,Mesh,Weak,Revision,Serial,Frame,Time]()
    {
        Mesh->PrepareSheet();
        AsyncTask(ENamedThreads::GameThread,[Snapshot,Mesh,Weak,Revision,Serial,Frame,Time]()
        {
            auto* Pane=Weak.Get();
            if (!Pane || Pane->LocalSerial!=Serial || Pane->State!=Snapshot || Snapshot->SurfaceRevision!=Revision) return;
            Snapshot->SurfaceTask={};
            Pane->PublishSurface(*Mesh);
            if (Time>0) UE_LOG(LogTemp,Display,TEXT("MPVisual %llu %.6f"),uint64(GFrameCounter-Frame),1000*(FPlatformTime::Seconds()-Time));
        });
    });
}

void AMPGlassPane::PublishSurface(FMPGlassWork& Work)
{
    State->UpdatedRegions=Work.Updated;
    if (Work.Updated)
    {
        RenderSurface->SetSection(0,MoveTemp(Work.Surface));
        RenderSurface->SetSection(1,MoveTemp(Work.Cracks));
        RenderSurface->Commit(State->SurfaceBounds,false);
    }
}

void AMPGlassPane::ApplyHit(FMPGlassWork& Work)
{
    const double Start=IsBenchmark()?FPlatformTime::Seconds():0.;
    if (Work.bDeferred) QueueSurface(Work);
    else PublishSurface(Work);
    if (IsBenchmark()) Work.SurfaceMs+=1000*(FPlatformTime::Seconds()-Start);
    ScheduleView();
    if (Work.bLODChange) RefreshOptics(State->LOD);
    if (Work.bLODChange && (State->LOD==3 || (Work.Faces.V.IsEmpty() && State->LandTimes.IsEmpty())))
        UpdateGround();
    ApplyFragments(Work);
}

void AMPGlassPane::ScheduleView()
{
    if (!ViewTimer.IsValid())
    {
        // Phase the first poll across a period. Subsequent camera checks keep
        // their original cadence. Shot LOD is always evaluated immediately.
        static uint32 Phase=0;
        static const bool Immediate=FParse::Param(FCommandLine::Get(),TEXT("GlassImmediate"));
        const int32 Slot=GroupPhase>=0?GroupPhase:int32(Phase++%8);
        const float Delay=Immediate?.125f:float(1+Slot)*(.125f/8);
        GetWorldTimerManager().SetTimer(ViewTimer,this,&AMPGlassPane::RefreshLOD,.125f,true,Delay);
    }
}

void AMPGlassPane::SetOpticalPair(UGlassRenderComponent* Mesh,bool Far,bool Cluster)
{
    UMaterialInterface* Surface=GlassMaterial;
    if (Far)
    {
        auto* Base=UMaterialInstanceDynamic::Create(OpticsMaterials[6],Mesh);
        Base->CopyMaterialUniformParameters(GlassMaterial);
        Surface=Base;
    }
    Mesh->SetMaterial(0,Surface);
    auto* Flight=UMaterialInstanceDynamic::Create(Far?OpticsMaterials[7].Get():FlightGlass.Get(),Mesh);
    Flight->CopyMaterialUniformParameters(GlassMaterial);
    if (Cluster) Mesh->SetMaterial(2,Flight);
    else
    {
        FlightInstance=Flight;
        if (IsValid(Ground)) Ground->SetMaterial(0,Surface);
        if (IsValid(FlightMesh)) FlightMesh->SetMaterial(2,Flight);
    }
}

void AMPGlassPane::RefreshOptics(int32 LOD)
{
    const bool Far=bFarOptics && LOD>=2 && GlassMaterial && OpticsMaterials.Num()==8 &&
        FlightGlass==OpticsMaterials[5] && OpticsMaterials[6] && OpticsMaterials[7];
    if (bUsingFar==Far) return;
    bUsingFar=Far;
    SetOpticalPair(RenderSurface,Far,false);
}

void AMPGlassPane::ApplyFragments(FMPGlassWork& Work)
{
    if (Work.Faces.V.IsEmpty())
    {
        if (Work.Launched)
        {
            ScheduleLanding(GetWorld()->GetTimeSeconds()+Work.LastLanding);
        }
        return;
    }
    if (!FlightInstance)
    {
        auto* Instance=UMaterialInstanceDynamic::Create(FlightGlass,this);
        if (GlassMaterial) Instance->CopyMaterialUniformParameters(GlassMaterial);
        FlightInstance=Instance;
    }
    const double Now=GetWorld()->GetTimeSeconds();
    auto& Part=FlightMesh;
    if (!IsValid(Part))
    {
        Part=NewObject<UGlassRenderComponent>(this,NAME_None,RF_Transient);
        Part->SetupAttachment(RenderSurface);
        Part->SetAbsolute(true,true,true);
        Part->SetDebris();
        Part->SetSourceOnly(RenderSurface->IsSourceOnly());
    }
    Part->SetMaterial(0,GlassMaterial);
    Part->SetMaterial(1,EdgeMaterial);
    Part->SetMaterial(2,FlightInstance);
    Part->SetMaterial(3,FlightRim);
    const auto Q=GetActorQuat();
    Part->SetCustomPrimitiveDataFloat(0,float(State->Launch));
    Part->SetCustomPrimitiveDataVector4(1,FVector4(Q.X,Q.Y,Q.Z,Q.W));
    Part->SetCustomPrimitiveDataFloat(5,float(Q.W));
    Part->SetSection(0,MoveTemp(Work.Faces));
    Part->SetSection(1,MoveTemp(Work.Rims));
    Part->Commit(State->FlightBounds,true);
    if (!Part->IsRegistered()) Part->RegisterComponent();
    ScheduleLanding(Now+Work.LastLanding);
}

void AMPGlassPane::ScheduleLanding(double Deadline)
{
    State->NextLanding=FMath::Min(State->NextLanding,Deadline);
    State->LandTimes.Add(Deadline);
    // Grouped native panes share the world's post-actor update. Derived classes
    // retain normal actor ticks (including Blueprint Event Tick).
    if (!RenderGroupSize || GetClass()!=StaticClass()) SetActorTickEnabled(true);
}

void AMPGlassPane::Tick(float Dt)
{
    const double Begin=IsBenchmark()?FPlatformTime::Seconds():0.;
    Super::Tick(Dt);
    if (!State) return;
    AdvanceLandings(GetWorld()->GetTimeSeconds());
    if (IsBenchmark())
    {
        UE_LOG(LogTemp,Display,TEXT("MPBench tick %.5f %d"),1000*(FPlatformTime::Seconds()-Begin),GetDetachedCount());
    }
}

void AMPGlassPane::AdvanceLandings(double Now)
{
    if (!State || Now<State->NextLanding) return;
    State->NextLanding=DBL_MAX;
    for (int i=State->LandTimes.Num()-1;i>=0;--i)
    {
        if (Now<State->LandTimes[i])
        {
            State->NextLanding=FMath::Min(State->NextLanding,State->LandTimes[i]);
            continue;
        }
        ++State->Settled;
        State->LandTimes.RemoveAtSwap(i);
    }
    if (State->LandTimes.IsEmpty())
    {
        SetActorTickEnabled(false);
        if (IsValid(FlightMesh))
        {
            FlightMesh->ClearSections();
            FlightMesh->Commit(FBox(ForceInit),false);
        }
        State->FlightBounds.Init();
        State->FlightFaces={};
        State->FlightRims={};
        State->BackBevels.Empty();
        UpdateGround();
    }
}

void AMPGlassPane::RefreshLOD()
{
    if (!State || State->SurfaceTask.IsValid()) return;
    const int32 LOD=ChooseLOD();
    if (LOD==State->LOD) return;
    State->LOD=LOD;
    RefreshOptics(LOD);
    if (!GetImpactCount()) return;
    if (!IsFullyShattered())
    {
        FMPGlassWork Work;
        Work.State=State.Get();
        Work.Color=Tint.ToFColor(false);
        Work.bLODChange=true;
        Work.PrepareSheet();
        if (Work.Updated)
        {
            RenderSurface->SetSection(0,MoveTemp(Work.Surface));
            RenderSurface->SetSection(1,MoveTemp(Work.Cracks));
            RenderSurface->Commit(State->SurfaceBounds,false);
        }
    }
    // Avoid duplicating currently airborne polygons in the floor mesh.
    if (State->LandTimes.IsEmpty() || LOD==3) UpdateGround();
}

void AMPGlassPane::UpdateGround()
{
    const int32 LOD=State->LOD;
    if (LOD==3 || State->FloorEnds.IsEmpty())
    {
        if (IsValid(Ground))
        {
            Ground->ClearSections();
            Ground->Commit(FBox(ForceInit),false);
        }
        return;
    }
    if (!IsValid(Ground))
    {
        Ground=NewObject<UGlassRenderComponent>(this,NAME_None,RF_Transient);
        Ground->SetupAttachment(RenderSurface);
        Ground->SetAbsolute(true,true,true);
        Ground->SetSourceOnly(RenderSurface->IsSourceOnly());
    }
    Ground->SetMaterial(0,RenderSurface->GetMaterial(0));
    Ground->SetMaterial(1,EdgeMaterial);
    FGlassMeshBatch Faces,Rims;
    const auto& Points=State->FloorPoints;
    if (LOD<2) Faces.Reserve(Points.Num());
    if (LOD==0) Rims.Reserve(2*Points.Num());
    if (LOD==2) Rims.Reserve(3*State->FloorEnds.Num());
    int32 Start=0;
    for (const int32 End:State->FloorEnds)
    {
        const int32 N=End-Start;
        if (LOD==2)
        {
            // A single flat glint per polygon on the horizontal receiver.
            const int32 Base=Rims.V.Num();
            for (int32 i:{Start,Start+N/3,Start+2*N/3})
                Rims.Vertex(FVector(Points[i]),FColor(75,114,124),FVector::UpVector);
            Rims.Fan(Base);
            Start=End;
            continue;
        }
        FVector Center=FVector::ZeroVector;
        if (LOD==0)
        {
            for (int32 i=Start;i<End;++i) Center+=FVector(Points[i]);
            Center/=N;
        }
        const int32 Base=Rims.V.Num();
        for (int32 i=Start;i<End;++i)
        {
            const FVector P(Points[i]);
            Faces.Vertex(P,LOD==0?FColor(76,132,147,35):FColor(112,186,198,115),FVector::UpVector);
            if (LOD!=0) continue;
            Rims.Vertex(P,FColor(121,186,184),FVector::UpVector);
            Rims.Vertex(FMath::Lerp(P,Center,.05),FColor(180,230,224),FVector::UpVector);
            const int32 A=Base+2*(i-Start),B=Base+2*((i-Start+1)%N);
            Rims.Bridge(A,B,B+1,A+1);
        }
        Faces.Fan(Start);
        Start=End;
    }
    Faces.Seal();
    Rims.Seal();
    Ground->SetSection(0,MoveTemp(Faces));
    Ground->SetSection(1,MoveTemp(Rims));
    Ground->Commit(State->GroundBounds,false);
    if (!Ground->IsRegistered()) Ground->RegisterComponent();
}

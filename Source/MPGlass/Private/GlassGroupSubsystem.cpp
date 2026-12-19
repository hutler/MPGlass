#include "GlassGroupSubsystem.h"
#include "MPGlassPane.h"
#include "GlassRenderComponent.h"
#include "Async/ParallelFor.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
constexpr int32 SlotCount=6; // attached faces/rims, flight faces/rims, floor faces/rims

struct FSource
{
    FGlassSnapshot Data;
    FVector3f Offset;
    float Delay;
};

int32 Front(const FGlassStreams& S) { return S.DistantIndices ? S.DistantIndices : S.IndexCount(); }

void AddIndices(TArray<int32>& Out,const FGlassStreams& S,int32 Begin,int32 End,int32 Base)
{
    if (Begin==End) return;
    const int32 At=Out.AddUninitialized(End-Begin);
    auto Copy=[&](const auto& Src)
    {
        for (int32 i=Begin;i<End;++i)
        {
            checkSlow(Src[i]+Base>=0);
            Out[At+i-Begin]=Src[i]+Base;
        }
    };
    if (S.ShortIndices.IsEmpty()) Copy(S.I);
    else Copy(S.ShortIndices);
}

struct FMerge
{
    int32 Slot=0;
    uint64 NewId=0;
    FTransform3f ToLocal;
    TArray<FSource,TInlineAllocator<16>> Input;
    TArray<FGlassSnapshot,TInlineAllocator<16>> Previous;
    FGlassSnapshot Prefix;
    FGlassStreams Out;

    void Build()
    {
        const bool bMoving=Slot==2 || Slot==3;
        bool bAppend=bMoving && Prefix.IsValid();
        int32 Vertices=0,Indices=0,Changed=0;
        bool bLast=true;
        for (int32 k=0;k<Input.Num();++k)
        {
            const auto& Now=Input[k].Data;
            const auto& Old=Previous[k];
            Changed+=Now!=Old;
            if (Old && (!Now || Old->FlightId!=Now->FlightId || Now->V.Num()<Old->V.Num()))
                bAppend=false;
            if (!Now) continue;
            Vertices+=Now->VertexCount();
            Indices+=Now->IndexCount();
            bLast&=Now->bLastFlightUpdate;
        }
        if (!Vertices) return;
        if (Slot<2)
        {
            // The staging allocation for a large static upload is expensive.
            // Use one compact discard if most members changed together.
            static const bool ForceRanges=FParse::Param(FCommandLine::Get(),TEXT("GlassForceRanges"));
            const bool Sparse=ForceRanges || Changed*2<=Input.Num();
            Out.PartVertices=Vertices;
            Out.PartIndices=Indices;
            for (const auto& In:Input)
            {
                if (!In.Data) continue;
                if (!In.Data->bRegional) Out.Parts.Add({In.Data,In.Offset});
                else
                {
                    Out.bRegional=Sparse;
                    for (const auto& Region:In.Data->Parts)
                        Out.Parts.Add({Region.Source,In.Offset+Region.Translation});
                }
            }
            return;
        }
        Out.V.Reserve(Vertices);
        Out.C.Reserve(Vertices);
        Out.Basis.Reserve(2*Vertices);
        Out.I.Reserve(Indices);
        if (bMoving)
        {
            Out.UV.Reserve(4*Vertices);
            Out.FlightId=bAppend?Prefix->FlightId:NewId;
            Out.bLastFlightUpdate=bLast;
        }
        // Keep the existing prefix in emission order, even when different
        // panes fire on different frames. Each new shard owns its vertices.
        TArray<int32> Back;
        if (bAppend)
        {
            const auto& S=*Prefix;
            Out.V.Append(S.V);
            Out.Basis.Append(S.Basis);
            Out.C.Append(S.C);
            Out.UV.Append(S.UV);
            AddIndices(Out.I,S,0,Front(S),0);
            AddIndices(Back,S,Front(S),S.IndexCount(),0);
        }
        FPackedNormal X(ToLocal.TransformVector(FVector3f::ForwardVector));
        FPackedNormal Z(ToLocal.TransformVector(FVector3f::UpVector));
        Z.Vector.W=127;
        for (int32 k=0;k<Input.Num();++k)
        {
            const auto& In=Input[k];
            if (!In.Data) continue;
            const auto& S=*In.Data;
            const auto* Old=bAppend?Previous[k].Get():nullptr;
            const int32 First=Old?Old->V.Num():0;
            const int32 Num=S.V.Num()-First;
            if (!Num) continue;
            const int32 Base=Out.V.Num()-First;
            Out.C.Append(S.C.GetData()+First,Num);
            // The landing pose is world-space. The group uses the first
            // pane's local space while WPO continues to run in world space.
            const int32 VStart=Out.V.AddUninitialized(Num);
            const int32 BStart=Out.Basis.AddUninitialized(Num*2);
            for (int32 i=0;i<Num;++i)
            {
                Out.V[VStart+i]=ToLocal.TransformPosition(S.V[First+i]);
                Out.Basis[BStart+2*i]=X;
                Out.Basis[BStart+2*i+1]=Z;
            }
            if (bMoving)
            {
                const int32 Start=Out.UV.Num();
                Out.UV.Append(S.UV.GetData()+4*First,4*Num);
                if (In.Delay!=0)
                    for (int32 i=Start+1;i<Out.UV.Num();i+=4)
                        Out.UV[i].Y=float(Out.UV[i].Y)+In.Delay;
            }
            AddIndices(Out.I,S,Old?Front(*Old):0,Front(S),Base);
            const int32 Skip=Old?Old->IndexCount()-Front(*Old):0;
            AddIndices(Back,S,Front(S)+Skip,S.IndexCount(),Base);
        }
        if (Back.Num())
        {
            Out.DistantIndices=Out.I.Num();
            Out.I.Append(Back);
        }
        check(Out.V.Num()==Vertices && Out.I.Num()==Indices);
        check(!bMoving || Out.UV.Num()==Vertices*4);
        Out.Seal();
    }
};

struct FMember
{
    TWeakObjectPtr<AMPGlassPane> Pane;
    FTransform Pose;
    FVector3f Offset;
    FGlassSnapshot Last[SlotCount];
};
}

struct FGlassGroup
{
    TWeakObjectPtr<UGlassRenderComponent> Mesh;
    TArray<FMember> Members;
    double Epoch=0;
    bool bFlying=false,bFar=false;
    TWeakObjectPtr<UMaterialInterface> Base;
};

namespace
{
bool CanWiden(const AMPGlassPane& Pane)
{
    static const bool Disable=FParse::Param(FCommandLine::Get(),TEXT("GlassNarrowHybrid"));
    return !Disable && Pane.FragmentMode==EMPGlassEffect::Hybrid &&
        Pane.DebrisMode==EMPGlassDebris::SparseFlight && Pane.HybridNativeFraction<=.5f &&
        IMPGlassFragmentRenderer::Find() && (!Pane.GetImpactCount() || Pane.GetActiveFragmentMode()!=EMPGlassEffect::Native);
}
}

struct FGlassRow
{
    TArray<TWeakObjectPtr<AMPGlassPane>> Panes;
    TArray<int32,TInlineAllocator<16>> Tiers;
    TArray<TSharedPtr<FGlassGroup>> Groups;
    double NextCheck=0;
    bool bAdaptive=false,bLightHybrid=false;
};

TArray<int32,TInlineAllocator<16>> MPGlass::Partition(TConstArrayView<int32> Tiers)
{
    check(Tiers.Num()<=16);
    constexpr int32 Limit[]={2,5,10,10};
    // Find a minimum number of contiguous ranges. For ties avoid singletons
    // and balance the widths. A close pane caps the size of its entire range.
    int32 Cost[17]={},Width[16]={};
    for (int32 i=Tiers.Num()-1;i>=0;--i)
    {
        Cost[i]=MAX_int32;
        int32 MaxWidth=10;
        for (int32 j=i;j<Tiers.Num();++j)
        {
            MaxWidth=FMath::Min(MaxWidth,Limit[Tiers[j]]);
            const int32 N=j-i+1;
            if (N>MaxWidth) break;
            const int32 Score=Cost[j+1]+8192+(N==1?256:0)+N*N;
            if (Score<Cost[i]) { Cost[i]=Score; Width[i]=N; }
        }
    }
    TArray<int32,TInlineAllocator<16>> Result;
    for (int32 i=0;i<Tiers.Num();i+=Width[i]) Result.Add(Width[i]);
    return Result;
}

bool AMPGlassPane::GroupRenderingAdaptive(const TArray<AMPGlassPane*>& Panes)
{
    if (Panes.IsEmpty() || !IsValid(Panes[0])) return false;
    auto* World=Panes[0]->GetWorld();
    if (!World || !World->IsGameWorld()) return false;
    auto* Registry=World->GetSubsystem<UGlassGroupSubsystem>();
    return Registry && Registry->Add(Panes,true);
}

bool AMPGlassPane::GroupRendering(const TArray<AMPGlassPane*>& Panes)
{
    if (Panes.Num()<2 || Panes.Num()>16 || !IsValid(Panes[0])) return false;
    auto* World=Panes[0]->GetWorld();
    if (!World || !World->IsGameWorld()) return false;
    auto* Registry=World->GetSubsystem<UGlassGroupSubsystem>();
    return Registry && Registry->Add(Panes,false);
}

bool UGlassGroupSubsystem::Add(const TArray<AMPGlassPane*>& Panes,bool bAdaptive)
{
    if (Panes.Num()<2 || Panes.Num()>16) return false;
    auto* Leader=Panes[0];
    if (!Leader->GlassMaterial || !Leader->EdgeMaterial || !Leader->FlightGlass || !Leader->FlightRim)
        return false;
    const FTransform Origin=Leader->GetActorTransform();
    TSet<AMPGlassPane*> Seen;
    for (auto* P:Panes)
    {
        if (!IsValid(P) || !P->State || P->GetWorld()!=GetWorld() || P->IsHidden() || Seen.Contains(P) ||
            P->RenderSurface->IsSourceOnly() || !P->RenderSurface->IsVisible() ||
            !P->GetActorScale3D().Equals(FVector::OneVector) || !P->GetActorQuat().Equals(Origin.GetRotation()) ||
            P->FlightGlass!=Leader->FlightGlass || P->GlassMaterial!=Leader->GlassMaterial || P->EdgeMaterial!=Leader->EdgeMaterial)
            return false;
        Seen.Add(P);
    }
    auto& Row=*Rows.Add_GetRef(MakeShared<FGlassRow>());
    Row.bAdaptive=bAdaptive;
    Row.bLightHybrid=bAdaptive;
    for (auto* P:Panes)
    {
        Row.Panes.Add(P);
        Row.bLightHybrid=Row.bLightHybrid && CanWiden(*P);
        Row.Tiers.Add(bAdaptive?P->ChooseLOD():0);
    }
    Repartition(Row);
    if (!Handle.IsValid())
        Handle=FWorldDelegates::OnWorldPostActorTick.AddUObject(this,&UGlassGroupSubsystem::Flush);
    return true;
}

bool UGlassGroupSubsystem::Update(FGlassRow& Row,double Now)
{
    for (const auto& Batch:Row.Groups)
    {
        auto* Mesh=Batch->Mesh.Get();
        bool Far=true;
        if (!Mesh) return false;
        for (const auto& Member:Batch->Members)
        {
            auto* P=Member.Pane.Get();
            if (!P || P->IsHidden() || !P->RenderSurface->IsVisible() ||
                !P->GetActorTransform().Equals(Member.Pose) ||
                P->GlassMaterial!=Batch->Base.Get() || P->EdgeMaterial!=Mesh->GetMaterial(1))
                return false;
            if (P->GetClass()==AMPGlassPane::StaticClass()) P->AdvanceLandings(Now);
            Far&=P->bUsingFar;
        }
        if (Far!=Batch->bFar)
        {
            Batch->bFar=Far;
            Batch->Members[0].Pane->SetOpticalPair(Mesh,Far,true);
        }
    }
    if (Row.bAdaptive && Now>=Row.NextCheck)
    {
        Row.NextCheck=Now+.125;
        bool bChanged=false,Light=true;
        for (int32 i=0;i<Row.Panes.Num();++i)
        {
            auto* P=Row.Panes[i].Get();
            Light=Light && CanWiden(*P);
            // An intact pane has no fracture timer. Retain its own hysteresis.
            const int32 LOD=P->GetImpactCount()?P->GetGlassLOD():P->EstimateLOD(Row.Tiers[i]);
            bChanged|=Row.Tiers[i]!=LOD;
            Row.Tiers[i]=LOD;
        }
        bChanged|=Light!=Row.bLightHybrid;
        Row.bLightHybrid=Light;
        if (bChanged) Repartition(Row);
    }
    return true;
}

void UGlassGroupSubsystem::Repartition(FGlassRow& Row)
{
    TArray<int32,TInlineAllocator<16>> Widths;
    if (Row.bAdaptive)
    {
        // Only widen the medium tier. Keep the actual hysteresis, damage,
        // native share and near-camera cap independent of the proxy width.
        auto Layout=Row.Tiers;
        if (Row.bLightHybrid)
            for (auto& Tier:Layout) if (Tier==1) Tier=2;
        Widths=MPGlass::Partition(Layout);
    }
    else Widths.Add(Row.Panes.Num());
    TArray<TSharedPtr<FGlassGroup>> Next;
    int32 Start=0;
    for (int32 Width:Widths)
    {
        auto* Same=Row.Groups.FindByPredicate([&](const auto& Old)
        {
            return Old && Old->Members.Num()==Width && Old->Members[0].Pane==Row.Panes[Start];
        });
        Next.Add(Same?MoveTemp(*Same):Create(Row,Start,Width));
        Start+=Width;
    }
    // Keep source components suppressed throughout. A new proxy gets its
    // complete snapshots and the original shot clocks in this same flush.
    for (auto& Old:Row.Groups)
        if (Old && Old->Mesh.IsValid()) Old->Mesh->DestroyComponent();
    Row.Groups=MoveTemp(Next);
}

TSharedPtr<FGlassGroup> UGlassGroupSubsystem::Create(FGlassRow& Row,int32 First,int32 Count)
{
    auto* Leader=Row.Panes[First].Get();
    const FTransform Origin=Leader->GetActorTransform();
    auto Result=MakeShared<FGlassGroup>();
    auto& Group=*Result;
    auto* Mesh=NewObject<UGlassRenderComponent>(Leader,NAME_None,RF_Transient);
    Mesh->SetupAttachment(Leader->RenderSurface);
    Mesh->SetCluster();
    Mesh->SetMaterial(0,Leader->GlassMaterial);
    Mesh->SetMaterial(1,Leader->EdgeMaterial);
    auto* Flight=UMaterialInstanceDynamic::Create(Leader->FlightGlass,Mesh);
    if (Leader->GlassMaterial) Flight->CopyMaterialUniformParameters(Leader->GlassMaterial);
    Mesh->SetMaterial(2,Flight);
    Mesh->SetMaterial(3,Leader->FlightRim);
    const auto Q=Origin.GetRotation();
    Mesh->SetCustomPrimitiveDataVector4(1,FVector4(Q.X,Q.Y,Q.Z,Q.W));
    Mesh->SetCustomPrimitiveDataFloat(5,float(Q.W));
    Group.Mesh=Mesh;
    Group.Base=Leader->GlassMaterial;
    static uint32 Phase=0;
    const int32 Slot=int32(Phase++%8);
    for (int32 i=First;i<First+Count;++i)
    {
        auto* P=Row.Panes[i].Get();
        P->GroupPhase=Slot;
        P->RenderGroupSize=Count;
        auto& M=Group.Members.AddDefaulted_GetRef();
        M.Pane=P;
        M.Pose=P->GetActorTransform();
        M.Offset=FVector3f(Origin.InverseTransformPosition(P->GetActorLocation()));
        for (auto* Part:{P->RenderSurface.Get(),P->FlightMesh.Get(),P->Ground.Get()})
            if (Part) Part->SetSourceOnly(true);
    }
    Mesh->RegisterComponent();
    return Result;
}

void UGlassGroupSubsystem::Release(FGlassGroup& Group)
{
    if (auto* Mesh=Group.Mesh.Get()) Mesh->DestroyComponent();
    for (auto& Member:Group.Members)
        if (auto* P=Member.Pane.Get())
        {
            P->GroupPhase=INDEX_NONE;
            P->RenderGroupSize=0;
            // Keep outstanding batches alive when the row breaks up mid-flight.
            if (P->GetFlyingBatchCount() && P->GetClass()==AMPGlassPane::StaticClass())
                P->SetActorTickEnabled(true);
            for (auto* Part:{P->RenderSurface.Get(),P->FlightMesh.Get(),P->Ground.Get()})
                if (IsValid(Part)) Part->SetSourceOnly(false);
        }
}

void UGlassGroupSubsystem::Deinitialize()
{
    FWorldDelegates::OnWorldPostActorTick.Remove(Handle);
    Rows.Empty();
    Super::Deinitialize();
}

void UGlassGroupSubsystem::Flush(UWorld* World,ELevelTick TickType,float Delta)
{
    if (World!=GetWorld() || Rows.IsEmpty()) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MPGlass_FlushGroups);
    TArray<FGlassGroup*,TInlineAllocator<32>> Groups;
    for (int32 i=Rows.Num()-1;i>=0;--i)
    {
        auto& Row=*Rows[i];
        if (!Update(Row,World->GetTimeSeconds()))
        {
            for (auto& G:Row.Groups) Release(*G);
            Rows.RemoveAtSwap(i);
            continue;
        }
        for (auto& G:Row.Groups) Groups.Add(G.Get());
    }
    struct FSubmit
    {
        UGlassRenderComponent* Mesh;
        int32 Start;
        int32 End;
        FBox Box;
    };
    TArray<FMerge> Jobs;
    TArray<FSubmit> Submit;
    static uint64 NextId=0;
    for (int32 g=Groups.Num()-1;g>=0;--g)
    {
        auto& Group=*Groups[g];
        auto* Mesh=Group.Mesh.Get();
        double Earliest=DBL_MAX;
        uint32 Dirty=0;
        for (auto& Member:Group.Members)
        {
            auto* P=Member.Pane.Get();
            if (P->GetFlyingBatchCount()) Earliest=FMath::Min(Earliest,P->FlightStart());
            int32 Slot=0;
            for (auto* Part:{P->RenderSurface.Get(),P->FlightMesh.Get(),P->Ground.Get()})
            {
                for (int32 j=0;j<2;++j,++Slot)
                    if ((Part?Part->SectionIdentity(j):nullptr)!=Member.Last[Slot].Get()) Dirty|=1u<<Slot;
            }
        }
        if (!Dirty) continue;
        if (Jobs.IsEmpty()) Jobs.Reserve(Groups.Num()*SlotCount);
        const bool bRebase=Earliest!=DBL_MAX && (!Group.bFlying || Earliest!=Group.Epoch);
        Group.bFlying=Earliest!=DBL_MAX;
        if (bRebase)
        {
            Group.Epoch=Earliest;
            Mesh->SetCustomPrimitiveDataFloat(0,float(Earliest));
            Dirty|=12u;
        }
        const FTransform Inv=Group.Members[0].Pose.Inverse();
        FBox Box(ForceInit);
        const int32 Start=Jobs.Num();
        for (int32 Slot=0;Slot<SlotCount;++Slot)
        {
            FMerge* Job=nullptr;
            if (Dirty&(1u<<Slot))
            {
                Job=&Jobs.AddDefaulted_GetRef();
                Job->Slot=Slot;
                Job->ToLocal=FTransform3f(Inv);
                Job->NewId=++NextId;
                if (!bRebase && (Slot==2 || Slot==3)) Job->Prefix=Mesh->Snapshot(Slot);
            }
            for (auto& Member:Group.Members)
            {
                auto* P=Member.Pane.Get();
                auto* Part=Slot<2?P->RenderSurface.Get():(Slot<4?P->FlightMesh.Get():P->Ground.Get());
                if (Job)
                {
                    Job->Previous.Add(MoveTemp(Member.Last[Slot]));
                    Member.Last[Slot]=Part?Part->Snapshot(Slot%2):FGlassSnapshot{};
                    Job->Input.Add({Member.Last[Slot],Member.Offset,float(P->FlightStart()-Group.Epoch)});
                }
                if (!Member.Last[Slot]) continue;
                const auto& B=Part->GetLocalBox();
                Box+=Slot<2?B.ShiftBy(FVector(Member.Offset)):B.TransformBy(Inv);
            }
        }
        Submit.Add({Mesh,Start,Jobs.Num(),Box});
    }
    if (Jobs.IsEmpty()) return;
    // Only immutable CPU arrays cross the thread boundary.
    ParallelFor(Jobs.Num(),[&](int32 i){Jobs[i].Build();},EParallelForFlags::Unbalanced);
    for (const auto& Batch:Submit)
    {
        for (int32 i=Batch.Start;i<Batch.End;++i)
            Batch.Mesh->SetSection(Jobs[i].Slot,MoveTemp(Jobs[i].Out));
        Batch.Mesh->Commit(Batch.Box,false);
    }
}

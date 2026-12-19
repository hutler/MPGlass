#include "GlassRenderComponent.h"
#include "LocalVertexFactory.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialRenderProxy.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "PrimitiveViewRelevance.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "RHICommandList.h"
#include "DynamicRHI.h"

namespace
{
static_assert(sizeof(FVector3f)==12 && sizeof(FPackedNormal)==4 && sizeof(FColor)==4 && sizeof(FVector2DHalf)==4);

static TAutoConsoleVariable<float> CVarGlassBevelDistance(
    TEXT("mp.Glass.BevelDistance"),900.f,TEXT("Skip back bevels beyond this distance in cm. Zero disables LOD."),ECVF_RenderThreadSafe);

// One independent discard domain per section. The four attributes occupy
// aligned ranges of one vertex allocation. A write never invalidates another
// section, even on RHIs that rename the entire buffer on a write-only lock.
class FGlassBuffers
{
    FVertexBuffer Vertices;
    FShaderResourceViewRHIRef Positions,Basis,Colors,UVs;
    uint32 Capacity=0,IndexCapacity=0,TexCoords=0,IndexStride=0;
    ERHIFeatureLevel::Type FeatureLevel;
    uint32 TangentOffset=0,ColorOffset=0,UVOffset=0,Bytes=0;
public:
    // Each entry refers to immutable vertex data, never a mutable pane or a raw
    // address that could have been reused after a reset.
    struct FSpan
    {
        TWeakPtr<const FGlassStreams> Source;
        FVector3f Translation;
        uint32 Start,FirstIndex;
    };
    TArray<FSpan> Spans;
    bool bPersistent=false;
    static bool Regional(const FGlassStreams& S)
    {
        static const bool Enabled=!FParse::Param(FCommandLine::Get(),TEXT("GlassCompact"));
        return Enabled && S.bRegional && RHIGetInterfaceType()==ERHIInterfaceType::D3D12;
    }

    uint64 UploadRegions(FRHICommandListBase& Cmd,const FGlassStreams& Source,bool NewVB,bool NewIB)
    {
        // Preserve the material's primitive order. Reserve only vertex space,
        // never pad the index stream with invisible triangles. A growing run
        // can consume spare space before the next unchanged region.
        const uint32 Limit=IndexStride==2 ? FMath::Min(Capacity,65536u):Capacity;
        uint32 Slack=Limit-Source.PartVertices;
        TArray<FSpan> Next;
        Next.Reserve(Source.Parts.Num());
        TArray<FIntPoint,TInlineAllocator<8>> Runs;
        uint32 V=0,I=0,First=Source.PartIndices,Last=0;
        bool Dirty=false;
        for (int32 K=0;K<Source.Parts.Num();++K)
        {
            const auto& Part=Source.Parts[K];
            const auto& S=*Part.Source;
            const auto* Old=Spans.IsValidIndex(K)?&Spans[K]:nullptr;
            const bool Same=Old && Old->Source.Pin()==Part.Source && Old->Translation==Part.Translation
                && Old->Start>=V && Old->Start-V<=Slack;
            if (Same)
            {
                Slack-=Old->Start-V;
                V=Old->Start;
            }
            const bool Update=NewVB || !Same;
            if (Update)
            {
                if (!Dirty) Runs.Emplace(K,K);
                Runs.Last().Y=K;
            }
            Dirty=Update;
            if (NewIB || !Same || Old->FirstIndex!=I)
            {
                First=FMath::Min(First,I);
                Last=I+S.IndexCount();
            }
            Next.Add({Part.Source,Part.Translation,V,I});
            V+=S.V.Num();
            I+=S.IndexCount();
            if (Spans.IsEmpty() && K+1<Source.Parts.Num())
            {
                const uint32 Gap=FMath::Min(Slack,uint32(S.V.Num()/8));
                Slack-=Gap;
                V+=Gap;
            }
        }
        check(V<=Limit && I==uint32(Source.PartIndices));
        uint64 BytesSent=0;
        // Bound the number of GPU copies on a highly fragmented update.
        if (Runs.Num()>3)
        {
            Runs[0].Y=Runs.Last().Y;
            Runs.SetNum(1,EAllowShrinking::No);
        }
        for (const auto& Run:Runs)
        {
            const uint32 Start=Next[Run.X].Start;
            const uint32 Num=Next[Run.Y].Start+Source.Parts[Run.Y].Source->V.Num()-Start;
            auto Copy=[&](uint32 Base,uint32 Size,auto Fill)
            {
                auto* Dst=static_cast<uint8*>(Cmd.LockBuffer(Vertices.VertexBufferRHI,Base+Start*Size,Num*Size,RLM_WriteOnly));
                for (int32 K=Run.X;K<=Run.Y;++K)
                    Fill(Dst+(Next[K].Start-Start)*Size,Source.Parts[K]);
                Cmd.UnlockBuffer(Vertices.VertexBufferRHI);
                BytesSent+=Num*Size;
            };
            Copy(0,12,[](uint8* Dst,const FGlassPart& P){
                const auto& PositionsIn=P.Source->V;
                auto* Out=reinterpret_cast<FVector3f*>(Dst);
                for (int32 J=0;J<PositionsIn.Num();++J) Out[J]=PositionsIn[J]+P.Translation;
            });
            Copy(TangentOffset,8,[](uint8* Dst,const FGlassPart& P){ FMemory::Memcpy(Dst,P.Source->Basis.GetData(),8*P.Source->V.Num()); });
            Copy(ColorOffset,4,[](uint8* Dst,const FGlassPart& P){ FMemory::Memcpy(Dst,P.Source->C.GetData(),4*P.Source->V.Num()); });
        }
        if (NewVB)
        {
            FMemory::Memzero(Cmd.LockBuffer(Vertices.VertexBufferRHI,UVOffset,Capacity*4,RLM_WriteOnly),Capacity*4);
            Cmd.UnlockBuffer(Vertices.VertexBufferRHI);
            BytesSent+=Capacity*4;
        }
        if (Last>First)
        {
            const uint32 Size=(Last-First)*IndexStride;
            auto* Data=Cmd.LockBuffer(Indices.IndexBufferRHI,First*IndexStride,Size,RLM_WriteOnly);
            auto Pack=[&](auto* Out)
            {
                for (int32 K=0;K<Next.Num();++K)
                {
                    if (Next[K].FirstIndex<First || Next[K].FirstIndex>=Last) continue;
                    const auto& S=*Source.Parts[K].Source;
                    for (int32 Id:S.I) *Out++=Next[K].Start+Id;
                    for (uint16 Id:S.ShortIndices) *Out++=Next[K].Start+Id;
                }
            };
            if (IndexStride==2) Pack(static_cast<uint16*>(Data));
            else Pack(static_cast<uint32*>(Data));
            Cmd.UnlockBuffer(Indices.IndexBufferRHI);
            BytesSent+=Size;
        }
        Spans=MoveTemp(Next);
        VertexCount=V;
        Layout={0,I,0};
        FlightId=0;
        TriangleCount=I/3;
        DistantTriangles=0;
        return BytesSent;
    }

    uint64 FlightId=0;
    FGlassIndexLayout Layout;
    FIndexBuffer Indices;
    FLocalVertexFactory Factory;
    uint32 VertexCount=0,TriangleCount=0,DistantTriangles=0;

    explicit FGlassBuffers(ERHIFeatureLevel::Type Level):FeatureLevel(Level),Factory(Level,"MPGlass") {}
    ~FGlassBuffers()
    {
        ReleaseVertices();
        Indices.ReleaseResource();
    }

    void ReleaseVertices()
    {
        Factory.ReleaseResource();
        Positions.SafeRelease();
        Basis.SafeRelease();
        Colors.SafeRelease();
        UVs.SafeRelease();
        Vertices.ReleaseResource();
    }

    static bool UseRanges(const FGlassStreams& Source)
    {
        static const bool bDisable=FParse::Param(FCommandLine::Get(),TEXT("GlassFullUpload"));
        return Source.FlightId && !bDisable && RHIGetInterfaceType()==ERHIInterfaceType::D3D12;
    }

    // D3D12 puts BUF_Dynamic in an upload heap. Keep frequently edited pane
    // sections there. Flight geometry is read every frame but written only
    // once per impact, so let the RHI stage those writes into GPU-local memory.
    EBufferUsageFlags Usage() const { return TexCoords==4 || bPersistent ? BUF_Static:BUF_Dynamic; }
    uint64 ReservedBytes() const { return uint64(Bytes)+uint64(IndexCapacity)*IndexStride; }

    bool Fits(ERHIFeatureLevel::Type Level,const FGlassStreams& Source) const
    {
        return Level==FeatureLevel && Capacity>=uint32(Source.VertexCount()) && IndexCapacity>=uint32(Source.IndexCount())
            && TexCoords==(Source.UV.IsEmpty()?1u:4u) && IndexStride==Source.Stride();
    }

    void Allocate(FRHICommandListBase& Cmd,uint32 Count,uint32 Channels)
    {
        if (Capacity>=Count && TexCoords==Channels) return;
        ReleaseVertices();
        Capacity=Align(FMath::Max(Count,Capacity+Capacity/5),64u);
        TexCoords=Channels;
        TangentOffset=Capacity*sizeof(FVector3f);
        ColorOffset=TangentOffset+Capacity*2*sizeof(FPackedNormal);
        UVOffset=ColorOffset+Capacity*sizeof(FColor);
        Bytes=UVOffset+Capacity*TexCoords*sizeof(FVector2DHalf);
        auto Desc=FRHIBufferCreateDesc::CreateVertex(TEXT("MPGlass.Vertices"),Bytes);
        Desc.AddUsage(Usage()|BUF_ShaderResource).DetermineInitialState();
        Vertices.VertexBufferRHI=Cmd.CreateBuffer(Desc);
        Vertices.InitResource(Cmd);
        auto View=[&](EPixelFormat Format,uint32 Offset,uint32 Elements)
        {
            return Cmd.CreateShaderResourceView(Vertices.VertexBufferRHI,FRHIViewDesc::CreateBufferSRV()
                .SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(Format)
                .SetOffsetInBytes(Offset).SetNumElements(Elements));
        };
        Positions=View(PF_R32_FLOAT,0,Capacity*3);
        Basis=View(PF_R8G8B8A8_SNORM,TangentOffset,Capacity*2);
        Colors=View(PF_R8G8B8A8,ColorOffset,Capacity);
        UVs=View(PF_G16R16F,UVOffset,Capacity*TexCoords);
        FLocalVertexFactory::FDataType Data;
        constexpr auto Fetch=EVertexStreamUsage::ManualFetch;
        Data.PositionComponent={&Vertices,0,12,VET_Float3};
        Data.PositionComponentSRV=Positions;
        Data.TangentBasisComponents[0]={&Vertices,TangentOffset,0,8,VET_PackedNormal,Fetch};
        Data.TangentBasisComponents[1]={&Vertices,TangentOffset,4,8,VET_PackedNormal,Fetch};
        Data.TangentsSRV=Basis;
        Data.ColorComponent={&Vertices,ColorOffset,0,4,VET_Color,Fetch};
        Data.ColorComponentsSRV=Colors;
        Data.NumTexCoords=TexCoords;
        Data.TextureCoordinatesSRV=UVs;
        Data.LightMapCoordinateIndex=0;
        Data.LightMapCoordinateComponent={&Vertices,UVOffset,0,TexCoords*4,VET_Half2,Fetch};
        for (uint32 i=0;i<TexCoords;i+=2)
            Data.TextureCoordinates.Emplace(&Vertices,UVOffset,i*4,TexCoords*4,TexCoords==1?VET_Half2:VET_Half4,Fetch);
        Factory.SetData(Cmd,Data);
        Factory.InitResource(Cmd);
    }

    uint64 Upload(FRHICommandListBase& Cmd,const FGlassStreams& Source)
    {
        const uint32 Count=Source.VertexCount(),N=Source.IndexCount();
        const uint32 Stride=Source.Stride();
        check(Count && N && N%3==0);
        check(Source.V.Num()==Source.C.Num() && Source.Basis.Num()==Source.V.Num()*2);
        check(Source.UV.IsEmpty() || Source.UV.Num()==Source.VertexCount()*4);

        // Static D3D12 locks stage precisely the requested range. Never apply
        // this to discard/rename buffers, or rely on other RHIs preserving data.
        const bool bRanges=UseRanges(Source);
        const bool bContinue=bRanges && FlightId==Source.FlightId && VertexCount<=Count && TexCoords==4;
        const bool bReserve=bRanges && !Source.bLastFlightUpdate;
        const uint32 OldV=bContinue && Capacity>=Count ? VertexCount : 0;
        const uint32 Main=bRanges && Source.DistantIndices ? uint32(Source.DistantIndices) : N;
        const uint32 Back=N-Main;
        const bool bExtend=bContinue && IndexStride==Stride && Layout.CanExtend(Main,Back,IndexCapacity);
        const uint32 OldMain=bExtend?Layout.Main:0,OldBack=bExtend?Layout.Back:0;
        uint64 Written=0;
        // A burst can grow faster than the old 20% policy. Reserve slack
        // only on allocation, never after the final pane collapse.
        const uint32 Channels=Source.UV.IsEmpty()?1:4;
        const bool UseRegions=Regional(Source);
        if (bPersistent!=UseRegions)
        {
            ReleaseVertices();
            Indices.ReleaseResource();
            Capacity=IndexCapacity=0;
            Spans.Reset();
            bPersistent=UseRegions;
        }
        const bool NewVB=Count>Capacity || TexCoords!=Channels;
        const bool NewIB=IndexCapacity<N || IndexStride!=Stride;
        if (NewVB)
        {
            Spans.Reset();
            Allocate(Cmd,bReserve?Count+3*Count/4:(UseRegions?Count+Count/8:Count),Channels);
        }
        if (NewIB)
        {
            Indices.ReleaseResource();
            // A stride change can occur in either direction as cracks grow
            // and shrink. Never compound spare capacity on a format switch.
            const uint32 Prior=IndexStride==Stride?IndexCapacity:0;
            IndexStride=Stride;
            IndexCapacity=Align(bReserve ? N+3*N/4 : FMath::Max(N,Prior+Prior/5),64u);
            auto Desc=FRHIBufferCreateDesc::CreateIndex(TEXT("MPGlass.Indices"),IndexCapacity*Stride,Stride);
            Desc.AddUsage(Usage()).DetermineInitialState();
            Indices.IndexBufferRHI=Cmd.CreateBuffer(Desc);
            Indices.InitResource(Cmd);
        }
        if (UseRegions) return UploadRegions(Cmd,Source,NewVB || Spans.IsEmpty(),NewIB);
        if (Source.PartVertices)
        {
            check(TexCoords==1 && !Source.FlightId);
            auto* Base=static_cast<uint8*>(Cmd.LockBuffer(Vertices.VertexBufferRHI,0,Bytes,RLM_WriteOnly));
            auto* PositionsOut=reinterpret_cast<FVector3f*>(Base);
            int32 Start=0;
            for (const FGlassPart& Part:Source.Parts)
            {
                const auto& S=*Part.Source;
                const int32 Size=S.V.Num();
                if (Part.Translation.IsZero()) FMemory::Memcpy(PositionsOut+Start,S.V.GetData(),Size*sizeof(FVector3f));
                else
                {
                    const FVector3f Offset=Part.Translation;
                    auto* RESTRICT Dst=PositionsOut+Start;
                    const auto* RESTRICT Src=S.V.GetData();
                    for (int32 i=0;i<Size;++i) Dst[i]=Src[i]+Offset;
                }
                FMemory::Memcpy(Base+TangentOffset+Start*8,S.Basis.GetData(),Size*8);
                FMemory::Memcpy(Base+ColorOffset+Start*4,S.C.GetData(),Size*4);
                Start+=Size;
            }
            check(Start==Source.PartVertices);
            FMemory::Memzero(Base+UVOffset,Count*sizeof(FVector2DHalf));
            Cmd.UnlockBuffer(Vertices.VertexBufferRHI);
            void* IndexBase=Cmd.LockBuffer(Indices.IndexBufferRHI,0,N*Stride,RLM_WriteOnly);
            auto Pack=[&](auto* Dst)
            {
                int32 Offset=0;
                for (const FGlassPart& Part:Source.Parts)
                {
                    const auto& S=*Part.Source;
                    if (S.ShortIndices.Num())
                    {
                        const int32 Size=S.ShortIndices.Num();
                        const uint16* RESTRICT Src=S.ShortIndices.GetData();
                        if (!Offset && sizeof(*Dst)==2) FMemory::Memcpy(Dst,Src,Size*2);
                        else for (int32 i=0;i<Size;++i) Dst[i]=Offset+Src[i];
                        Dst+=Size;
                    }
                    else
                        for (int32 Id:S.I) *Dst++=Offset+Id;
                    Offset+=S.V.Num();
                }
            };
            if (Stride==2) Pack(static_cast<uint16*>(IndexBase));
            else Pack(static_cast<uint32*>(IndexBase));
            Cmd.UnlockBuffer(Indices.IndexBufferRHI);
            Layout={0,N,0};
            FlightId=0;
            VertexCount=Count;
            DistantTriangles=0;
            TriangleCount=N/3;
            return Bytes+N*Stride;
        }
        auto Write=[&](FRHIBuffer* Buffer,uint32 Offset,const void* Src,uint32 Size)
        {
            if (!Size) return;
            void* Dst=Cmd.LockBuffer(Buffer,Offset,Size,RLM_WriteOnly);
            FMemory::Memcpy(Dst,Src,Size);
            Cmd.UnlockBuffer(Buffer);
            Written+=Size;
        };
        if (bRanges && (OldV || Capacity>Count+64))
        {
            auto Tail=[&](uint32 Offset,const auto& Values,uint32 PerVertex)
            {
                const uint32 Size=PerVertex*sizeof(Values[0]);
                Write(Vertices.VertexBufferRHI,Offset+OldV*Size,Values.GetData()+OldV*PerVertex,(Count-OldV)*Size);
            };
            Tail(0,Source.V,1);
            Tail(TangentOffset,Source.Basis,2);
            Tail(ColorOffset,Source.C,1);
            Tail(UVOffset,Source.UV,4);
        }
        else
        {
            auto* Base=static_cast<uint8*>(Cmd.LockBuffer(Vertices.VertexBufferRHI,0,Bytes,RLM_WriteOnly));
            FMemory::Memcpy(Base,Source.V.GetData(),Count*sizeof(FVector3f));
            FMemory::Memcpy(Base+TangentOffset,Source.Basis.GetData(),Count*2*sizeof(FPackedNormal));
            FMemory::Memcpy(Base+ColorOffset,Source.C.GetData(),Count*sizeof(FColor));
            if (Source.UV.IsEmpty()) FMemory::Memzero(Base+UVOffset,Count*sizeof(FVector2DHalf));
            else FMemory::Memcpy(Base+UVOffset,Source.UV.GetData(),Count*4*sizeof(FVector2DHalf));
            Cmd.UnlockBuffer(Vertices.VertexBufferRHI);
            Written+=Bytes;
        }
        Layout=bExtend?FGlassIndexLayout{Layout.Split,Main,Back}:FGlassIndexLayout::Make(Main,Back,IndexCapacity);
        const auto* Data=Stride==2?reinterpret_cast<const uint8*>(Source.ShortIndices.GetData()):
            reinterpret_cast<const uint8*>(Source.I.GetData());
        Write(Indices.IndexBufferRHI,(Layout.Split+OldMain)*Stride,Data+OldMain*Stride,(Main-OldMain)*Stride);
        Write(Indices.IndexBufferRHI,Layout.First()*Stride,Data+(Main+OldBack)*Stride,(Back-OldBack)*Stride);
        FlightId=Source.FlightId;
        VertexCount=Count;
        DistantTriangles=Source.DistantIndices/3;
        TriangleCount=N/3;
        return Written;
    }
};

// Exclusive leases. Only empty sections enter the shared cache. The RHI
// orders subsequent writes after the old draw (or renames dynamic buffers).
// Bucket by vertex count so a chip cannot pin a collapse-sized allocation.
class FGlassPool
{
    FCriticalSection Mutex;
    using FLease=TUniquePtr<FGlassBuffers>;
    TMap<uint32,TArray<FLease>> Free;
    uint64 Idle[2]={},Live=0,Peak=0;
    int32 Users=0;
    uint32 Hits=0;
    static uint32 Bucket(uint32 Count,bool bStatic)
    {
        return FMath::CeilLogTwo(FMath::Max(64u,Count))*2+uint32(bStatic);
    }
public:
    void Join()
    {
        FScopeLock Guard(&Mutex);
        ++Users;
    }
    void Leave(uint64 Bytes)
    {
        FScopeLock Guard(&Mutex);
        Live-=Bytes;
        if (--Users) return;
        check(Live==0);
#if !UE_BUILD_SHIPPING
        if (FParse::Param(FCommandLine::Get(),TEXT("GlassBufferStats")))
            UE_LOG(LogTemp,Display,TEXT("MPPool hits %u peak %llu dynamic %llu static %llu"),Hits,Peak,Idle[0],Idle[1]);
#endif
        Free.Empty();
        Idle[0]=Idle[1]=Peak=Hits=0;
    }
    void Resize(uint64 Before,uint64 After)
    {
        if (After==Before) return;
        FScopeLock Guard(&Mutex);
        Live=Live-Before+After;
        Peak=FMath::Max(Peak,Live+Idle[0]+Idle[1]);
    }
    void Recycle(FLease& Resource)
    {
        if (!Resource) return;
        FLease Retired=MoveTemp(Resource);
        FScopeLock Guard(&Mutex);
        const uint64 Bytes=Retired->ReservedBytes();
        const bool bStatic=Retired->Usage()==BUF_Static;
        Live-=Bytes;
        if (Idle[bStatic]+Bytes>12*1024*1024) return;
        Idle[bStatic]+=Bytes;
        const uint32 Key=Bucket(Retired->VertexCount,bStatic);
        Free.FindOrAdd(Key).Add(MoveTemp(Retired));
    }
    FLease Acquire(ERHIFeatureLevel::Type Level,const FGlassStreams& Source,FLease Growing={})
    {
        FScopeLock Guard(&Mutex);
        const bool bStatic=!Source.UV.IsEmpty() || FGlassBuffers::Regional(Source);
        const uint32 First=Bucket(Source.VertexCount(),bStatic);
        const uint32 Last=First+(Growing?2u:0u);
        // A growing flight can consume a retired buffer in the next size
        // class. Do not retain the old, undersized buffer in the idle pool.
        for (uint32 Key=First;Key<=Last;Key+=2)
        {
            auto* Bin=Free.Find(Key);
            if (!Bin) continue;
            for (int32 i=Bin->Num()-1;i>=0;--i)
            {
                if (!(*Bin)[i]->Fits(Level,Source)) continue;
                if (Growing)
                {
                    if ((*Bin)[i]->VertexCount>2u*Source.VertexCount()) continue;
                    Live-=Growing->ReservedBytes();
                }
                auto Result=MoveTemp((*Bin)[i]);
                Result->FlightId=0;
                Result->Spans.Reset();
                Bin->RemoveAtSwap(i);
                Idle[bStatic]-=Result->ReservedBytes();
                Live+=Result->ReservedBytes();
                ++Hits;
                return Result;
            }
        }
        if (Growing) return Growing;
        return MakeUnique<FGlassBuffers>(Level);
    }
};
FGlassPool GlassPool;

struct FSectionChange
{
    int32 Slot;
    FGlassSnapshot Data;
};

class FGlassSceneProxy final : public FPrimitiveSceneProxy
{
    FMaterialRelevance Relevance;
    const FMaterialRenderProxy* Materials[4]={};
    TArray<TUniquePtr<FGlassBuffers>> Slots;
    TArray<FGlassSnapshot> Initial;
    bool bFlight,bCluster;
    bool bReady=false;
#if !UE_BUILD_SHIPPING
    uint32 Uploads=0,Growths=0,Partial=0,FlightUpdates=0;
    uint64 FlightWritten=0,FlightPayload=0,SheetWritten=0,SheetPayload=0;
    uint32 SheetPartial=0,SheetUpdates=0;
#endif

    void Replace(FRHICommandListBase& Cmd,int32 Slot,const FGlassSnapshot& Data)
    {
        if (Slot>=Slots.Num()) Slots.SetNum(Slot+1);
        auto& Section=Slots[Slot];
        if (!Data)
        {
            GlassPool.Recycle(Section);
            return;
        }
        const auto Level=GetScene().GetFeatureLevel();
        if (!Section) Section=GlassPool.Acquire(Level,*Data);
        else if (FGlassBuffers::UseRanges(*Data) && !Section->Fits(Level,*Data))
            Section=GlassPool.Acquire(Level,*Data,MoveTemp(Section));
        const uint64 Before=Section->ReservedBytes();
        [[maybe_unused]] const uint64 Written=Section->Upload(Cmd,*Data);
        GlassPool.Resize(Before,Section->ReservedBytes());
#if !UE_BUILD_SHIPPING
        ++Uploads;
        if (Slot<2 && !Data->FlightId)
        {
            const uint64 Payload=uint64(Data->VertexCount())*28+uint64(Data->IndexCount())*Data->Stride();
            SheetWritten+=Written;
            SheetPayload+=Payload;
            SheetPartial+=Written<Payload;
            ++SheetUpdates;
        }
        if (Data->FlightId)
        {
            const uint64 Payload=uint64(Data->V.Num())*40+uint64(Data->IndexCount())*(Data->ShortIndices.IsEmpty()?4:2);
            ++FlightUpdates;
            FlightWritten+=Written;
            FlightPayload+=Payload;
            Partial+=Written<Payload;
        }
        Growths+=Section->ReservedBytes()!=Before;
#endif
    }

public:
    FGlassSceneProxy(const UGlassRenderComponent* Mesh,const TArray<FGlassSnapshot>& Source,bool bMoving)
        : FPrimitiveSceneProxy(Mesh),Relevance(Mesh->GetMaterialRelevance(GetScene().GetShaderPlatform())),
          Initial(Source),bFlight(bMoving),bCluster(Mesh->IsCluster())
    {
        // Local vertex factories use the scene primitive ID on GPUScene RHIs.
        // On the remaining platforms the proxy owns the persistent uniform.
        EnableGPUSceneSupportFlags();
        bSinglePassGDME=true; // No per-family state, only per-view bevel selection.
        for (int i=0;i<Mesh->GetNumMaterials();++i)
        {
            auto* Material=Mesh->GetMaterial(i);
            if (!Material) Material=UMaterial::GetDefaultMaterial(MD_Surface);
            Materials[i]=Material->GetRenderProxy();
        }
    }

    virtual SIZE_T GetTypeHash() const override
    {
        static uint8 Tag;
        return reinterpret_cast<SIZE_T>(&Tag);
    }
    virtual uint32 GetMemoryFootprint() const override
    {
        return sizeof(*this)+GetAllocatedSize()+Slots.GetAllocatedSize()+Slots.Num()*sizeof(FGlassBuffers);
    }
    virtual void CreateRenderThreadResources(FRHICommandListBase& Cmd) override
    {
        GlassPool.Join();
        for (int i=0;i<Initial.Num();++i) if (Initial[i]) Replace(Cmd,i,Initial[i]);
        Initial.Empty();
        bReady=true;
    }
    virtual void DestroyRenderThreadResources() override
    {
#if !UE_BUILD_SHIPPING
        if (Uploads && FParse::Param(FCommandLine::Get(),TEXT("GlassBufferStats")))
        {
            uint64 Reserved=0,StaticBytes=0;
            for (const auto& Section:Slots) if (Section)
            {
                Reserved+=Section->ReservedBytes();
                if (Section->Usage()==BUF_Static) StaticBytes+=Section->ReservedBytes();
            }
            UE_LOG(LogTemp,Display,TEXT("MPBuffers uploads %u reused %u reserved %llu static %llu"),
                Uploads,Uploads-Growths,Reserved,StaticBytes);
            if (SheetPayload)
                UE_LOG(LogTemp,Display,TEXT("MPSurface written %llu payload %llu partial %u total %u"),
                    SheetWritten,SheetPayload,SheetPartial,SheetUpdates);
            if (FlightPayload)
                UE_LOG(LogTemp,Display,TEXT("MPFlight written %llu payload %llu partial %u total %u"),
                    FlightWritten,FlightPayload,Partial,FlightUpdates);
        }
#endif
        uint64 Bytes=0;
        for (const auto& Section:Slots) if (Section) Bytes+=Section->ReservedBytes();
        Slots.Empty();
        if (bReady) GlassPool.Leave(Bytes);
        bReady=false;
    }
    void Update(FRHICommandListBase& Cmd,const TArray<FSectionChange>& Changes,bool bMoving)
    {
        bFlight=bMoving;
        for (const auto& Change:Changes)
        {
            if (bReady) Replace(Cmd,Change.Slot,Change.Data);
            else
            {
                if (Initial.Num()<=Change.Slot) Initial.SetNum(Change.Slot+1);
                Initial[Change.Slot]=Change.Data;
            }
        }
    }
    virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
    {
        FPrimitiveViewRelevance R;
        R.bDrawRelevance=IsShown(View);
        R.bDynamicRelevance=true;
        R.bRenderInMainPass=ShouldRenderInMainPass();
        R.bRenderCustomDepth=ShouldRenderCustomDepth();
        Relevance.SetPrimitiveViewRelevance(R);
        R.bVelocityRelevance=DrawsVelocity() && R.bOpaque && R.bRenderInMainPass;
        return R;
    }
    virtual bool CanBeOccluded() const override { return !Relevance.bDisableDepthTest; }

    virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views,const FSceneViewFamily& Family,
        uint32 VisibilityMap,FMeshElementCollector& Collector) const override
    {
        for (int i=0;i<Slots.Num();++i)
        {
            const auto* Section=Slots[i].Get();
            if (!Section || !Section->TriangleCount) continue;
            const auto* Material=Materials[bCluster?(i%4):((bFlight?2:0)+(i&1))];
            const float Limit=Section->DistantTriangles && Section->DistantTriangles!=Section->TriangleCount
                ? CVarGlassBevelDistance.GetValueOnAnyThread():0.f;
            for (uint32 Mask=VisibilityMap;Mask;Mask&=Mask-1)
            {
                const int32 View=FPlatformMath::CountTrailingZeros(Mask);
                auto& Batch=Collector.AllocateMesh();
                Batch.VertexFactory=&Section->Factory;
                Batch.MaterialRenderProxy=Material;
                Batch.ReverseCulling=IsLocalToWorldDeterminantNegative();
                Batch.Type=PT_TriangleList;
                Batch.DepthPriorityGroup=SDPG_World;
                Batch.CastShadow=false;
                auto& Element=Batch.Elements[0];
                Element.PrimitiveUniformBuffer=GetUniformBuffer();
                Element.IndexBuffer=&Section->Indices;
                Element.MinVertexIndex=0;
                Element.MaxVertexIndex=Section->VertexCount-1;
                const bool bReduced=Limit>0 &&
                    FVector::DistSquared(Views[View]->ViewMatrices.GetViewOrigin(),GetBounds().Origin)>FMath::Square(Limit);
                Element.FirstIndex=bReduced?Section->Layout.Split:Section->Layout.First();
                Element.NumPrimitives=bReduced?Section->DistantTriangles:Section->TriangleCount;
                Collector.AddMesh(View,Batch);
            }
        }
    }
};
}

UGlassRenderComponent::UGlassRenderComponent()
{
    SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetGenerateOverlapEvents(false);
    SetCanEverAffectNavigation(false);
    SetCastShadow(false);
}

FBoxSphereBounds UGlassRenderComponent::CalcBounds(const FTransform& LocalToWorld) const
{
    return LocalBox.IsValid?FBoxSphereBounds(LocalBox).TransformBy(LocalToWorld):
        FBoxSphereBounds(LocalToWorld.GetLocation(),FVector::ZeroVector,0.);
}

void UGlassRenderComponent::SetSection(int32 Slot,FGlassStreams&& Geometry)
{
    check(Slot>=0 && Slot<32);
    if (Slot>=Sections.Num()) Sections.SetNum(Slot+1);
    if (!Geometry.IndexCount()) Sections[Slot].Reset();
    else Sections[Slot]=MakeShared<FGlassStreams,ESPMode::ThreadSafe>(MoveTemp(Geometry));
    DirtyMask|=1u<<Slot;
}

void UGlassRenderComponent::ClearSections()
{
    for (int i=0;i<Sections.Num();++i)
        if (Sections[i]) SetSection(i,{});
}

void UGlassRenderComponent::Commit(const FBox& BoundsBox,bool bInFlight)
{
    bFlight=bInFlight;
    if (bSourceOnly)
    {
        LocalBox=BoundsBox;
        DirtyMask=0;
        return;
    }
    if (LocalBox!=BoundsBox)
    {
        LocalBox=BoundsBox;
        UpdateBounds();
        MarkRenderTransformDirty();
    }
    MarkRenderDynamicDataDirty();
}

void UGlassRenderComponent::SetSourceOnly(bool bValue)
{
    if (bSourceOnly==bValue) return;
    bSourceOnly=bValue;
    UpdateBounds();
    MarkRenderStateDirty();
}

FPrimitiveSceneProxy* UGlassRenderComponent::CreateSceneProxy()
{
    DirtyMask=0;
    if (bSourceOnly) return nullptr;
    return new FGlassSceneProxy(this,Sections,bFlight);
}

void UGlassRenderComponent::SendRenderDynamicData_Concurrent()
{
    Super::SendRenderDynamicData_Concurrent();
    auto* Proxy=static_cast<FGlassSceneProxy*>(GetSceneProxy());
    if (!Proxy) return;
    TArray<FSectionChange> Changes;
    for (int32 i=0;i<Sections.Num();++i)
        if (DirtyMask&(1u<<i)) Changes.Add({i,Sections[i]});
    DirtyMask=0;
    ENQUEUE_RENDER_COMMAND(MPGlassUpdate)(
        [Proxy,Changes=MoveTemp(Changes),Moving=bFlight](FRHICommandListImmediate& Cmd)
        {
            Proxy->Update(Cmd,Changes,Moving);
        });
}

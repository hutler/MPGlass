#pragma once

#include "Components/MeshComponent.h"
#include "PackedNormal.h"
#include "Math/Vector2DHalf.h"
#include "GlassRenderComponent.generated.h"

// Worker-built streams. The component retains immutable snapshots so a new
// scene proxy (PIE, scene re-registration or material edit) can replay them.
struct FGlassStreams;
using FGlassSnapshot=TSharedPtr<const FGlassStreams,ESPMode::ThreadSafe>;

struct FGlassPart
{
    FGlassSnapshot Source;
    FVector3f Translation;
};

struct FGlassStreams
{
    // Static group sections reference sealed pane snapshots directly. No
    // extra CPU copy of the large crack network is needed for the group.
    TArray<FGlassPart> Parts;
    int32 PartVertices=0,PartIndices=0;
    bool bRegional=false;
    void AddRegion(const FGlassSnapshot& Part)
    {
        if (!Part || !Part->IndexCount()) return;
        Parts.Add({Part,FVector3f::ZeroVector});
        PartVertices+=Part->VertexCount();
        PartIndices+=Part->IndexCount();
        bRegional=true;
    }
    TArray<FVector3f> V;
    TArray<FPackedNormal> Basis;
    TArray<FColor> C;
    TArray<FVector2DHalf> UV;
    TArray<int32> I;
    TArray<uint16> ShortIndices;
    int32 DistantIndices=0;
    // Nonzero only for immutable, append-only snapshots within the same flight.
    uint64 FlightId=0;
    bool bLastFlightUpdate=false;

    void Append(const FGlassStreams& Other)
    {
        const int32 Base=V.Num();
        V.Append(Other.V);
        Basis.Append(Other.Basis);
        C.Append(Other.C);
        UV.Append(Other.UV);
        if (Other.I.IsEmpty()) return;
        const int32 Offset=I.AddUninitialized(Other.I.Num());
        int32* Out=I.GetData()+Offset;
        for (int32 Index:Other.I) *Out++=Base+Index;
    }

    // Only seal the final snapshot. Region caches keep editable 32-bit indices.
    void Seal()
    {
        if (V.Num()>65536 || I.IsEmpty()) return;
        ShortIndices.SetNumUninitialized(I.Num());
        for (int32 i=0;i<I.Num();++i)
        {
            checkSlow(V.IsValidIndex(I[i]));
            ShortIndices[i]=uint16(I[i]);
        }
        I.Empty();
    }
    int32 IndexCount() const { return PartIndices+I.Num()+ShortIndices.Num(); }
    int32 VertexCount() const { return PartVertices+V.Num(); }
    uint32 Stride() const { return (PartVertices?PartVertices<=65536:!ShortIndices.IsEmpty())?2u:4u; }
};

// The immutable snapshot stores [main, back]. On D3D12 put back bevels
// before the main range, growing to the left, while faces grow to the right.
// Both ranges stay contiguous for a single draw at either bevel distance.
struct FGlassIndexLayout
{
    uint32 Split=0, Main=0, Back=0;
    uint32 First() const { return Split-Back; }
    uint32 Count() const { return Main+Back; }

    bool CanExtend(uint32 NewMain,uint32 NewBack,uint32 Capacity) const
    {
        return NewMain>=Main && NewBack>=Back && NewBack<=Split && NewMain<=Capacity-Split;
    }
    static FGlassIndexLayout Make(uint32 Main,uint32 Back,uint32 Capacity)
    {
        const uint32 Free=Capacity-Main-Back;
        // Reserve in proportion to the two streams. Back bevels are quads.
        const uint32 Extra=Back?uint32(uint64(Free)*Back/(Main+Back)):0;
        return {Back+Extra-Extra%6,Main,Back};
    }
};

UCLASS()
class UGlassRenderComponent final : public UMeshComponent
{
    GENERATED_BODY()
public:
    UGlassRenderComponent();
    virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
    virtual int32 GetNumMaterials() const override { return bDebris?4:2; }
    virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
    virtual void SendRenderDynamicData_Concurrent() override;

    void SetSection(int32 Slot,FGlassStreams&& Geometry);
    void ClearSections();
    void Commit(const FBox& BoundsBox,bool bInFlight);
    void SetDebris() { bDebris=true; }
    void SetCluster() { bDebris=bCluster=true; }
    bool IsCluster() const { return bCluster; }
    void SetSourceOnly(bool bValue);
    bool IsSourceOnly() const { return bSourceOnly; }
    const FBox& GetLocalBox() const { return LocalBox; }
    // Game-thread identity check only. Last holds the old snapshot alive.
    const FGlassStreams* SectionIdentity(int32 Slot) const
    {
        return Sections.IsValidIndex(Slot)?Sections[Slot].Get():nullptr;
    }
    FGlassSnapshot Snapshot(int32 Slot) const
    {
        return Sections.IsValidIndex(Slot)?Sections[Slot]:FGlassSnapshot{};
    }
private:
    TArray<FGlassSnapshot> Sections;
    FBox LocalBox{ForceInit};
    uint32 DirtyMask=0;
    bool bSourceOnly=false,bCluster=false;
    bool bDebris=false;
    bool bFlight=false;
};

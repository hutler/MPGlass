#pragma once

#include "CoreMinimal.h"
#include "MPGlassProfile.h"

namespace MPGlass
{
struct FCell
{
    TArray<FVector2D> Polygon;
    TArray<int32> Edges;
    FVector2D Center = FVector2D::ZeroVector;
    FBox2D Bounds{ForceInit};
    double Area = 0;
    bool bAttached = true;
    int32 Revision=0;
    bool Contains(FVector2D P) const;
};

enum class EFractureLine : uint8 { Arc, Ray, Split };

struct FBond
{
    FVector2D A, B;
    int32 First, Second = INDEX_NONE;
    float Strength = 1.f;
    float Visibility = 0.f;
    float Variation;
    EFractureLine Line=EFractureLine::Arc;
    float RayWeight=0;
    bool bFrame = false;
    int32 Web = INDEX_NONE;
    int32 Revision=0;
};

// Local XZ coordinates, centimetres. No dependency on scene collision or rendering.
struct FSheet
{
    FMPGlassWebSettings WebSettings;
    bool bPreservePane=false;
    FVector2D HalfSize = FVector2D(60,110);
    TArray<FCell> Cells;
    TArray<FBond> Bonds;
    double RemainingFraction = 1;
    double SupportFraction = 1;
    int32 AttachedCount = 0;
    TArray<FVector2D> Impacts;
    int32 Junctions = 0;
    void Generate(FVector2D Origin, int32 Seed);
    int32 FindCell(FVector2D P) const;
    void Impact(FVector2D P, float Energy, TArray<int32>& Detached);
    void ReleaseUnsupported(TArray<int32>& Detached);
    // Each group moves as one piece. Broken bonds never join two cells.
    TArray<TArray<int32>> GroupDebris(const TArray<int32>& Detached,const FMPGlassShardSettings& Settings={}) const;
private:
    // Build on demand for panes traced repeatedly. Cuts only shrink an existing
    // polygon and append new IDs, so old bin membership remains conservative.
    static constexpr int32 GridSide=12;
    mutable int32 Queries=0,Indexed=0;
    mutable TArray<TArray<int32>> Grid;
    int32 PatternSeed = 0;
    void CutWeb(FVector2D P, float Power);
    void SplitEdge(int32 Edge, FVector2D Point);
    void CutSegment(FVector2D A, FVector2D B, FBond Seam, bool bFirst, TArray<int32>& Candidates);
};
}

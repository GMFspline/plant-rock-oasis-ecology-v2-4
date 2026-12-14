#include "OasisEcologyActor.h"
#include "OasisEcologyCache.h"
#include "OasisPipeline.h"
#include "OasisVegetationCoverage.h"
#include "OasisV24.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "ImageUtils.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
#include "UObject/Class.h"

namespace OasisV24Diagnostics
{
    using OasisVegetationCoverage::FGrid;
    const TCHAR* const LayerLabels24[] = { TEXT("Canopy"),TEXT("Shrub"),TEXT("Ground"),TEXT("All") };
    const TCHAR* const Modes[] = { TEXT("Disabled"),TEXT("Fields"),TEXT("Ground"),TEXT("Woody"),TEXT("Full") };
    // 0: all; 1..6: primary habitat; 7..11: water distance. NoWater is not an infinite distance.
    const TCHAR* const Zones[] = { TEXT("All"),TEXT("Wetland"),TEXT("MoistTransition"),TEXT("OasisCore"),TEXT("SalineTransition"),TEXT("AridFringe"),TEXT("None"),TEXT("0_10m"),TEXT("10_30m"),TEXT("30_60m"),TEXT("60m_plus"),TEXT("NoWater") };
    const FColor Soil(41,34,29), Water(16,41,72), Absent(85,85,85);
    const FColor Ink[] = { FColor(81,185,104),FColor(231,159,74),FColor(111,199,227),FColor(218,229,107) };
    FString Num(double X) { return FString::Printf(TEXT("%.9g"), X); }
    FString Div(double A, double B) { return B > 0. ? Num(A/B) : FString(); }
    FString Quoted(FString S)
    {
        S.ReplaceInline(TEXT("\""),TEXT("\"\"")); S.ReplaceInline(TEXT("\r"),TEXT(" ")); S.ReplaceInline(TEXT("\n"),TEXT(" "));
        return FString(TEXT("\""))+S+TEXT("\"");
    }
    class FCsv
    {
        TUniquePtr<FArchive> File;
        FString Buffer;
        void Flush()
        {
            if (File && Buffer.Len())
            {
                FTCHARToUTF8 Bytes(*Buffer);
                File->Serialize(const_cast<ANSICHAR*>(Bytes.Get()), Bytes.Length());
            }
            Buffer.Reset();
        }
    public:
        FCsv(const FString& Dir, const TCHAR* Name, const TCHAR* Header)
            : File(IFileManager::Get().CreateFileWriter(*FPaths::Combine(Dir,Name))), Buffer(Header) { Buffer += TEXT("\n"); }
        void Row(const FString& R) { Buffer += R; Buffer += TEXT("\n"); if (Buffer.Len() >= 65536) Flush(); }
        void Key(const TCHAR* K, const FString& V) { Row(FString(K)+TEXT(",")+Quoted(V)); }
        template<class T> void Object(const FString& K, const T& Obj)
        {
            FString S; T::StaticStruct()->ExportText(S,&Obj,nullptr,nullptr,0,nullptr); Key(*K,S);
        }
        bool Finish() { if (!File) return false; Flush(); const bool Ok = File->Close() && !File->IsError(); File.Reset(); return Ok; }
    };
    template<class T> void Check(FCsv& CSV, int32 S, const FString& Name, const TArray<T>& Data)
    {
        const FString Hash = Data.Num() ? FString::Printf(TEXT("%08x"),FCrc::MemCrc32(Data.GetData(),Data.Num()*sizeof(T))) : FString();
        CSV.Row(FString::Printf(TEXT("%d,%s,%d,%s"),S,*Name,Data.Num(),*Hash));
    }
    bool IsGroundCA(const FOasisSpeciesProfile& P, const FOasisV24Settings& Settings)
    {
        static const FName Grass(TEXT("GroundCover")),Reeds(TEXT("Reeds")),Salt(TEXT("Halophytes"));
        return (Settings.Mode==EOasisV24Mode::Ground || Settings.Mode==EOasisV24Mode::Full)
            && (P.SpeciesName==Grass || (!Settings.bGrassOnly && (P.SpeciesName==Reeds || P.SpeciesName==Salt)));
    }
    // The legacy grid constructor enforces exactly the same domain, resolution and edge-area corrections for both generations.
    void Ellipses(FGrid& G, const TArray<FOasisSpeciesProfile>& Profiles, const FOasisV23Settings& Settings, const TArray<FOasisInstanceData>& Instances)
    {
        for (const FOasisInstanceData& I : Instances)
        {
            const int32 S=I.SpeciesId, L=OasisV23::Layer(Profiles[S]);
            if (!OasisVegetationCoverage::IsLayerEnabled(Settings,L)) continue;
            const double A=double(Profiles[S].V23.ProjectionRadius)*FMath::Abs(I.Scale.X);
            const double B=double(Profiles[S].V23.ProjectionRadius)*FMath::Abs(I.Scale.Y)*Profiles[S].V24.CrownAspect;
            if (!(A>0. && B>0.) || !FMath::IsFinite(A) || !FMath::IsFinite(B)) continue;
            float Sin,Cos; FMath::SinCos(&Sin,&Cos,FMath::DegreesToRadians(I.Rotation.Yaw));
            const double RX=FMath::Sqrt(A*A*Cos*Cos+B*B*Sin*Sin), RY=FMath::Sqrt(A*A*Sin*Sin+B*B*Cos*Cos);
            const double X=double(I.Location.X)-G.Min.X,Y=double(I.Location.Y)-G.Min.Y;
            if (X+RX<0. || X-RX>G.Extent.X || Y+RY<0. || Y-RY>G.Extent.Y) continue;
            const auto Bound = [&G](double D,int32 N){ return FMath::FloorToInt(FMath::Clamp(D/G.CellSize,0.,double(N-1))); };
            const int32 X0=Bound(X-RX,G.Width), X1=Bound(X+RX,G.Width), Y0=Bound(Y-RY,G.Height), Y1=Bound(Y+RY,G.Height);
            for (int32 Row=Y0;Row<=Y1;++Row)
                for (int32 Col=X0;Col<=X1;++Col)
                {
                    const int32 J=Row*G.Width+Col;
                    if (G.Surface[J]!=OasisVegetationCoverage::Land || G.Species[S][J]) continue;
                    const double DX=Col*double(G.CellSize)+.5*G.CellWidth(Col)-X,DY=Row*double(G.CellSize)+.5*G.CellHeight(Row)-Y;
                    const double U=(Cos*DX+Sin*DY)/A, V=(-Sin*DX+Cos*DY)/B;
                    if (U*U+V*V<=1.) { G.Species[S][J]=G.Total[J]=1; G.Layers[J]|=uint8(1<<L); }
                }
        }
    }
    bool PNG(const FString& Dir,const FString& Name,int32 W,int32 H,const TArray<FColor>& Pixels)
    {
        if (W<=0 || H<=0 || int64(W)*H!=Pixels.Num()) return false;
        TArray<uint8> Bytes; FImageUtils::CompressImageArray(W,H,Pixels,Bytes);
        return Bytes.Num() && FFileHelper::SaveArrayToFile(Bytes,*FPaths::Combine(Dir,Name));
    }
    FColor Heat(float X)
    {
        return FMath::Lerp(FLinearColor(FColor(45,34,65)),FLinearColor(FColor(252,210,86)),FMath::Clamp(X,0.f,1.f)).ToFColor(true);
    }
    template<class F> TArray<FColor> Paint(int32 W,int32 H,F Color)
    {
        TArray<FColor> Out; Out.SetNumUninitialized(W*H);
        for (int32 Y=0;Y<H;++Y) for (int32 X=0;X<W;++X) Out[(H-1-Y)*W+X]=Color(Y*W+X);
        return Out;
    }
    FColor Domain(uint8 Mask) { return Mask==OasisVegetationCoverage::Water ? Water : FColor::Black; }
    FString SpeciesFile(int32 S,const TCHAR* Field) { return FString::Printf(TEXT("Species_%d_%s.png"),S,Field); }
    typedef TArray<float> FOasisV24Field::* FMember;
    const TCHAR* const Members[] = { TEXT("Suitability"),TEXT("Capacity"),TEXT("Seed"),TEXT("Biomass"),TEXT("Facilitation"),TEXT("Competition"),TEXT("Mortality"),TEXT("Propagation") };
    FMember const Access[] = { &FOasisV24Field::S,&FOasisV24Field::K,&FOasisV24Field::Seed,&FOasisV24Field::B,&FOasisV24Field::F,&FOasisV24Field::R,&FOasisV24Field::Death,&FOasisV24Field::Propagation };
    struct FDomain
    {
        TArray<uint8> Habitat,Band;
        TArray<int32> Sim;
        explicit FDomain(const FOasisEcologyCache& C,const FGrid& G)
        {
            const int32 N=G.Surface.Num(); Habitat.Init(6,N); Band.Init(11,N); Sim.Init(INDEX_NONE,N);
            for (int32 I=0;I<N;++I) if (G.Surface[I]==OasisVegetationCoverage::Land)
            {
                const int32 T=G.TerrainCells[I];
                if (C.Habitat.Cells.IsValidIndex(T)) Habitat[I]=1+FMath::Clamp(int32(C.Habitat.Cells[T].Primary),0,5);
                const float D=C.Environment.WaterDistance.IsValidIndex(T) ? C.Environment.WaterDistance[T] : -1.f;
                Band[I]=D<0.f ? 11 : D<1000.f ? 7 : D<3000.f ? 8 : D<6000.f ? 9 : 10;
                const int32 J=C.V24.Index(G.Position(I));
                if (C.V24.Land.IsValidIndex(J) && C.V24.Land[J]) Sim[I]=J;
            }
        }
    };
    struct FBin
    {
        int32 Land=0,Instances=0,Origins=0; double Area=0.,Covered=0.,Biomass=0.;
        void Add(double A,bool Hit,int32 N,float B) { ++Land; Area+=A; if (Hit) Covered+=A; Instances+=N; Origins+=int32(N>0); Biomass+=A*B; }
    };
    struct FScope
    {
        int32 S,L; FString Prefix;
        FScope(int32 Species,int32 Layer,const FString& Name,bool Bare=false) : S(Species),L(Layer)
        {
            const TCHAR* Kind=Bare ? TEXT("bare") : S>=0 ? TEXT("species") : L==3 ? TEXT("total") : TEXT("layer");
            Prefix=FString::Printf(TEXT("%s,%s,%s,%s"),Kind,S>=0 ? *FString::FromInt(S) : TEXT(""),*Quoted(Name),LayerLabels24[L]);
        }
        bool Accepts(int32 Species,int32 Layer) const { return S>=0 ? S==Species : L==3 || L==Layer; }
        bool IsCovered(const FGrid& G,int32 I) const { return S>=0 ? G.Species[S][I]!=0 : L==3 ? G.Total[I]!=0 : !!(G.Layers[I]&(1<<L)); }
    };
    double Median(const TArray<double>& Sorted)
    {
        const int32 N=Sorted.Num(); return N ? .5*(Sorted[(N-1)/2]+Sorted[N/2]) : 0.;
    }
    // Four-neighbor flood fill; unlike a node count, area remains exact for the partial last row/column.
    double PatchRow(FCsv& CSV,const FScope& Scope,const FGrid& G,const TArray<int32>& Origins,bool Bare)
    {
        const int32 N=G.Surface.Num(); TArray<uint8> Set; Set.Init(0,N);
        for (int32 I=0;I<N;++I) Set[I]=G.Surface[I]==OasisVegetationCoverage::Land && (Bare!=Scope.IsCovered(G,I));
        TArray<int32> Queue; TArray<double> Areas; double Sum=0.; int32 Inside=0,Small=0,Medium=0,Large=0;
        for (int32 I=0;I<N;++I) if (Set[I])
        {
            Queue.Reset(); Queue.Add(I); Set[I]=0; double Area=0.;
            for (int32 K=0;K<Queue.Num();++K)
            {
                const int32 J=Queue[K],X=J%G.Width; Area+=G.AreaCm2(J)/10000.; Inside+=Origins[J];
                const auto Visit=[&](int32 V){ if (Set[V]) { Set[V]=0; Queue.Add(V); } };
                if (X>0) Visit(J-1); if (X+1<G.Width) Visit(J+1); if (J>=G.Width) Visit(J-G.Width); if (J+G.Width<N) Visit(J+G.Width);
            }
            Areas.Add(Area); Sum+=Area; if (Area<25.) ++Small; else if (Area<250.) ++Medium; else ++Large;
        }
        Areas.Sort(); const int32 K=Areas.Num(); const double Max=K ? Areas.Last() : 0.;
        CSV.Row(Scope.Prefix+FString::Printf(TEXT(",%d,%s,%s,%s,%d,%d,%d,%d,%s,%s"),K,*Num(Max),*Div(Sum,K),K ? *Num(Median(Areas)) : TEXT(""),Small,Medium,Large,Inside,*Div(Inside,Sum),*Div(Max,Sum)));
        return Sum>0. ? Max/Sum : 0.;
    }
    double Cross(const FVector2D& O,const FVector2D& A,const FVector2D& B)
    {
        return (double(A.X)-O.X)*(double(B.Y)-O.Y)-(double(A.Y)-O.Y)*(double(B.X)-O.X);
    }
    // Actual offspring convex hull (not a prescribed Gaussian support). Degenerate hulls have no density estimate.
    double HullArea(TArray<FVector2D>& P)
    {
        if (P.Num()<3) return 0.; P.Sort([](const FVector2D& A,const FVector2D& B){ return A.X==B.X ? A.Y<B.Y : A.X<B.X; });
        TArray<FVector2D> H;
        for (const FVector2D& V : P) { while (H.Num()>=2 && Cross(H[H.Num()-2],H.Last(),V)<=0.) H.Pop(false); H.Add(V); }
        const int32 Split=H.Num()+1;
        for (int32 I=P.Num()-2;I>=0;--I) { while (H.Num()>=Split && Cross(H[H.Num()-2],H.Last(),P[I])<=0.) H.Pop(false); H.Add(P[I]); }
        double Twice=0.; for (int32 I=1;I+1<H.Num();++I) Twice+=Cross(H[0],H[I],H[I+1]);
        return .5*FMath::Abs(Twice)/10000.;
    }
    void ClusterRows(FCsv& CSV,int32 S,const FString& Name,const TArray<FVector2D>& Centers,const TArray<FOasisInstanceData>& Instances)
    {
        TArray<TArray<FVector2D>> Points; Points.SetNum(Centers.Num());
        for (const auto& I : Instances) if (I.SpeciesId==S && Points.IsValidIndex(I.ClusterId)) Points[I.ClusterId].Add(FVector2D(I.Location));
        for (int32 J=0;J<Centers.Num();++J)
        {
            TArray<double> D; double Sum2=0.;
            for (const auto& P : Points[J]) { const double R2=(P-Centers[J]).SizeSquared(); D.Add(FMath::Sqrt(R2)); Sum2+=R2; }
            D.Sort(); const int32 N=D.Num(); const double Area=HullArea(Points[J]);
            CSV.Row(FString::Printf(TEXT("%d,%s,%d,%.9g,%.9g,%d,%s,%s,%s,%s,%s"),S,*Quoted(Name),J,Centers[J].X,Centers[J].Y,N,N ? *Num(Median(D)) : TEXT(""),N ? *Num(D.Last()) : TEXT(""),N ? *Num(FMath::Sqrt(Sum2/N)) : TEXT(""),*Num(Area),*Div(N,Area)));
        }
    }

    bool FieldImages(const FString& Dir,const FOasisEcologyCache& C,const FOasisV24Settings& Settings,const FGrid& G,FCsv& Fields,FCsv& Config)
    {
        const auto& V=C.V24; const bool New=Settings.Mode!=EOasisV24Mode::Disabled;
        const int32 W=New ? V.W : G.Width,H=New ? V.H : G.Height,N=W*H,NS=C.BuiltProfiles.Num();
        const bool CA=Settings.Mode==EOasisV24Mode::Ground || Settings.Mode==EOasisV24Mode::Full;
        TArray<uint8> Surface; Surface.Init(OasisVegetationCoverage::Invalid,N);
        for (int32 I=0;I<N;++I)
        {
            if (!New) { Surface[I]=G.Surface[I]; continue; }
            if (V.Land[I]) Surface[I]=OasisVegetationCoverage::Land;
            else
            {
                // TerrainIndex is deliberately INDEX_NONE on ineligible CA cells (including water).
                const FVector2D P=V.Position(I); const int32 J=C.Terrain.NearestIndex(P);
                if (J!=INDEX_NONE && (C.Terrain.WaterMask[J] || OasisPipeline::InPermanentWater(C.Environment,P))) Surface[I]=OasisVegetationCoverage::Water;
            }
        }
        const auto FramePixels=[&](const TArray<float>& A,float Max)
        {
            return Paint(W,H,[&](int32 I){ return Surface[I]!=OasisVegetationCoverage::Land ? Domain(Surface[I]) : A.Num()!=N ? Absent : Heat(A[I]/Max); });
        };
        bool Ok=true;
        const TCHAR* const Summary[]={TEXT("SpeciesSuitability.png"),TEXT("CarryingCapacity.png"),TEXT("SeedSource.png"),nullptr,TEXT("CA_Facilitation.png"),TEXT("CA_Competition.png"),TEXT("CA_Mortality.png"),TEXT("CA_Propagation.png")};
        for (int32 M=0;M<8;++M)
        {
            TArray<float> Aggregate;
            for (int32 S=0;S<NS;++S)
            {
                const bool Available=New && (M<2 || (M==2 && V.Fields[S].Seed.Num()==N) || IsGroundCA(C.BuiltProfiles[S],Settings));
                const TArray<float>* A=Available ? &(V.Fields[S].*Access[M]) : nullptr;
                if (!A || A->Num()!=N) continue;
                if (!Aggregate.Num()) Aggregate.Init(0.f,N);
                double Sum=0.; float Max=0.f,Min=FLT_MAX; int32 Count=0;
                for (int32 I=0;I<N;++I) if (V.Land[I])
                {
                    const float Value=(*A)[I]; Aggregate[I]=FMath::Max(Aggregate[I],Value); Max=FMath::Max(Max,Value); Min=FMath::Min(Min,Value); Sum+=Value; ++Count;
                }
                Fields.Row(FString::Printf(TEXT("%d,%s,%s,%d,%s,%s,%s"),S,*Quoted(C.BuiltProfiles[S].SpeciesName.ToString()),Members[M],Count,Count ? *Num(Min) : TEXT(""),Count ? *Num(Max) : TEXT(""),*Div(Sum,Count)));
                const float Scale=M>=4 && Max>0.f ? Max : 1.f;
                Ok=PNG(Dir,SpeciesFile(S,Members[M]),W,H,FramePixels(*A,Scale)) && Ok;
            }
            if (Summary[M])
            {
                float Scale=1.f; if (M>=4) { float Max=0.f; for (float X:Aggregate) Max=FMath::Max(Max,X); if (Max>0.f) Scale=Max; }
                Config.Key(*FString::Printf(TEXT("display_max_%s"),Members[M]),Num(Scale));
                Ok=PNG(Dir,Summary[M],W,H,FramePixels(Aggregate,Scale)) && Ok;
            }
        }
        TArray<float> Empty;
        const int32 NF=CA ? V.Frames.Num() : 0;
        Ok=PNG(Dir,TEXT("CA_Initial.png"),W,H,FramePixels(NF ? V.Frames[0] : Empty,1.f)) && Ok;
        Ok=PNG(Dir,TEXT("CA_FinalBiomass.png"),W,H,FramePixels(NF ? V.Frames.Last() : Empty,1.f)) && Ok;
        // Entire chronology on one dashboard; originals retain native simulation resolution.
        const int32 Cols=FMath::Max(1,FMath::CeilToInt(FMath::Sqrt(float(NF)))), Rows=FMath::Max(1,FMath::DivideAndRoundUp(NF,Cols));
        const float Zoom=FMath::Min(1.f,FMath::Min(2048.f/(Cols*float(W)),2048.f/(Rows*float(H))));
        const int32 TW=FMath::Max(1,FMath::FloorToInt(W*Zoom)), TH=FMath::Max(1,FMath::FloorToInt(H*Zoom));
        TArray<FColor> Atlas; Atlas.Init(FColor::Black,(TW+1)*Cols*(TH+1)*Rows);
        for (int32 J=0;J<FMath::Max(1,NF);++J)
        {
            const TArray<FColor> P=FramePixels(NF ? V.Frames[J] : Empty,1.f);
            if (NF) Ok=PNG(Dir,FString::Printf(TEXT("CA_Frame_%03d.png"),V.FrameSteps[J]),W,H,P) && Ok;
            for (int32 Y=0;Y<TH;++Y) for (int32 X=0;X<TW;++X)
                Atlas[((J/Cols)*(TH+1)+Y)*((TW+1)*Cols)+(J%Cols)*(TW+1)+X]=P[(int64(Y)*H/TH)*W+(int64(X)*W/TW)];
        }
        return PNG(Dir,TEXT("CA_Evolution.png"),(TW+1)*Cols,(TH+1)*Rows,Atlas) && Ok;
    }
    void Marker(TArray<FColor>& P,const FGrid& G,int32 J,FColor Color,int32 Radius)
    {
        if (J==INDEX_NONE) return;
        const int32 X=J%G.Width,Y=G.Height-1-J/G.Width;
        for (int32 D=-Radius;D<=Radius;++D)
        {
            if (X+D>=0 && X+D<G.Width) P[Y*G.Width+X+D]=Color;
            if (Y+D>=0 && Y+D<G.Height) P[(Y+D)*G.Width+X]=Color;
        }
    }
    bool ProjectionImages(const FString& Dir,const FOasisEcologyCache& C,const FGrid& G,const TArray<FOasisInstanceData>& Instances,const TArray<int32>& Pixels,bool Parents)
    {
        const TCHAR* const Titles[]={TEXT("FinalCanopy.png"),TEXT("FinalShrub.png"),TEXT("FinalGroundCover.png"),TEXT("FinalVegetation.png")}; bool Ok=true;
        const auto Image=[&](const FScope& Scope)
        {
            return Paint(G.Width,G.Height,[&](int32 I){ return G.Surface[I]!=OasisVegetationCoverage::Land ? Domain(G.Surface[I]) : Scope.IsCovered(G,I) ? Ink[Scope.L] : Soil; });
        };
        for (int32 L=0;L<4;++L) Ok=PNG(Dir,Titles[L],G.Width,G.Height,Image(FScope(-1,L,TEXT("")))) && Ok;
        for (int32 S=0;S<C.BuiltProfiles.Num();++S) Ok=PNG(Dir,SpeciesFile(S,TEXT("Projection")),G.Width,G.Height,Image(FScope(S,OasisV23::Layer(C.BuiltProfiles[S]),TEXT("")))) && Ok;
        TArray<FColor> P=Paint(G.Width,G.Height,[&](int32 I){ return G.Surface[I]==OasisVegetationCoverage::Land ? Soil : Domain(G.Surface[I]); });
        for (int32 J=0;J<Instances.Num();++J)
        {
            const int32 L=OasisV23::Layer(C.BuiltProfiles[Instances[J].SpeciesId]);
            if (L<2) Marker(P,G,Pixels[J],Ink[L],1);
        }
        if (Parents) for (int32 S=0;S<C.V24.Fields.Num();++S) if (OasisV23::Layer(C.BuiltProfiles[S])<2)
            for (const FVector2D& Pt:C.V24.Fields[S].Centers) Marker(P,G,G.OriginIndex(Pt),FColor::White,3);
        return PNG(Dir,TEXT("WoodyClusters.png"),G.Width,G.Height,P) && Ok;
    }
}

bool AOasisEcologyActor::ExportV24Diagnostics()
{
    using namespace OasisV24Diagnostics;
    const bool New=V24Settings.Mode!=EOasisV24Mode::Disabled;
    const bool CA=V24Settings.Mode==EOasisV24Mode::Ground || V24Settings.Mode==EOasisV24Mode::Full;
    const bool Parents=V24Settings.Mode==EOasisV24Mode::Woody || V24Settings.Mode==EOasisV24Mode::Full;
    if ((!New && !V23Settings.bEnabled) || !Cache.IsValid() || !IsSpeciesCacheCurrent() || !Cache->bInstancesMatchFields || Cache->BuiltSeed!=Seed)
    { Report(TEXT("V2.4 comparison requires current complete generation (Generate All), including real HISM records.")); return false; }
    const auto& C=*Cache; const auto& T=C.Terrain; const auto& V=C.V24; const auto& Profiles=C.BuiltProfiles;
    const int32 NS=Profiles.Num();
    if (New && (V.W<=0 || V.H<=0 || !(V.Step>0.f) || int64(V.W)*V.H!=V.Land.Num() || V.TerrainIndex.Num()!=V.Land.Num() || V.Fields.Num()!=NS))
    { Report(TEXT("V2.4 field grid is incomplete.")); return false; }
    if (New) for (const auto& F : V.Fields) if (F.S.Num()!=V.Land.Num() || F.K.Num()!=V.Land.Num())
    { Report(TEXT("Missing V2.4 species S or K field.")); return false; }
    if (CA)
    {
        if (!V.Frames.Num() || V.FrameSteps.Num()!=V.Frames.Num() || V.FrameSteps[0]!=0 || V.FrameSteps.Last()!=V.Iterations)
        { Report(TEXT("Incomplete CA frame history.")); return false; }
        for (const auto& Frame:V.Frames) if (Frame.Num()!=V.Land.Num()) { Report(TEXT("Invalid CA frame shape.")); return false; }
        for (int32 S=0;S<NS;++S) if (IsGroundCA(Profiles[S],V24Settings) && V.Fields[S].B.Num()!=V.Land.Num())
        { Report(TEXT("Missing active ground species biomass.")); return false; }
    }
    if (ComponentSpecies.Num()!=GeneratedComponents.Num()) { Report(TEXT("Missing HISM species mapping.")); return false; }
    TArray<int32> Records,HISM; Records.Init(0,NS); HISM.Init(0,NS);
    for (const auto& I : Instances)
    {
        if (!Profiles.IsValidIndex(I.SpeciesId) || I.Location.ContainsNaN() || I.Rotation.ContainsNaN() || I.Scale.ContainsNaN())
        { Report(TEXT("Invalid recorded HISM transform/species.")); return false; }
        ++Records[I.SpeciesId];
    }
    for (int32 J=0;J<GeneratedComponents.Num();++J)
    {
        const auto* Comp=GeneratedComponents[J]; const int32 S=ComponentSpecies[J];
        if (!IsValid(Comp) || Comp->GetOwner()!=this || !HISM.IsValidIndex(S)) { Report(TEXT("Invalid generated HISM component.")); return false; }
        HISM[S]+=Comp->GetInstanceCount();
    }
    if (HISM!=Records) { Report(TEXT("HISM component counts disagree with final transforms.")); return false; }
    const uint64 PeakAtEntry=FPlatformMemory::GetStats().PeakUsedPhysical;
    const double Start=FPlatformTime::Seconds(); const TArray<FOasisInstanceData> Empty;
    FGrid G;
    if (!OasisVegetationCoverage::Build(T,C.Environment,Profiles,V23Settings,New ? Empty : Instances,G))
    { Report(TEXT("Cannot build independent projection grid.")); return false; }
    if (New) Ellipses(G,Profiles,V23Settings,Instances);
    const double ProjectionSeconds=FPlatformTime::Seconds()-Start;
    const FString MapName=FPaths::GetCleanFilename(GetOutermost()->GetName());
    const FString Dir=FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("OasisEcology"),MapName,TEXT("EcologyV24")));
    if (!IFileManager::Get().MakeDirectory(*Dir,true)) { Report(TEXT("Cannot create V2.4 diagnostic directory.")); return false; }
    FCsv Coverage(Dir,TEXT("Coverage.csv"),TEXT("scope,species_id,name,layer,region,zone,land_pixels,land_m2,instances,origin_pixels,occupancy,projected_m2,fvc,ca_cover"));
    FCsv Patches(Dir,TEXT("Patches.csv"),TEXT("scope,species_id,name,layer,count,max_m2,mean_m2,median_m2,small,medium,large,inside_instances,inside_instances_per_m2,largest_fraction"));
    FCsv Species(Dir,TEXT("Species.csv"),TEXT("species_id,name,layer,instances,centers,target,truncated,spacing_rejected,land_rejected,ground_patches,permanent_water_hits,pre_surface_points,placement_drop,attempts,parent_attempts,parent_land_rejected,habitat_rejected"));
    FCsv Raw(Dir,TEXT("Instances.csv"),TEXT("instance_id,species_id,species_name,layer,cluster_id,world_x_cm,world_y_cm,world_z_cm,pitch_deg,yaw_deg,roll_deg,scale_x,scale_y,scale_z,suitability,density,permanent_water,habitat,distance_band,origin_pixel_x,origin_pixel_y"));
    FCsv Metrics(Dir,TEXT("Metrics.csv"),TEXT("key,value")),Config(Dir,TEXT("Config.csv"),TEXT("key,value"));
    FCsv Checks(Dir,TEXT("FieldChecksums.csv"),TEXT("species_id,field,cells,crc32"));
    FCsv FieldStats(Dir,TEXT("FieldSummary.csv"),TEXT("species_id,name,field,valid_cells,min,max,mean"));
    FCsv Clusters(Dir,TEXT("WoodyClusters.csv"),TEXT("species_id,name,cluster_id,x_cm,y_cm,offspring,median_radius_cm,max_radius_cm,rms_radius_cm,hull_m2,offspring_per_m2"));
    FCsv Iter(Dir,TEXT("Iterations.csv"),TEXT("iteration,seconds"));
    const FDomain D(C,G); TArray<int32> Pixels,WaterHits; WaterHits.Init(0,NS); Pixels.Init(INDEX_NONE,Instances.Num());
    int32 Outside=0,AllWater=0,DisallowedWater=0,Truncated=0,CenterCount=0; const int32 N=G.Total.Num();
    for (int32 J=0;J<Instances.Num();++J)
    {
        const auto& I=Instances[J]; const int32 S=I.SpeciesId,L=OasisV23::Layer(Profiles[S]); const FVector2D Pt(I.Location);
        const int32 TIndex=T.NearestIndex(Pt);
        const bool Wet=(T.WaterMask.IsValidIndex(TIndex) && T.WaterMask[TIndex]) || OasisPipeline::InPermanentWater(C.Environment,Pt);
        const int32 Pix=Wet || TIndex==INDEX_NONE ? INDEX_NONE : G.OriginIndex(Pt); Pixels[J]=Pix;
        if (Wet) { ++AllWater; ++WaterHits[S]; if (!Profiles[S].bAllowPermanentWater) ++DisallowedWater; } if (Pix==INDEX_NONE) ++Outside;
        Raw.Row(FString::Printf(TEXT("%d,%d,%s,%s,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%s,%s,%s,%s"),J,S,*Quoted(Profiles[S].SpeciesName.ToString()),LayerLabels24[L],I.ClusterId,I.Location.X,I.Location.Y,I.Location.Z,I.Rotation.Pitch,I.Rotation.Yaw,I.Rotation.Roll,I.Scale.X,I.Scale.Y,I.Scale.Z,I.Suitability,I.Density,int32(Wet),Pix>=0 ? Zones[D.Habitat[Pix]] : TEXT(""),Pix>=0 ? Zones[D.Band[Pix]] : TEXT(""),Pix>=0 ? *FString::FromInt(Pix%G.Width) : TEXT(""),Pix>=0 ? *FString::FromInt(Pix/G.Width) : TEXT("")));
    }
    TArray<FScope> Scopes; Scopes.Add(FScope(-1,3,TEXT("Total")));
    for (int32 L=0;L<3;++L) Scopes.Add(FScope(-1,L,LayerLabels24[L]));
    for (int32 S=0;S<NS;++S)
    {
        const auto& P=Profiles[S]; const int32 L=OasisV23::Layer(P); const FString Name=P.SpeciesName.ToString(); Scopes.Add(FScope(S,L,Name));
        const auto IVal=[](bool Present,int32 A){ return Present ? FString::FromInt(A) : FString(); };
        FString Detail;
        if (New)
        {
            const auto& F=V.Fields[S]; const bool Woody=Parents && L<2; CenterCount+=Woody ? F.Centers.Num() : 0; Truncated+=F.Truncated;
            Detail=FString::Printf(TEXT("%s,%d,%d,%d,%d,%s"),*IVal(Woody,F.Centers.Num()),F.Target,F.Truncated,F.SpacingRejected,F.LandRejected,*IVal(L==2,F.GroundPatches));
            if (Woody) ClusterRows(Clusters,S,Name,F.Centers,Instances);
            for (int32 M=0;M<8;++M) Check(Checks,S,Members[M],F.*Access[M]);
        }
        else
        {
            Detail=FString::Printf(TEXT(",%s,,,,"),*IVal(C.V23.Species.IsValidIndex(S),C.V23.Species.IsValidIndex(S) ? C.V23.Species[S].TargetCount : 0));
            if (C.V23.Species.IsValidIndex(S))
            {
                const auto& F=C.V23.Species[S];
                Check(Checks,S,TEXT("v23_Coverage"),F.Coverage); Check(Checks,S,TEXT("v23_PatchArea"),F.PatchArea); Check(Checks,S,TEXT("v23_Roughness"),F.Roughness);
                Check(Checks,S,TEXT("v23_Fractal"),F.Fractal); Check(Checks,S,TEXT("v23_Classification"),F.Classification); Check(Checks,S,TEXT("v23_Threshold"),F.Threshold);
                Check(Checks,S,TEXT("v23_KernelCoverage"),F.KernelCoverage); Check(Checks,S,TEXT("v23_KernelInfluence"),F.KernelInfluence); Check(Checks,S,TEXT("v23_Eligible"),F.Eligible);
                for (int32 K=0;K<8;++K) Check(Checks,S,FString::Printf(TEXT("v23_Factor_%d"),K),F.Factors[K]);
            }
        }
        const int32 Accepted=C.Points.IsValidIndex(S) ? C.Points[S].Num() : 0;
        const FString Attempts=New ? FString::FromInt(V.Fields[S].Attempts) : FString();
        const FString ParentAttempts=Parents && L<2 ? FString::FromInt(V.Fields[S].ParentAttempts) : FString();
        const FString ParentRejects=Parents && L<2 ? FString::FromInt(V.Fields[S].ParentLandRejected) : FString();
        const FString HabitatRejects=New ? FString::FromInt(V.Fields[S].HabitatRejected) : FString();
        Species.Row(FString::Printf(TEXT("%d,%s,%s,%d,%s,%d,%d,%d,%s,%s,%s,%s"),S,*Quoted(Name),LayerLabels24[L],Records[S],*Detail,WaterHits[S],Accepted,Accepted-Records[S],*Attempts,*ParentAttempts,*ParentRejects,*HabitatRejects));
        Check(Checks,S,TEXT("projected_mask"),G.Species[S]);
    }
    Check(Checks,-1,TEXT("projection_domain"),G.Surface); Check(Checks,-1,TEXT("projected_total"),G.Total); Check(Checks,-1,TEXT("projected_layers"),G.Layers);
    if (New) { Check(Checks,-1,TEXT("sim_land"),V.Land); Check(Checks,-1,TEXT("shade"),V.Shade); }
    for (int32 J=0;CA && J<V.Frames.Num();++J) Check(Checks,-1,FString::Printf(TEXT("frame_%03d"),V.FrameSteps[J]),V.Frames[J]);
    for (int32 J=0;CA && J<V.IterationSeconds.Num();++J) Iter.Row(FString::Printf(TEXT("%d,%s"),J+1,*Num(V.IterationSeconds[J])));
    TArray<int32> Origins; double BareLargest=0.,Multi=0.,Triple=0.,LandArea=0.;
    for (const FScope& Scope:Scopes)
    {
        Origins.Init(0,N); int32 InstanceCount=0;
        for (int32 J=0;J<Instances.Num();++J) if (Scope.Accepts(Instances[J].SpeciesId,OasisV23::Layer(Profiles[Instances[J].SpeciesId])))
        { ++InstanceCount; if (Pixels[J]>=0) ++Origins[Pixels[J]]; }
        const bool Total=Scope.S<0 && Scope.L==3;
        const bool HasB=CA && (Scope.S>=0 ? IsGroundCA(Profiles[Scope.S],V24Settings) : Scope.L>=2);
        FBin Bins[12];
        for (int32 I=0;I<N;++I) if (G.Surface[I]==OasisVegetationCoverage::Land)
        {
            const double A=G.AreaCm2(I)/10000.; const int32 J=D.Sim[I]; const bool Hit=Scope.IsCovered(G,I);
            float B=0.f;
            if (HasB && J>=0) B=Scope.S>=0 ? V.Fields[Scope.S].B[J] : V.Frames.Last()[J];
            Bins[0].Add(A,Hit,Origins[I],B); Bins[D.Habitat[I]].Add(A,Hit,Origins[I],B); Bins[D.Band[I]].Add(A,Hit,Origins[I],B);
            if (Total) { LandArea+=A; const int32 Bits=G.Layers[I]; if (Bits & (Bits-1)) Multi+=A; if (Bits==7) Triple+=A; }
        }
        Bins[0].Instances=InstanceCount;
        for (int32 H=0;H<12;++H)
        {
            const auto& B=Bins[H];
            Coverage.Row(Scope.Prefix+FString::Printf(TEXT(",%s,%s,%d,%s,%d,%d,%s,%s,%s,%s"),H==0 ? TEXT("all") : H<7 ? TEXT("habitat") : TEXT("distance"),Zones[H],B.Land,*Num(B.Area),B.Instances,B.Origins,*Div(B.Origins,B.Land),*Num(B.Covered),*Div(B.Covered,B.Area),HasB ? *Div(B.Biomass,B.Area) : TEXT("")));
        }
        PatchRow(Patches,Scope,G,Origins,false);
        if (Total) BareLargest=PatchRow(Patches,FScope(-1,3,TEXT("Bare"),true),G,Origins,true);
    }
    Config.Key(TEXT("schema"),TEXT("OasisEcologyV24.1")); Config.Key(TEXT("map"),MapName); Config.Key(TEXT("mode"),Modes[int32(V24Settings.Mode)]); Config.Key(TEXT("seed"),FString::FromInt(Seed));
    Config.Key(TEXT("projection_requested_cm"),Num(V23Settings.CoverageGridResolution)); Config.Key(TEXT("projection_effective_cm"),Num(G.CellSize)); Config.Key(TEXT("projection_width"),Num(G.Width)); Config.Key(TEXT("projection_height"),Num(G.Height));
    Config.Key(TEXT("projection_origin_x_cm"),Num(G.Min.X)); Config.Key(TEXT("projection_origin_y_cm"),Num(G.Min.Y)); Config.Key(TEXT("extent_x_cm"),Num(G.Extent.X)); Config.Key(TEXT("extent_y_cm"),Num(G.Extent.Y));
    Config.Key(TEXT("sample_spacing_cm"),Num(C.BuiltSampleSpacing)); Config.Key(TEXT("max_terrain_cells"),Num(C.BuiltMaxTerrainCells));
    Config.Key(TEXT("sim_effective_cm"),New ? Num(V.Step) : FString()); Config.Key(TEXT("sim_width"),New ? Num(V.W) : FString()); Config.Key(TEXT("sim_height"),New ? Num(V.H) : FString());
    Config.Key(TEXT("sim_origin_x_cm"),New ? Num(V.Origin.X) : FString()); Config.Key(TEXT("sim_origin_y_cm"),New ? Num(V.Origin.Y) : FString());
    Config.Key(TEXT("footprints"),New ? TEXT("HISM XY ellipse: r=profile.V23.ProjectionRadius, a=r*abs(scale_x), b=r*abs(scale_y)*CrownAspect, major axis rotated by recorded yaw; enabled layer union") : TEXT("Legacy HISM disk: r=profile.V23.ProjectionRadius*max(abs(scale_x),abs(scale_y)); enabled layer union"));
    Config.Key(TEXT("coverage"),TEXT("Raster pixel-centre HISM footprint union / exact valid dry land area; clipped edge pixels. Occupancy=unique land origin pixels / count of land pixels. All/instances includes off-domain origins; spatial regions omit them. CA_cover=land-area mean of continuous B (ground union 1-product(1-Bs)); projection land outside CA land contributes zero. Never mixed with HISM FVC."));
    Config.Key(TEXT("patches"),TEXT("4-connected projected pixels; small <25 m2, medium [25,250), large >=250. Largest_fraction=largest area / all area of that mask; bare=land minus projected union. Inside density=matching real origins in mask / mask area."));
    Config.Key(TEXT("woody_clusters"),TEXT("Actual parents and final offspring indexed by species and cluster ID; -1 is an outlier. Offspring density=count / actual offspring XY convex-hull area in m2 (blank for degenerate groups). Set of offspring, not the union of crown footprints."));
    Config.Key(TEXT("regions"),TEXT("Nearest terrain sample to independent projection pixel center gives primary habitat and physical shore distance. Bins in metres [0,10),[10,30),[30,60),[60,+inf); NoWater=unavailable."));
    Config.Key(TEXT("legend"),TEXT("North=+Y. Black=invalid, #102948=water, #555555=not available, #29221d=bare. Canopy #51b968; shrub #e79f4a; ground #6fc7e3; total union #dae56b. WoodyClusters: colored actual origins and white plus=parent. Fields: linear-light #2d2241..#fcd256. S/K/Seed/B on [0,1]; interaction fields use measured positive max (raw max in FieldSummary); aggregate uses max across available species. CA_Evolution chronological L-R,top-bottom; all frames on same [0,1] scale."));
    Config.Key(TEXT("ca_terms"),TEXT("Last-step Propagation is short-range colonization plus dispersal immigration, excluding local individual growth; Mortality is actual biomass loss; F=short-range facilitation, R=long-range competition; frame_000 and subsequent frame_NNN CRCs refer to raw float32 union biomass, not colorized images."));
    Config.Key(TEXT("counters"),TEXT("Truncated is budget-limited target, not candidate rejection. Attempts=pre_surface_points+land_rejected+spacing_rejected+habitat_rejected. Parent attempts are tracked separately. GroundPatches is 8-neighbor placement-domain patch count, unlike 4-neighbor final projection patches. Blank indicates not applicable/undefined."));
    Config.Key(TEXT("memory"),TEXT("process_peak_physical_bytes is process peak working set read at diagnostic entry (not incremental algorithm memory or a sum of arrays)"));
    Config.Object(TEXT("v23_settings"),V23Settings); Config.Object(TEXT("v24_settings"),V24Settings); Config.Object(TEXT("environment"),C.BuiltEnvironmentSettings); Config.Object(TEXT("habitat"),C.BuiltHabitatSettings); Config.Object(TEXT("influence"),C.BuiltInfluenceSettings); Config.Object(TEXT("cluster"),C.BuiltClusterSettings);
    for (int32 S=0;S<NS;++S) Config.Object(FString::Printf(TEXT("species_%d_profile"),S),Profiles[S]);
    for (int32 I=0;I<C.Environment.WaterShapes.Num();++I)
    {
        const auto& Shape=C.Environment.WaterShapes[I]; const FString Key=FString::Printf(TEXT("water_shape_%d"),I);
        Config.Key(*Key,FString::Printf(TEXT("type=%d;radius_cm=%.9g;closed=%d;seasonal=%d"),Shape.Type,Shape.Radius,int32(Shape.bClosed),int32(Shape.bSeasonal)));
        for (int32 J=0;J<Shape.Points.Num();++J) Config.Key(*(Key+FString::Printf(TEXT("_point_%d"),J)),Shape.Points[J].ToString());
    }
    // The prefix is owned exclusively by this exporter: remove generated dynamic pictures from an older run of this map.
    IFileManager& FM=IFileManager::Get(); TArray<FString> Stale;
    FM.FindFiles(Stale,*FPaths::Combine(Dir,TEXT("CA_Frame_*.png")),true,false);
    TArray<FString> OldSpecies; FM.FindFiles(OldSpecies,*FPaths::Combine(Dir,TEXT("Species_*_*.png")),true,false); Stale.Append(OldSpecies);
    bool Ok=true;
    for (const FString& File:Stale) Ok=FM.Delete(*FPaths::Combine(Dir,File),false,false,true) && Ok;
    Ok=FieldImages(Dir,C,V24Settings,G,FieldStats,Config) && Ok;
    Ok=ProjectionImages(Dir,C,G,Instances,Pixels,Parents) && Ok;
    Metrics.Key(TEXT("generation_seconds"),Num(LastGenerationSeconds)); Metrics.Key(TEXT("environment_seconds"),Num(C.EnvironmentSeconds));
    Metrics.Key(TEXT("field_seconds"),New ? Num(V.FieldSeconds) : FString()); Metrics.Key(TEXT("ca_seconds"),CA ? Num(V.CASeconds) : FString());
    Metrics.Key(TEXT("woody_seconds"),New ? Num(V.WoodySeconds) : FString()); Metrics.Key(TEXT("placement_seconds"),New ? Num(V.PlacementSeconds) : FString());
    Metrics.Key(TEXT("hism_seconds"),Num(C.HISMSeconds)); Metrics.Key(TEXT("surface_filter_seconds"),Num(C.FilterSeconds));
    Metrics.Key(TEXT("projection_seconds"),Num(ProjectionSeconds)); Metrics.Key(TEXT("diagnostics_seconds"),Num(FPlatformTime::Seconds()-Start));
    Metrics.Key(TEXT("iterations"),CA ? Num(V.Iterations) : FString()); Metrics.Key(TEXT("converged"),CA ? Num(int32(V.bConverged)) : FString());
    Metrics.Key(TEXT("process_peak_physical_bytes"),FString::Printf(TEXT("%llu"),static_cast<unsigned long long>(PeakAtEntry)));
    Metrics.Key(TEXT("centers"),Parents ? Num(CenterCount) : FString()); Metrics.Key(TEXT("truncated"),New ? Num(Truncated) : FString());
    Metrics.Key(TEXT("multilayer_land_fraction"),Div(Multi,LandArea)); Metrics.Key(TEXT("triple_layer_land_fraction"),Div(Triple,LandArea)); Metrics.Key(TEXT("bare_largest_fraction"),Num(BareLargest));
    Metrics.Key(TEXT("permanent_water_hits"),Num(AllWater)); Metrics.Key(TEXT("disallowed_water_hits"),Num(DisallowedWater)); Metrics.Key(TEXT("origin_outside_land"),Num(Outside));
    Metrics.Key(TEXT("hism_instances"),Num(Instances.Num())); Metrics.Key(TEXT("hism_components"),Num(GeneratedComponents.Num()));
    FCsv* Files[]={&Coverage,&Patches,&Species,&Raw,&Metrics,&Config,&Checks,&FieldStats,&Clusters,&Iter};
    for (FCsv* File:Files) Ok=File->Finish() && Ok;
    Report(FString::Printf(TEXT("V2.4 diagnostics %s: %s"),Ok ? TEXT("exported") : TEXT("failed writing files"),*Dir)); return Ok;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
namespace OasisV24FusionTests
{
    constexpr uint32 Flags=EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::EngineFilter;
    struct FFixture
    {
        FOasisTerrainData T; FOasisEnvironmentField E; TArray<FOasisSpeciesProfile> P; FOasisV23Settings Settings;
        TArray<FOasisInstanceData> I; OasisVegetationCoverage::FGrid G;
        FFixture()
        {
            T.Width=T.Height=10; T.CellSize=100.f; T.ValidMask.Init(1,100); T.WaterMask.Init(0,100);
            P.SetNum(3); Settings.CoverageGridResolution=100.f;
            for (int32 L=0;L<3;++L) { P[L].V23.PlantLayer=EOasisV23Layer(L); P[L].V23.ProjectionRadius=210.f; P[L].V24.CrownAspect=.25f; }
        }
        void Add(int32 S,int32 X=4,int32 Y=4,float Yaw=0.f)
        {
            FOasisInstanceData Pt; Pt.SpeciesId=S; Pt.Location=FVector((X+.5f)*100.f,(Y+.5f)*100.f,0.f); Pt.Rotation.Yaw=Yaw; I.Add(Pt);
        }
        bool Run()
        {
            const TArray<FOasisInstanceData> Empty;
            if (!OasisVegetationCoverage::Build(T,E,P,Settings,Empty,G)) return false;
            OasisV24Diagnostics::Ellipses(G,P,Settings,I); return true;
        }
        bool Verify(FAutomationTestBase& Test,const TCHAR* Message) { const bool Ok=Run(); Test.TestTrue(Message,Ok); return Ok; }
        int32 J(int32 X,int32 Y) const { return Y*G.Width+X; }
    };
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24EllipseYawTest,"OasisEcology.V24.Fusion.EllipseYaw",OasisV24FusionTests::Flags)
bool FOasisV24EllipseYawTest::RunTest(const FString&)
{
    OasisV24FusionTests::FFixture F; F.Add(0);
    if (!F.Verify(*this,TEXT("build horizontal ellipse"))) return false;
    TestTrue(TEXT("major reaches two cells east; minor does not reach one north"),F.G.Total[F.J(6,4)] && !F.G.Total[F.J(4,5)]);
    F.I[0].Rotation.Yaw=90.f; if (!F.Verify(*this,TEXT("rebuild rotated ellipse"))) return false;
    TestTrue(TEXT("yaw rotates footprint onto positive world Y"),F.G.Total[F.J(4,6)] && !F.G.Total[F.J(5,4)]);
    F.I[0].Scale.X=.3f; if (!F.Verify(*this,TEXT("rebuild scaled ellipse"))) return false;
    TestFalse(TEXT("radius respects actual major-axis scale"),bool(F.G.Total[F.J(4,5)])); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24CanopyUnionTest,"OasisEcology.V24.Fusion.OverlappingCrowns",OasisV24FusionTests::Flags)
bool FOasisV24CanopyUnionTest::RunTest(const FString&)
{
    OasisV24FusionTests::FFixture F; F.Add(0); if (!F.Verify(*this,TEXT("single crown"))) return false;
    const TArray<uint8> Original=F.G.Total; F.Add(0); if (!F.Verify(*this,TEXT("two coincident crowns"))) return false;
    TestTrue(TEXT("duplicate crown never counts twice"),Original==F.G.Total);
    F.Add(0,6,4); if (!F.Verify(*this,TEXT("partly overlapping crown"))) return false;
    int32 Count=0; for (uint8 B:F.G.Total) Count+=B;
    TestEqual(TEXT("five plus five pixel crowns share three pixels"),Count,7); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24LayerCoexistTest,"OasisEcology.V24.Fusion.LayerCoexistence",OasisV24FusionTests::Flags)
bool FOasisV24LayerCoexistTest::RunTest(const FString&)
{
    OasisV24FusionTests::FFixture F; F.Add(0); F.Add(1); F.Add(2); if (!F.Verify(*this,TEXT("build three co-located species"))) return false;
    const int32 C=F.J(4,4); TestEqual(TEXT("distinct layer bits all survive"),int32(F.G.Layers[C]),7);
    TestTrue(TEXT("one union, all three species"),F.G.Total[C]==1 && F.G.Species[0][C] && F.G.Species[1][C] && F.G.Species[2][C]);
    F.Settings.bEnableShrubCoverage=false; if (!F.Verify(*this,TEXT("build with shrub projection disabled"))) return false;
    TestTrue(TEXT("ground survives when upper layer switch changes"),F.G.Layers[C]==5 && !F.G.Species[1][C] && F.G.Species[2][C]); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24LandUnionTest,"OasisEcology.V24.Fusion.ValidLandWaterAndEdgeArea",OasisV24FusionTests::Flags)
bool FOasisV24LandUnionTest::RunTest(const FString&)
{
    OasisV24FusionTests::FFixture F; F.Settings.CoverageGridResolution=200.f;
    F.T.ValidMask[1*10+1]=0; F.T.WaterMask[1*10+3]=1; F.P[0].V23.ProjectionRadius=4000.f; F.P[0].V24.CrownAspect=1.f; F.Add(0);
    if (!F.Verify(*this,TEXT("build grid with clipped edge, hole and lake"))) return false;
    TestEqual(TEXT("invalid pixel is excluded"),int32(F.G.Surface[0]),int32(OasisVegetationCoverage::Invalid));
    TestEqual(TEXT("permanent water pixel is excluded"),int32(F.G.Surface[1]),int32(OasisVegetationCoverage::Water));
    double Land=0.,Projected=0.; for (int32 J=0;J<F.G.Surface.Num();++J)
    {
        if (F.G.Surface[J]==OasisVegetationCoverage::Land) Land+=F.G.AreaCm2(J)/10000.;
        if (F.G.Total[J]) Projected+=F.G.AreaCm2(J)/10000.;
    }
    TestTrue(TEXT("valid domain=9m*9m minus two full 2m squares"),FMath::Abs(Land-73.)<.0001);
    TestTrue(TEXT("union covers only valid land with correct clipped-edge areas"),FMath::Abs(Land-Projected)<.0001 && !F.G.Total[0] && !F.G.Total[1]); return true;
}
#endif

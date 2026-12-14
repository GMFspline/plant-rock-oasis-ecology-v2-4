#include "OasisV24SamplingPrivate.h"

namespace OasisV24Trees
{
    using namespace OasisV24Sampling;

    // Knuth for small intensity; transformed rejection (PTRS) for large intensities, without O(lambda) work.
    int32 Poisson(double Mean, FRandomStream& R)
    {
        if (!(Mean>0.)) return 0;
        if (Mean>=double(MAX_int32)) return MAX_int32;
        const auto Uniform=[&](){return (double(R.GetUnsignedInt())+.5)/4294967296.;};
        if (Mean<12.)
        {
            double P=1.; const double T=std::exp(-Mean); int32 N=0;
            do { P*=Uniform(); ++N; } while (P>T); return N-1;
        }
        const double Root=std::sqrt(Mean), B=.931+2.53*Root, A=-.059+.02483*B;
        const double Alpha=1.1239+1.1328/(B-3.4), VR=.9277-3.6224/(B-2.);
        for (int32 Attempt=0; Attempt<128; ++Attempt)
        {
            const double U=Uniform()-.5, V=Uniform(), US=.5-std::abs(U);
            const double K=std::floor((2.*A/US+B)*U+Mean+.43);
            if (K<0.) continue;
            if (US>=.07 && V<=VR) return Count(K);
            if (US<.013 && V>US) continue;
            if (std::log(V*Alpha/(A/(US*US)+B))<=-Mean+K*std::log(Mean)-std::lgamma(K+1.)) return Count(K);
        }
        return Count(Mean+.5); // Bounded fallback for a pathological random stream.
    }

    float Signal(const TArray<float>& Map, int32 I, float Default=.5f)
    { return Map.IsValidIndex(I)?Bounded(Map[I],0.f,1.f,Default):Default; }

    FVector2D Corridor(const FOasisEcologyCache& C, int32 I, FVector2D Pos)
    {
        const FOasisTerrainData& T=C.Terrain; FVector2D Axis=FVector2D::ZeroVector;
        // A lake or point spring has a shore tangent too; it is NOT by itself a linear corridor.
        // Use the terrain's nearest shore distance to cheaply exclude distant channels via their bounding boxes.
        const float Nearest=C.Environment.WaterDistance.IsValidIndex(I)?C.Environment.WaterDistance[I]:-1.f;
        float Best=Nearest+1.5f*T.CellSize;
        for (const auto& Shape:C.Environment.WaterShapes)
        {
            if (Nearest<0.f || Shape.bClosed || Shape.Points.Num()<2
                || (Shape.Type!=uint8(EOasisWaterType::River) && Shape.Type!=uint8(EOasisWaterType::Canal))) continue;
            if (Pos.X<Shape.Bounds.Min.X-Best || Pos.X>Shape.Bounds.Max.X+Best || Pos.Y<Shape.Bounds.Min.Y-Best || Pos.Y>Shape.Bounds.Max.Y+Best) continue;
            const auto Shore=Shape.Query(Pos);
            if (Shore.Distance<=Best) { Best=Shore.Distance; Axis=Shore.Tangent.GetSafeNormal(); }
        }
        if (T.FlowDirection.IsValidIndex(I) && T.ValidMask.IsValidIndex(T.FlowDirection[I]) && T.FlowAccumulationMap.IsValidIndex(I) && T.FlowAccumulationMap[I]>=8.f)
        {
            FVector2D Flow=(T.Position(T.FlowDirection[I])-T.Position(I)).GetSafeNormal();
            if (FVector2D::DotProduct(Axis,Flow)<0.f) Flow=-Flow;
            Axis=(Axis+.5f*Flow).GetSafeNormal();
        }
        return Axis.ContainsNaN() ? FVector2D::ZeroVector : Axis;
    }

    FVector2D Child(const FVector2D& Parent, const FVector2D& Dir, float Along, float Across, FRandomStream& R)
    {
        const float Radius=FMath::Sqrt(-2.f*FMath::Loge(FMath::Max(1.e-7f,1.f-R.FRand())));
        float Sin,Cos; FMath::SinCos(&Sin,&Cos,R.FRandRange(-PI,PI));
        if (Dir.IsNearlyZero()) return Parent+FVector2D(Cos,Sin)*(FMath::Sqrt(Along*Across)*Radius); // area-preserving isotropic fallback
        return Parent+Dir*(Along*Radius*Cos)+FVector2D(-Dir.Y,Dir.X)*(Across*Radius*Sin);
    }

    void Thomas(FScatter& Scatter, const FCells& IndividualCells, FRandomStream& R, int32 CapCount)
    {
        const FOasisEcologyCache& C=Scatter.C; const FOasisV24Result& V=Scatter.V; FOasisV24Field& F=Scatter.F;
        const auto& Tree=Scatter.P.V24;
        FCells ParentCells(C.Terrain);
        ParentCells.Build(V,[&](int32 I)
        {
            const int32 J=V.TerrainIndex.IsValidIndex(I)?V.TerrainIndex[I]:INDEX_NONE;
            const float G=Signal(C.Habitat.Groundwater,J,Signal(C.Environment.GroundwaterPotential,J));
            const float CorridorScore=Signal(C.Influence.Connectivity,J,Signal(C.Influence.LocalWaterInfluence,J));
            return F.K[I]*(.35f+.35f*G+.30f*CorridorScore);
        });
        const float Outliers=Bounded(Tree.OutlierFraction,0.f,1.f);
        const double ParentsPerHa=Bounded(Tree.ParentsPerHa,0.f,1000000.f), IndividualsPerHa=Bounded(Tree.IndividualsPerHa,0.f,1000000.f);
        const double BaseMean=Bounded(Tree.OffspringMean,0.f,1000000.f);
        // OffspringMean is stand fecundity; potential individual intensity supplies a second, density-limited
        // estimate of recruitment per parent. A geometric mean keeps both knobs effective and either zero disables recruits.
        const double Mean=ParentsPerHa>0.?std::sqrt(BaseMean*IndividualsPerHa/ParentsPerHa):0.;
        const int32 Draw=(Outliers<1.f && Mean>0.)?Poisson(ParentCells.Mass*ParentsPerHa/1.e8,R):0;
        // Under extreme settings, thin parent support uniformly before materializing it; keep uncapped abundance in Target.
        const int32 ParentBudget=FMath::Min(Draw,100000); TArray<FVector2D> Directions;
        for (int32 N=0; N<ParentBudget; ++N)
        {
            ++F.ParentAttempts;
            FVector2D Pos; int32 I;
            if (ParentCells.Sample(V,R,Pos)==INDEX_NONE || !LandAt(C,V,Scatter.P,Pos,I) || !(F.K[I]>0.f)) { ++F.ParentLandRejected; continue; }
            F.Centers.Add(Pos); Directions.Add(Corridor(C,C.Terrain.NearestIndex(Pos),Pos));
        }
        // Conditional on n parents, independent Poisson offspring per parent == Poisson(n*mu) labelled uniformly.
        const double RepresentedParents=ParentBudget>0 ? double(F.Centers.Num())*Draw/ParentBudget : 0.;
        int32 Children=Poisson(RepresentedParents*Mean*(1.-Outliers),R);
        int32 Solo=Poisson(IndividualCells.Mass*IndividualsPerHa*Outliers/1.e8,R);
        F.Target=Count(double(Children)+Solo);
        const int32 Goal=FMath::Min(F.Target,CapCount); F.Truncated=F.Target-Goal;
        const float Along=Bounded(Tree.AlongCm,1.f,1000000.f,700.f), Across=Bounded(Tree.AcrossCm,1.f,1000000.f,440.f);
        const int32 AttemptBudget=LimitAttempts(Goal); int32 Attempts=0;
        for (int32 Slot=0; Slot<Goal && Attempts<AttemptBudget; ++Slot)
        {
            // Draw a random subset of the original population if capped: no parent traversal / geographic bias.
            const bool IsSolo=Children==0 || (Solo>0 && double(R.FRand())*(double(Children)+Solo)<Solo);
            const int32 Group=IsSolo ? INDEX_NONE : R.RandRange(0,F.Centers.Num()-1);
            if (IsSolo) --Solo; else --Children;
            for (int32 Try=0; Try<16 && Attempts<AttemptBudget; ++Try)
            {
                ++Attempts; FVector2D Pos;
                if (IsSolo) { if (IndividualCells.Sample(V,R,Pos)==INDEX_NONE) break; }
                else Pos=Child(F.Centers[Group],Directions[Group],Along,Across,R);
                bool HabitatLoss=false;
                if (Scatter.Add(Pos,Group,F.K,0.f,R,true,!IsSolo,&HabitatLoss) || HabitatLoss) break; // thinned recruits are not resampled

            }
        }
    }

    // Scan-convert each rotated ellipse as horizontal runs. Difference-array cost is linear in its diameter,
    // not area; transpose tall/slender grids so even huge overridden crowns span <=sqrt(MaxCells) scanlines.
    void Shade(const FOasisSpeciesProfile& P, const TArray<FOasisSamplePoint>& Points, FOasisV24Result& V)
    {
        if (!Points.Num()) return;
        const bool Flip=V.H>V.W; const int32 W=Flip?V.H:V.W, H=Flip?V.W:V.H;
        TArray<int32> D; D.Init(0,V.Land.Num());
        const double Base=Bounded(P.V23.ProjectionRadius,0.f,10000.f), Aspect=Bounded(P.V24.CrownAspect,.1f,1.f,.84f);
        if (!(Base>0.)) return;
        for (const FOasisSamplePoint& A : Points)
        {
            const double Major=Base*A.V24Scale.X/V.Step, Minor=Base*A.V24Scale.Y*Aspect/V.Step;
            if (!(Major>0. && Minor>0.)) continue;
            const FVector2D G=(A.Position-V.Origin)/V.Step;
            const double X=(Flip?G.Y:G.X)-.5, Y=(Flip?G.X:G.Y)-.5;
            double Cos=std::cos(double(A.V24Yaw)), Sin=std::sin(double(A.V24Yaw)); if (Flip) Swap(Cos,Sin);
            const double InvA=1./(Major*Major), InvB=1./(Minor*Minor);
            const double XX=Cos*Cos*InvA+Sin*Sin*InvB, XY=Cos*Sin*(InvA-InvB), Det=InvA*InvB;
            const double Reach=std::sqrt(XX/Det);
            const int32 Y0=int32(std::ceil(FMath::Clamp<double>(Y-Reach,0.,H))), Y1=int32(std::floor(FMath::Clamp<double>(Y+Reach,-1.,H-1.)));
            for (int32 J=Y0; J<=Y1; ++J)
            {
                const double DY=J-Y, Discriminant=XX-Det*DY*DY;
                if (Discriminant<0.) continue;
                const double Center=X-XY*DY/XX, Half=std::sqrt(Discriminant)/XX;
                const int32 L=int32(std::ceil(FMath::Clamp<double>(Center-Half,0.,W))), U=int32(std::floor(FMath::Clamp<double>(Center+Half,-1.,W-1.)));
                if (L>U) continue;
                ++D[J*W+L]; if (U+1<W) --D[J*W+U+1];
            }
        }
        const float Transmission=1.f-Bounded(P.V24.CrownOpacity,0.f,1.f,.6f);
        for (int32 Y=0; Y<H; ++Y)
        {
            int32 Overlap=0;
            for (int32 X=0; X<W; ++X)
            {
                Overlap+=D[Y*W+X]; const int32 I=Flip?X*V.W+Y:Y*V.W+X;
                if (Overlap>0 && V.Land[I]) V.Shade[I]=1.f-(1.f-V.Shade[I])*FMath::Pow(Transmission,float(FMath::Min(Overlap,32)));
            }
        }
    }
}

void OasisV24::Woody(FOasisEcologyCache& C, const TArray<FOasisSpeciesProfile>& P,
    const FOasisV24Settings& Settings, int32 Seed, FOasisV24Result& V)
{
    using namespace OasisV24Sampling;
    const double Start=FPlatformTime::Seconds();
    if (Settings.Mode==EOasisV24Mode::Disabled || !Ready(C,V)) return;
    C.Points.SetNum(P.Num()); V.Shade.Init(0.f,V.Land.Num());
    const bool Clustered=Settings.Mode==EOasisV24Mode::Woody || Settings.Mode==EOasisV24Mode::Full;
    for (int32 S=0; S<P.Num() && S<V.Fields.Num(); ++S)
    {
        const FName Name=P[S].SpeciesName;
        if (Name!=TEXT("DatePalm") && Name!=TEXT("Tamarisk")) continue;
        TArray<FOasisSamplePoint>& Out=C.Points[S]; Out.Reset();
        FOasisV24Field& F=V.Fields[S]; Reset(F);
        if (Settings.bGrassOnly || F.K.Num()!=V.Land.Num()) continue;
        FCells Cells(C.Terrain); Cells.Build(V,[&](int32 I){return F.K[I];});
        FScatter Scatter(C,V,P[S],F,Out);
        FRandomStream R(int32(OasisDistribution::Private::SpeciesSeed(Seed,Name,0xc2c687d3u)));
        if (Clustered) OasisV24Trees::Thomas(Scatter,Cells,R,Cap(Settings));
        else
        {
            F.Target=Count(Cells.Mass*Bounded(P[S].V24.IndividualsPerHa,0.f,1000000.f)/1.e8+R.FRand());
            ScatterWeighted(Scatter,Cells,F.K,0.f,nullptr,R,Cap(Settings),true);
        }
        OasisV24Trees::Shade(P[S],Out,V);
    }
    V.WoodySeconds=FPlatformTime::Seconds()-Start;
}

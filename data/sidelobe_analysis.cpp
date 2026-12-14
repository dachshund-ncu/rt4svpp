#include "sidelobe_analysis.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace sidelobe {
namespace {
using Vector = std::array<double,3>;
Vector direction(Direction d)
{
    const double ra=d.raDeg*radians, dec=d.decDeg*radians;
    const double cosDec=std::abs(d.decDeg)==90.?0.:std::cos(dec);
    return {cosDec*std::cos(ra),cosDec*std::sin(ra),std::sin(dec)};
}
double bessel0(double x)
{
#ifdef _WIN32
    return ::_j0(x);
#else
    return ::j0(x);
#endif
}
double bessel1(double x)
{
#ifdef _WIN32
    return ::_j1(x);
#else
    return ::j1(x);
#endif
}
template<class Function> double root(double lo,double hi,Function f)
{
    if(f(lo)==0.)return lo;
    const bool sign=std::signbit(f(lo));
    for(int i=0;i<52;++i) {
        const double mid=lo+(hi-lo)*.5;
        if(std::signbit(f(mid))==sign)lo=mid;
        else hi=mid;
    }
    return lo+(hi-lo)*.5;
}
const std::vector<Lobe>& gaussLegendre()
{
    static const auto nodes=[]{
        constexpr int count=48;
        std::vector<Lobe> result;
        result.reserve(count);
        for(int i=0;i<count/2;++i){
            double x=std::cos(pi*(i+.75)/(count+.5)), derivative=0.;
            for(int step=0;step<12;++step){
                double a=1., b=x;
                for(int n=2;n<=count;++n){
                    const double next=((2.*n-1.)*x*b-(n-1.)*a)/n;
                    a=b;
                    b=next;
                }
                derivative=count*(a-x*b)/(1.-x*x);
                const double change=b/derivative;
                x-=change;
                if(std::abs(change)<2.e-16)break;
            }
            const double weight=2./((1.-x*x)*derivative*derivative);
            result.push_back({-x,weight});
            result.push_back({ x,weight});
        }
        return result;
    }();
    return nodes;
}
}

const std::vector<Transition>& transitions()
{
    // MaserDB observational CSV codes.
    static const std::vector<Transition> list{
        {"ch3oh-6668", "CH3OH 6.7 GHz", "5(-1)->6(0)_A+",6668.5192},
        {"ch3oh-12178","CH3OH 12.2 GHz","2(0)->3(-1)_E",12178.597},
        {"h2o-22235",  "H2O 22 GHz",    "6(16)->5(23)",22235.08}
    };
    return list;
}
const Transition* transitionAt(double rest)
{
    for(const auto& item:transitions())if(std::abs(rest-item.restMHz)<=.05)return &item;
    return nullptr;
}

bool Direction::valid() const
{
    return std::isfinite(raDeg) && std::isfinite(decDeg) && raDeg>=0. && raDeg<=360. && std::abs(decDeg)<=90.;
}

std::optional<Geometry> geometry(Direction center,Direction source)
{
    if(!center.valid() || !source.valid() || center.frame==Frame::Unknown || center.frame!=source.frame)return {};
    const double dra=std::remainder(source.raDeg-center.raDeg,360.)*radians;
    const double ddec=(source.decDeg-center.decDeg)*radians;
    const double dec=center.decDeg*radians, dec2=source.decDeg*radians;
    const double cos1=std::abs(center.decDeg)==90.?0.:std::cos(dec);
    const double cos2=std::abs(source.decDeg)==90.?0.:std::cos(dec2);
    const double half=std::sin(dra*.5);
    const double east=cos2*std::sin(dra);
    const double north=std::sin(ddec)+2.*std::sin(dec)*cos2*half*half;
    const double dot=std::cos(ddec)-2.*cos1*cos2*half*half;
    const double separation=std::atan2(std::hypot(east,north),dot);
    Geometry result{separation,{}};
    // At a pole the conventional local north is undefined.
    if(separation>0. && separation<pi && cos1>0.) {
        const double pa=std::atan2(east,north);
        result.positionAngle=pa<0.?pa+2.*pi:pa;
    }
    return result;
}

Direction offset(Direction center,double radius,double positionAngle)
{
    const auto unit=direction(center);
    const double ra=center.raDeg*radians,dec=center.decDeg*radians;
    const Vector east{-std::sin(ra),std::cos(ra),0.};
    const Vector north{-std::sin(dec)*std::cos(ra),-std::sin(dec)*std::sin(ra),std::cos(dec)};
    Vector out{};
    for(int i=0;i<3;++i)
        out[i]=std::cos(radius)*unit[i]+std::sin(radius)*(std::cos(positionAngle)*north[i]+std::sin(positionAngle)*east[i]);
    const double longitude=std::atan2(out[1],out[0])/radians;
    return {longitude<0.?longitude+360.:longitude,std::atan2(out[2],std::hypot(out[0],out[1]))/radians,center.frame};
}

Beam::Beam(BeamParameters parameters,double frequencyMHz)
    : parameters_(parameters),factor_(pi*parameters.diameterM*frequencyMHz*1.e6/speedOfLight)
{
    const auto e=parameters.obstructionRatio, b=parameters.taper;
    if(!(parameters.diameterM>0.) || !(frequencyMHz>0.) || !std::isfinite(factor_) || factor_<=0. || !(e>=0. && e<1.) || !(b>=0. && b<=1.))
        throw std::invalid_argument("Invalid aperture, central obstruction, illumination or frequency.");
    double normalization=0.;
    for(auto node:gaussLegendre()) {
        const double rho=e+(1.-e)*(node.theta+1.)*.5;
        const double weight=node.power*rho*(1.-b*rho*rho);
        quadrature_.push_back({rho,weight});
        normalization+=weight;
    }
    for(auto& node:quadrature_)node.power/=normalization;
}
double Beam::angle(double x) const {return std::asin(std::min(1.,x/factor_));}
double Beam::maxAngle() const {return angle(40.);}
double Beam::field(double x) const
{
    if(x==0.)return 1.;
    double result=0.;
    for(const auto& node:quadrature_)result+=node.power*bessel0(x*node.theta);
    return result;
}
double Beam::handbookField(double x) const
{
    if(x==0.)return 1.;
    const double e=parameters_.obstructionRatio, b=parameters_.taper;
    const auto term=[&](double value){
        if(value==0.)return 0.;
        const double j1=bessel1(value);
        const double j3=std::abs(value)<.1
            ? value*value*value/48.*(1.-value*value/16.+value*value*value*value/640.)
            : (8./(value*value)-1.)*j1-4./value*bessel0(value);
        return (1.-.5*b)*j1+.5*b*j3;
    };
    return 2.*(term(x)-e*term(e*x))/(x*(1.-e*e)*(1.-.5*b));
}
std::optional<double> Beam::power(double theta) const
{
    if(!(theta>=0. && theta<=maxAngle()))return {};
    const auto amplitude=field(factor_*std::sin(theta));
    return amplitude*amplitude;
}
double Beam::derivative(double x) const
{
    double result=0.;
    for(const auto& node:quadrature_)result-=node.power*node.theta*bessel1(x*node.theta);
    return result;
}

Features Beam::features() const
{
    Features output;
    const double limit=std::min(factor_,40.);
    const auto signedField=[&](double x){return field(x);};
    const auto slope=[&](double x){return derivative(x);};
    double previousX=0.,previousField=1.;
    const auto monotoneSegment=[&](double x,double amplitude){
        if(!output.fwhm && amplitude<=std::sqrt(.5))
            output.fwhm=2.*angle(root(previousX,x,[&](double q){return field(q)-std::sqrt(.5);}));
        if(amplitude==0. || std::signbit(amplitude)!=std::signbit(previousField)){
            if(previousField!=0.)output.nulls.push_back(angle(amplitude==0.?x:root(previousX,x,signedField)));
        }
        previousX=x;
        previousField=amplitude;
    };

    // Signed field extrema partition the response into monotone intervals. This
    // also finds closely spaced nulls bracketing a shallow extremum and nonzero
    // power minima when the field turns without changing sign.
    double gridX=0.,previousSlope=-1.;
    for(int i=1;i<=400;++i){
        const double x=limit*i/400.;
        const double nextSlope=slope(x);
        if(gridX>0. && std::signbit(previousSlope)!=std::signbit(nextSlope)){
            const double stationary=root(gridX,x,slope);
            const double amplitude=field(stationary);
            monotoneSegment(stationary,amplitude);
            if(amplitude!=0.){
                const Lobe feature{angle(stationary),amplitude*amplitude};
                auto& extrema=std::signbit(amplitude)==std::signbit(previousSlope)?output.peaks:output.minima;
                extrema.push_back(feature);
            }
        }
        gridX=x;
        previousSlope=nextSlope;
    }
    monotoneSegment(limit,field(limit));
    return output;
}
std::optional<ResponseRange> Beam::pointingRange(double nominal,double radius,const Features& features) const
{
    if(!std::isfinite(nominal) || !std::isfinite(radius) || nominal<0. || radius<0.)return {};
    const double lo=std::max(0.,nominal-radius), hi=nominal+radius;
    const auto a=power(lo),b=power(hi);
    if(!a || !b)return {};
    ResponseRange result{std::min(*a,*b),std::max(*a,*b)};
    for(const auto null:features.nulls)if(null>=lo && null<=hi)result.minimum=0.;
    for(const auto& peak:features.peaks)if(peak.theta>=lo && peak.theta<=hi)
        result.maximum=std::max(result.maximum,peak.power);
    for(const auto& minimum:features.minima)if(minimum.theta>=lo && minimum.theta<=hi)
        result.minimum=std::min(result.minimum,minimum.power);
    return result;
}
double relativeDb(double power)
{
    return power==0.?-std::numeric_limits<double>::infinity():10.*std::log10(power);
}
}

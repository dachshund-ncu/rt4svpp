#include "time_series_analysis.h"
#include "export_table.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <set>
#include <unordered_map>
#include <thread>
#include <stdexcept>

namespace time_series {
namespace {
constexpr double pi = 3.141592653589793238462643383279502884;
constexpr std::size_t maxFrequencies = 200001, maxWork = 250000000;
using Clock = std::chrono::steady_clock;
double ms(Clock::time_point start) { return std::chrono::duration<double,std::milli>(Clock::now()-start).count(); }
void requireInput(const Prepared& p)
{
    if (p.samples.size()<4 || !(p.statistics.baseline>0) || !std::isfinite(p.statistics.baseline))
        throw std::invalid_argument("At least four unique valid MJDs and a finite positive time baseline are required.");
}
void validateFrequency(const Prepared& p,double f)
{
    if (!std::isfinite(f) || f<0 || f*p.statistics.baseline>1e12)
        throw std::invalid_argument("Frequency must be finite, nonnegative, and span at most 1e12 cycles.");
}
double angle(double offset,double f) { return 2*pi*std::remainder(offset*f,1.0); }
struct Sums {
    std::vector<double> time, weights, signal;
    double mean = 0, scale = 0, variance = 0, weightSum = 1;
    explicit Sums(const Prepared& p)
    {
        for(const auto& s:p.samples) scale=std::max(scale,std::abs(s.amplitude));
        if(scale==0) scale=1;
        double sum=0;
        for(const auto& s:p.samples) {
            time.push_back(s.mjd-p.origin);
            weights.push_back(s.weight);
            sum+=s.weight;
            signal.push_back(s.amplitude/scale);
        }
        weightSum=sum;
        for(std::size_t i=0;i<time.size();++i) mean+=weights[i]*signal[i]/sum;
        // Shift by the weighted mean before the covariance computation.
        for(std::size_t i=0;i<time.size();++i) {
            signal[i]-=mean;
            variance+=weights[i]*signal[i]*signal[i];
        }
        if(std::all_of(p.samples.begin(),p.samples.end(),[&](const Sample& s){return s.amplitude==p.samples.front().amplitude;}))
            variance=0;
    }
};
struct Evaluation {
    Model model;
    double ordinary=0, weighted=0;
};
Evaluation evaluate(const Prepared& p,const Sums& sums,double f,std::vector<double>& cs,std::vector<double>& sn)
{
    Evaluation out;
    out.model.origin=p.origin; out.model.frequency=f;
    double c=0,s=0,uc=0,us=0;
    for(std::size_t i=0;i<sums.time.size();++i) {
        const double a=angle(sums.time[i],f);
        cs[i]=std::cos(a);sn[i]=std::sin(a);
        c+=sums.weights[i]*cs[i];s+=sums.weights[i]*sn[i];uc+=cs[i];us+=sn[i];
    }
    const double n=static_cast<double>(sums.time.size()), w=sums.weightSum;
    out.ordinary=(uc/n)*(uc/n)+(us/n)*(us/n);
    out.weighted=(c/w)*(c/w)+(s/w)*(s/w);
    if(f==0 || !(sums.variance>0)) return out;
    c/=w;s/=w;
    double cc=0,ss=0,sc=0,yc=0,ys=0;
    for(std::size_t i=0;i<sums.time.size();++i) {
        const double x=cs[i]-c,z=sn[i]-s,weight=sums.weights[i];
        cc+=weight*x*x;ss+=weight*z*z;sc+=weight*x*z;
        yc+=weight*sums.signal[i]*x;ys+=weight*sums.signal[i]*z;
    }
    // Positive-definite two-column covariance, after elimination of intercept.
    const double high=(cc+ss+std::hypot(cc-ss,2*sc))/2;
    const double det=cc*ss-sc*sc;
    if(!(high>0) || !(det>0) || det/(high*high)<=1e-12) return out;
    const double a=(ss*yc-sc*ys)/det,b=(cc*ys-sc*yc)/det;
    double power=(a*yc+b*ys)/sums.variance;
    if(!std::isfinite(power)||power< -1e-10||power>1+1e-10) return out;
    out.model.power=std::clamp(power,0.,1.);
    out.model.cosine=a*sums.scale;out.model.sine=b*sums.scale;
    out.model.offset=(sums.mean-a*c-b*s)*sums.scale;
    if(!std::isfinite(out.model.offset)||!std::isfinite(out.model.cosine)||!std::isfinite(out.model.sine))
        out.model.power=out.model.offset=out.model.cosine=out.model.sine=missing;
    return out;
}
struct Significance {
    double nh, nk, factor;
    explicit Significance(const Prepared& p,double fmax):nh(double(p.samples.size())-1),nk(nh-2),factor(missing)
    {
        if(nk<=1 || !(p.varianceTime>0) || !(fmax>0)) return;
        factor=std::sqrt(2/nh)*std::exp(std::lgamma(nh/2)-std::lgamma((nh-1)/2))
             *fmax*std::sqrt(4*pi*p.varianceTime);
    }
    double operator()(double power) const {
        if(!std::isfinite(factor)||!(power>=0&&power<=1)) return missing;
        if(power==0) return 1;
        if(power==1) return 0;
        const double log=std::log1p(-power);
        const double single=std::exp(.5*nk*log);
        const double tau=factor*std::exp(.5*(nk-1)*log)*std::sqrt(.5*nh*power);
        return -std::expm1(-tau)+single*std::exp(-tau);
    }
};
}

Prepared prepare(std::shared_ptr<const spectral_container::VelocityAverage> source, Polarization pol, const Selection& selection)
{
    return prepare(std::make_shared<const Snapshot>(Snapshot::fromAmplitude(std::move(source),pol)),selection);
}

Prepared prepare(std::shared_ptr<const Snapshot> source,const Selection& requested)
{
    if (!source) throw std::invalid_argument("Missing analysis source.");
    const auto pol = source->polarization;
    auto selection = requested;
    if (!source->hasUncertainty()) {
        selection.weighted = selection.calibration = false;
        selection.fraction = 0;
    }
    if(pol>=polarizationCount || !std::isfinite(selection.lower)||!std::isfinite(selection.upper)||
       selection.lower>selection.upper || !std::isfinite(selection.fraction)||selection.fraction<0)
        throw std::invalid_argument("Invalid epoch bounds or calibration uncertainty.");
    Prepared p; p.source=std::move(source);p.polarization=pol;p.selection=selection;
    p.statistics.source=p.source->size();
    std::set<double> seen;
    double minError=std::numeric_limits<double>::infinity();
    double low=std::numeric_limits<double>::infinity(),high=-low;
    for(std::size_t i=0;i<p.source->size();++i) {
        const auto e=p.source->sample(i);
        if(!std::isfinite(e.mjd)) {++p.statistics.invalidTime;++p.statistics.invalid;continue;}
        if(e.mjd<selection.lower || e.mjd>selection.upper) continue;
        ++p.statistics.interval;
        const double y=e.value,r=e.uncertainty;
        const double effective=std::isfinite(r)&&r>=0&&std::isfinite(y) ?
            std::hypot(r,selection.calibration?selection.fraction*y:0.) : missing;
        if(!std::isfinite(y)||(selection.weighted&&(!std::isfinite(effective)||effective<=0))) {
            ++p.statistics.invalid;continue;
        }
        // Validity first: a missing first occurrence must not hide a later valid record.
        if(!seen.insert(e.mjd).second) {++p.statistics.duplicates;continue;}
        p.samples.push_back({i,e.mjd,y,r,effective,1});
        p.unitDiagnostic.merge(p.source->amplitudeUnits(i));
        minError=std::min(minError,effective);
        low=std::min(low,e.mjd);high=std::max(high,e.mjd);
    }
    p.unit=p.source->profile ? p.source->unit(p.unitDiagnostic) : p.unitDiagnostic.label();
    p.statistics.unique=p.samples.size();
    if(p.samples.empty()) return p;
    p.origin=p.samples.front().mjd;p.statistics.baseline=high-low;
    double sum=0,center=0;
    for(auto& sample:p.samples) {
        if(selection.weighted) {const auto ratio=minError/sample.effective;sample.weight=ratio*ratio;}
        if(!(sample.weight>0)) throw std::invalid_argument("Uncertainty dynamic range exceeds representable weight ratios.");
        sum+=sample.weight;center+=sample.weight*(sample.mjd-p.origin);
    }
    center/=sum;
    for(auto& sample:p.samples) {
        sample.weight/=sum;
        const auto dt=(sample.mjd-p.origin)-center;
        p.varianceTime+=sample.weight*dt*dt;
    }
    return p;
}
std::pair<double,double> suggestedPeriods(const Prepared& p)
{
    requireInput(p);
    std::vector<double> t;for(const auto& s:p.samples)t.push_back(s.mjd);
    std::sort(t.begin(),t.end());std::vector<double> gaps;
    for(std::size_t i=1;i<t.size();++i)gaps.push_back(t[i]-t[i-1]);
    std::sort(gaps.begin(),gaps.end());
    double high=p.statistics.baseline,low=2*gaps[gaps.size()/2];
    if(!(low<high))low=high/2;
    return {low,high};
}
Grid makeGrid(const Prepared& p,double minPeriod,double maxPeriod,double spp)
{
    requireInput(p);
    if(!(minPeriod>0&&maxPeriod>minPeriod&&spp>0)||!std::isfinite(minPeriod)||!std::isfinite(maxPeriod)||!std::isfinite(spp))
        throw std::invalid_argument("Require finite 0 < minimum period < maximum period and positive samples per peak.");
    const double low=1/maxPeriod,high=1/minPeriod;
    validateFrequency(p,high);
    const double intervals=std::max(1.,std::ceil((high-low)*p.statistics.baseline*spp));
    if(!std::isfinite(intervals)||intervals>=maxFrequencies)
        throw std::invalid_argument("Frequency grid exceeds 200001 trials; narrow the range or reduce samples per peak.");
    const auto count=static_cast<std::size_t>(intervals)+1;
    if(count>maxWork/p.samples.size()) throw std::invalid_argument("Scan exceeds 250 million sample-frequency evaluations; reduce the requested grid.");
    const double step=(high-low)/intervals;
    if(!(low>0 && step>0 && low+step>low && high-step<high))
        throw std::invalid_argument("Frequency grid cannot be distinguished in double precision.");
    return {low,high,step,count};
}
Model fit(const Prepared& p,double f)
{
    requireInput(p);validateFrequency(p,f);Sums sums(p);
    std::vector<double> c(p.samples.size()),s(c.size());
    return evaluate(p,sums,f,c,s).model;
}
std::pair<double,double> window(const Prepared& p,double f)
{
    if(p.samples.empty())throw std::invalid_argument("Window requires samples.");
    validateFrequency(p,f);Sums sums(p);std::vector<double> c(p.samples.size()),s(c.size());
    auto v=evaluate(p,sums,f,c,s);return {v.ordinary,v.weighted};
}
double fap(const Prepared& p,double power,double fmax) { return Significance(p,fmax)(power); }
double threshold(const Prepared& p,double probability,double fmax)
{
    Significance sig(p,fmax);
    if(!(probability>0&&probability<1)||!std::isfinite(sig.factor))return missing;
    double lo=0,hi=1;
    for(int i=0;i<64;++i) {const double mid=(lo+hi)/2;if(sig(mid)>probability)lo=mid;else hi=mid;}
    return (lo+hi)/2;
}
Result scan(Prepared p,Grid grid,std::size_t workers,Cancel cancelled,Progress progress)
{
    if(cancelled&&cancelled())throw std::runtime_error("Analysis cancelled.");
    requireInput(p);validateFrequency(p,grid.maximum);
    if(grid.count<2||grid.count>maxFrequencies||grid.count>maxWork/p.samples.size()||
       !(grid.minimum>0&&grid.maximum>grid.minimum&&grid.step>0) ||
       !std::isfinite(grid.step)||grid.frequency(1)<=grid.minimum||grid.frequency(grid.count-2)>=grid.maximum)
        throw std::invalid_argument("Invalid or excessive frequency grid.");
    Sums sums(p);
    if(!(sums.variance>0) || !std::isfinite(sums.variance))
        throw std::invalid_argument("Constant or numerically undefined signal variance; GLS normalization unavailable.");
    Result result;result.input=std::move(p);result.grid=grid;result.trials.resize(grid.count);
    const auto& input=result.input;
    const auto hardware=std::max(1u,std::thread::hardware_concurrency());
    const auto automatic=grid.count*input.samples.size()<1000000?1u:std::max(1u,std::min(8u,hardware*2/3));
    workers=std::max<std::size_t>(1,std::min({workers?workers:automatic,std::size_t(8),std::size_t(hardware),grid.count}));
    result.workers=workers;
    std::atomic<std::size_t> next{0},done{0};
    std::atomic<bool> stop{false};std::exception_ptr error;std::mutex lock;
    auto calculate=[&] {
        try {
            std::vector<double> cs(input.samples.size()),sn(cs.size());
            while(!stop.load() && !(cancelled&&cancelled())) {
                const auto i=next.fetch_add(1);if(i>=grid.count)break;
                const auto f=grid.frequency(i);
                auto e=evaluate(input,sums,f,cs,sn);
                result.trials[i]={f,e.model.power,e.ordinary,e.weighted,missing};
                done.fetch_add(1);
            }
        } catch(...) {std::lock_guard<std::mutex> guard(lock);if(!error)error=std::current_exception();stop=true;}
    };
    const auto start=Clock::now();
    std::vector<std::thread> threads;
    try {
        if(workers==1 && !progress) calculate();
        else {
            for(std::size_t i=0;i<workers;++i)threads.emplace_back(calculate);
            while(done.load()<grid.count&&!stop.load()&&!(cancelled&&cancelled())) {
                if(progress)progress(done.load(),grid.count);
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
    } catch(...) {stop=true;for(auto& t:threads)t.join();throw;}
    stop=true;for(auto& t:threads)t.join();
    if(error)std::rethrow_exception(error);
    if(done!=grid.count||(cancelled&&cancelled()))throw std::runtime_error("Analysis cancelled.");
    result.scanMs=ms(start);
    auto stage=Clock::now();
    Significance sig(input,grid.maximum);
    for(auto& trial:result.trials)trial.fap=sig(trial.power);
    for(std::size_t i=0;i<3;++i)result.thresholds[i]=threshold(input,std::pow(10.,-double(i+1)),grid.maximum);
    result.fapMs=ms(stage);stage=Clock::now();
    // One maximum per plateau, including a boundary maximum; undefined bins are gaps.
    for(std::size_t i=0;i<grid.count;) {
        if(!std::isfinite(result.trials[i].power)){++i;continue;}
        const auto power=result.trials[i].power;std::size_t end=i+1;
        while(end<grid.count&&result.trials[end].power==power)++end;
        if((i==0||!std::isfinite(result.trials[i-1].power)||power>result.trials[i-1].power)&&
           (end==grid.count||!std::isfinite(result.trials[end].power)||power>result.trials[end].power))
            result.peaks.push_back(i);
        i=end;
    }
    if(result.peaks.empty())throw std::runtime_error("All trial fits are singular or undefined.");
    std::stable_sort(result.peaks.begin(),result.peaks.end(),[&](auto a,auto b){return result.trials[a].power>result.trials[b].power;});
    result.peakMs=ms(stage);
    if(cancelled&&cancelled())throw std::runtime_error("Analysis cancelled.");
    if(progress)progress(grid.count,grid.count);
    return result;
}
CycleNormalization normalizeCycles(const Prepared& p, double period, double anchor)
{
    if (!(period > 0) || !std::isfinite(period) || !std::isfinite(anchor))
        throw std::invalid_argument("Invalid period or cycle anchor MJD.");
    CycleNormalization out{period, anchor, {}, {}};
    std::unordered_map<std::int64_t, std::size_t> slots;
    out.rows.reserve(p.samples.size());
    for (const auto& sample : p.samples) {
        const double q = (sample.mjd - anchor) / period;
        if (!std::isfinite(q) || std::abs(q) > 1e12 || !std::isfinite(sample.amplitude))
            throw std::invalid_argument("Invalid prepared sample or cycle offset beyond 1e12 cycles.");
        auto k = static_cast<std::int64_t>(std::floor(q));
        // At noninteger periods subtraction can put an exact MJD edge just
        // below an integer quotient. Compare to the represented edges, with
        // separate Float64 multiply and add as in NumPy. No epsilon snapping.
        auto edge = [&](std::int64_t n) {
            volatile double delta = n * period;
            return anchor + delta;
        };
        const double left = edge(k), right = edge(k+1);
        if (left < right) {
            if (sample.mjd < left) --k;
            else if (sample.mjd >= right) ++k;
        }
        const auto [it, inserted] = slots.emplace(k, out.cycles.size());
        if (inserted) out.cycles.push_back({k, sample.amplitude, sample.amplitude});
        auto& cycle = out.cycles[it->second];
        ++cycle.count;
        cycle.minimum = std::min(cycle.minimum, sample.amplitude);
        cycle.maximum = std::max(cycle.maximum, sample.amplitude);
        out.rows.push_back({it->second});
    }
    for (const auto& c : out.cycles) {
        if (c.count == 1) ++out.singletons;
        else if (c.minimum == c.maximum) ++out.constants;
        else out.available += c.count;
    }
    for (std::size_t i = 0; i < out.rows.size(); ++i) {
        auto& row = out.rows[i];
        const auto& c = out.cycles[row.cycle];
        if (c.minimum == c.maximum) continue;
        const auto& s = p.samples[i];
        // Opposite finite extrema can overflow their difference.
        const double scale = std::isfinite(c.range()) ? 1. : .5;
        const double span = scale*c.maximum - scale*c.minimum;
        row.value = (scale*s.amplitude - scale*c.minimum) / span;
        auto uncertainty = [&](double sigma) {
            const double scaled = scale*sigma / span;
            return std::isfinite(scaled) && scaled >= 0 ? scaled : missing;
        };
        row.stored = uncertainty(s.rms);
        row.effective = uncertainty(s.effective);
    }
    return out;
}

std::vector<Folded> fold(const Prepared& p,double period,double reference)
{
    if(!(period>0)||!std::isfinite(period)||!std::isfinite(reference))throw std::invalid_argument("Invalid period or reference MJD.");
    std::vector<Folded> result;result.reserve(p.samples.size());
    for(std::size_t i=0;i<p.samples.size();++i) {
        const double cycles=(p.samples[i].mjd-reference)/period;
        if(!std::isfinite(cycles)||std::abs(cycles)>1e12)throw std::invalid_argument("Phase offset exceeds supported precision (1e12 cycles).");
        double phase=cycles-std::floor(cycles);
        if(phase>=1)phase=0;
        result.push_back({i,phase});
    }
    return result;
}
double Model::evaluatePhase(double phase,double reference) const
{
    const double a=2*pi*std::remainder(phase+(reference-origin)*frequency,1.);
    return offset+cosine*std::cos(a)+sine*std::sin(a);
}
}

namespace time_series {
void exportResult(const Result& result,ExportKind kind,double period,double reference,bool weightedWindow,
                  const std::string& label,const std::string& path,char separator,bool velocityInfo,
                  std::optional<CycleExport> normalize)
{
    const auto& p=result.input;const auto& s=p.statistics;const auto& source=*p.source;
    // Validate all folded coordinates before opening the destination.
    std::vector<Folded> points;
    Model model;
    if(kind==ExportKind::Folded) {points=fold(p,period,reference);model=fit(p,1/period);}
    std::optional<CycleNormalization> cycles;
    if (kind == ExportKind::Folded && normalize) {
        if (!(normalize->offset >= 0 && normalize->offset <= 1))
            throw std::invalid_argument("Invalid phase offset.");
        cycles = normalizeCycles(p, period, normalize->anchor);
        velocityInfo = true;
    }
    ExportFile file(path);ExportTable table(file,separator);
    file.imbue(std::locale::classic());file<<std::setprecision(std::numeric_limits<double>::max_digits10);
    const char* pols[]={"I","V","LHC","RHC"};
    auto meta=[&](const char* key,const auto& value){file<<"# "<<key<<" = "<<value<<'\n';};
    const auto* profile = source.profile.get();
    const auto* amplitude = source.amplitude.get();
    if (profile) {
        velocityInfo = true;
        meta("source_type",source.observable().id);
        meta("method",source.observable().method);
        if (!source.hasUncertainty())
            meta("profile_method",spectral_analysis::profileMethod(source.polarization == StokesV));
        meta("curve_id",source.id);
        meta("dataset_revision",source.revision.dataset);
        meta("flux_revision",source.revision.flux);
        meta("rms_revision",source.revision.rms);
        meta("first_epoch",profile->epochs.front().observationNumber);
        meta("last_epoch",profile->epochs.back().observationNumber);
        meta("uncertainty_method",source.hasUncertainty() ? integralId(profile->model) : "unavailable");
        if (source.hasUncertainty()) {
            file << "# RT4-068 epoch effective_model smoothing reason channel_rms independent_error hanning_error\n";
            for (const auto& e : profile->epochs) {
                const auto choice = chooseIntegral(profile->model,e.smoothing);
                file << "# integral " << e.observationNumber << ' ' << integralId(choice.effective)
                     << ' ' << smoothingId(e.smoothing) << ' ' << choice.reason << ' ' << e.noise
                     << ' ' << e.independent << ' ' << e.hanning << '\n';
            }
        }
        table.noiseProvenance(profile->estimator,profile->windows,true);
        const bool full = profile->selection.mode == light_curve::Selection::Mode::FullNative;
        meta("integration_mode",full ? "full_native" : "velocity_interval");
        if (!full) {
            meta("requested_lower_km_s",profile->selection.lower);
            meta("requested_upper_km_s",profile->selection.upper);
        }
    } else table.noiseProvenance(amplitude->noiseEstimator, amplitude->noiseWindows, true);
    if (source.size()) {
        meta("source_first_MJD",source.sample(0).mjd);
        meta("source_last_MJD",source.sample(source.size()-1).mjd);
        if (amplitude) {
            meta("first_epoch",source.sample(0).observationNumber);
            meta("last_epoch",source.sample(source.size()-1).observationNumber);
        }
    }
    meta("source_curve",label);meta("polarization",pols[p.polarization]);
    meta("unit",p.unit.empty()?"undeclared":p.unit);
    if (p.unitDiagnostic.mixed()) {
        meta("amplitude_unit_warning",p.unitDiagnostic.warning());
        file << "# Input units: snapshot_index observation_path LHC_unit RHC_unit\n";
        for (const auto& sample:p.samples) {
            const auto i = sample.sourceIndex;
            file << "# " << i+1 << ' ' << std::quoted(source.sample(i).observationPath) << ' ';
            if (profile) {
                const auto& e = profile->epochs[i];
                file << std::quoted(e.leftUnit) << ' ' << std::quoted(e.rightUnit) << '\n';
            } else {
                const auto units=amplitude->epochs[i].displayUnits(amplitude->intensityUnit);
                file << std::quoted(units[Lhc]) << ' ' << std::quoted(units[Rhc]) << '\n';
            }
        }
    }
    if (amplitude) {
        using Mode = spectral_container::VelocityAverage::Mode;
        meta("source_type",amplitude->mode==Mode::NearestVelocity?"nearest velocity":amplitude->mode==Mode::VelocityInterval?"velocity AOV":"legacy channels");
        meta("requested_lower_km_s",amplitude->lowerVelocity);meta("requested_upper_km_s",amplitude->upperVelocity);
        meta("reference_path",amplitude->referencePath);meta("reference_epoch",amplitude->referenceEpoch);
        meta("reference_first_channel",amplitude->first);meta("reference_last_channel",amplitude->last);
    }
    meta("epoch_min_MJD",p.selection.lower);meta("epoch_max_MJD",p.selection.upper);
    meta("source_samples",s.source);meta("interval_samples",s.interval);meta("invalid_or_missing",s.invalid);
    meta("invalid_timestamp",s.invalidTime);meta("duplicate_MJD_excluded",s.duplicates);meta("unique_valid_samples",s.unique);
    meta("baseline_days",s.baseline);meta("duplicate_policy","exact MJD; first valid in stable source order");
    meta("normalization","standard, floating mean, one harmonic");
    meta("weighted",p.selection.weighted);meta("relative_calibration_enabled",p.selection.calibration);meta("calibration_fraction",p.selection.fraction);
    meta("FAP","Baluev alias-free approximation, independent Gaussian noise, conservative 0..fmax; unavailable for N<5");
    meta("FAP_10_percent_power",result.thresholds[0]);meta("FAP_1_percent_power",result.thresholds[1]);meta("FAP_0.1_percent_power",result.thresholds[2]);
    meta("frequency_min_day^-1",result.grid.minimum);meta("frequency_max_day^-1",result.grid.maximum);
    meta("frequency_step_day^-1",result.grid.step);meta("frequency_count",result.grid.count);
    meta("selected_period_days",period);meta("reference_MJD",reference);
    if(kind==ExportKind::Folded) {
        if (cycles) {
            meta("observable", source.observable().id);
            meta("phase_anchor_mjd", cycles->anchor);
            meta("phase_offset", normalize->offset);
            meta("cycle_normalization", "dimensionless (value-min)/(max-min) per observed cycle");
            meta("cycle_boundary", "[anchor+k*period, anchor+(k+1)*period), before display offset");
            meta("degenerate_cycles", "singleton or constant gives unavailable normalized fields");
            meta("normalized_uncertainty", "physical uncertainty divided by observed range, extrema treated as fixed");
        }
        meta("model_origin_MJD",model.origin);meta("model_offset",model.offset);meta("model_cos",model.cosine);meta("model_sin",model.sine);
        if (profile) table.columns({"observation_number","source_snapshot_index","observation_path","MJD","phase",
            source.observable().id,"measurement_uncertainty","effective_uncertainty","fit_weight","model_value","coverage","unit","uncertainty_available"});
        else table.columns({"observation_number","source_snapshot_index","observation_path","MJD","phase","amplitude","original_RMS","effective_uncertainty","fit_weight","model_amplitude","sampled_mean_km/s"});
        if(velocityInfo)table.columns({"native_first_channel","native_last_channel","native_channel_count","sampled_min_km/s","sampled_max_km/s"});
        if(amplitude && p.unitDiagnostic.mixed()) table.columns({"I_unit","V_unit","LHC_unit","RHC_unit"});
        if (cycles) table.columns({"cycle_index","cycle_min","cycle_max","cycle_range","cycle_count",
            "normalized_value","normalized_stored_uncertainty","normalized_effective_uncertainty",
            "normalization_status","normalization_reason"});
        table.endRow();
        for(const auto& point:points) {
            const auto& sample=p.samples.at(point.sampleIndex);
            const auto e=source.sample(sample.sourceIndex);
            table.number(e.observationNumber,0);table.number(sample.sourceIndex+1,0);
            if(separator)table.text(e.observationPath);else file<<std::quoted(e.observationPath)<<' ';
            for(double value:{sample.mjd,point.phase,sample.amplitude,sample.rms,sample.effective,sample.weight,
                model.evaluatePhase(point.phase,reference)})
                table.number(value,24);
            if (profile) {
                const auto& row = profile->epochs[sample.sourceIndex];
                table.text(light_curve::Selection::coverageName(row.coverage));
                const auto unit = source.unit(row.amplitudeUnit);
                if (separator) table.text(unit); else file << std::quoted(unit) << ' ';
                table.text(std::isfinite(sample.rms) ? "yes" : "no");
            } else table.number(e.native.mean,24);
            if(velocityInfo) {
                table.number(e.native.first,0);table.number(e.native.last,0);table.number(e.native.count,0);
                table.number(e.native.minimum,24);table.number(e.native.maximum,24);
            }
            if(amplitude && p.unitDiagnostic.mixed()) table.rowUnits(amplitude->epochs[sample.sourceIndex].displayUnits(amplitude->intensityUnit));
            if (cycles) {
                const auto& row = cycles->rows[point.sampleIndex];
                const auto& c = cycles->cycles[row.cycle];
                table.number(c.index,0);
                for (double value : {c.minimum,c.maximum,c.range()}) table.number(value,24);
                table.number(c.count,0);
                for (double value : {row.value,row.stored,row.effective}) table.number(value,24);
                table.text(std::isfinite(row.value) ? "normalized" : "unavailable");
                table.text(c.reason());
            }
            table.endRow();
        }
    } else {
        if(kind==ExportKind::Window)meta("window_mode",weightedWindow?"effective fitting weights":"ordinary sampling");
        table.columns({"frequency_day^-1","period_days"});
        if(kind==ExportKind::Periodogram)table.columns({"GLS_standard_power","Baluev_FAP"});
        else table.text("window_power");
        table.endRow();
        for(const auto& trial:result.trials) {
            table.number(trial.frequency,24);table.number(1/trial.frequency,24);
            if(kind==ExportKind::Periodogram) {table.number(trial.power,24);table.number(trial.fap,24);}
            else table.number(weightedWindow?trial.weightedWindow:trial.window,24);
            table.endRow();
        }
    }
    file.finish();
}
}

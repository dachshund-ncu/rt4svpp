#include "spectral_container.h"
#include "export_table.h"
#include <limits>
#include <sstream>
#include <cmath>
#include <atomic>
#include <chrono>
#include <thread>
#include <mutex>
#include <algorithm>
#include <unordered_map>

namespace {
using Clock=std::chrono::steady_clock;
double ms(Clock::time_point t){return std::chrono::duration<double,std::milli>(Clock::now()-t).count();}
std::uint64_t revisionId(){static std::atomic<std::uint64_t> next{1};return next.fetch_add(1,std::memory_order_relaxed);}
void featureHeadings(ExportTable& table, std::ostream& out, const std::string& unit, bool mixed)
{
    const std::string amplitude = mixed ? "row unit without km/s" : unit.empty() ? "undeclared" : unit;
    if (!table.isCsv()) {
        out << "# Isolated features only. Peak is the signed native maximum (lowest velocity on ties).\n"
            << "# FWHM uses nearest linearly interpolated half-maximum crossings. Centroid is trapezoidal M1/M0.\n"
            << "# Peak unit: " << amplitude << ". Velocities and widths in km/s. Undefined values are NaN.\n"
            << "# Appended diagnostics:";
    }
    for (const std::string pol : {"I", "V", "LHC", "RHC"}) {
        const auto prefix = pol + "_";
        if (table.isCsv()) {
            table.text(prefix + "peak_flux (" + amplitude + ")");
            table.text(prefix + "peak_velocity_km_s");
            table.text(prefix + "fwhm_km_s");
            table.text(prefix + "centroid_km_s");
            table.text(prefix + "profile_status");
        } else {
            for (const auto* field : {"peak_flux", "peak_velocity_km_s", "fwhm_km_s", "centroid_km_s", "profile_status"})
                out << ' ' << prefix << field;
        }
    }
    if (table.isCsv()) table.text("emission_threshold_sigma");
    else out << " emission_threshold_sigma (positive native I/LHC/RHC peaks only, signed V exempt)\n";
}

struct IntegrationCancelled:std::exception {const char* what()const noexcept override{return "Integration cancelled";}};
void checkCancel(const std::atomic<bool>& stop){if(stop.load(std::memory_order_relaxed))throw IntegrationCancelled{};}
template<class Function> void parallelEpochs(std::size_t count,std::size_t workers,const std::atomic<bool>& stop,Function fn){
    std::atomic<bool> failed{false};std::exception_ptr error;std::mutex lock;
    auto run=[&](std::size_t worker){
        try{
            const auto lo=count*worker/workers,hi=count*(worker+1)/workers;
            fn(lo,hi,[&]{checkCancel(stop);if(failed.load(std::memory_order_relaxed))throw IntegrationCancelled{};});
        }catch(...){std::lock_guard<std::mutex> guard(lock);if(!error)error=std::current_exception();failed=true;}
    };
    std::vector<std::thread> threads;
    try{for(std::size_t w=1;w<workers;++w)threads.emplace_back(run,w);run(0);}
    catch(...){failed=true;for(auto& t:threads)t.join();throw;}
    for(auto& t:threads)t.join();
    if(error)std::rethrow_exception(error);
}
}
struct spectral_container::IntegrationCache::State {
    DataRevision revision{revisionId(),revisionId(),revisionId()};
    IntegrationMetrics metrics;
    // Two most recently used channel intervals, bounded by derived samples
    // only. Flux and noise have independent revision dependencies.
    struct Entry { IntegrationResult result;std::vector<std::size_t> fluxDirty,noiseDirty; };
    std::vector<Entry> entries;
    std::thread worker;
    std::atomic<bool> stop{false},done{false};
    IntegrationSelection selection;
    std::shared_ptr<const IntegrationResult> pending;
    std::exception_ptr error;
    IntegrationMetrics workMetrics;
    void cancel(){
        if(worker.joinable()){
            stop=true;worker.join();++metrics.cancelled;
        }
        pending.reset();error=nullptr;done=false;stop=false;
    }
    Entry* find(IntegrationSelection key){
        for(auto& e:entries)if(e.result.selection==key&&e.result.revision.dataset==revision.dataset)return &e;
        return nullptr;
    }
    void retain(const IntegrationResult& r){
        entries.erase(std::remove_if(entries.begin(),entries.end(),[&](const auto& e){return e.result.selection==r.selection;}),entries.end());
        if(entries.size()==2)entries.erase(entries.begin());
        entries.push_back({r,{},{}});
    }
    void harvest(bool wait=false){
        if(!worker.joinable()||(!wait&&!done.load(std::memory_order_acquire)))return;
        worker.join();
        metrics.lastMs=workMetrics.lastMs;metrics.gridMs=workMetrics.gridMs;metrics.fluxMs=workMetrics.fluxMs;metrics.noiseMs=workMetrics.noiseMs;metrics.workers=workMetrics.workers;
        if(pending&&pending->revision==revision){
            ++metrics.completed;metrics.fluxComputations+=workMetrics.fluxComputations;metrics.noiseComputations+=workMetrics.noiseComputations;metrics.fluxEpochs+=workMetrics.fluxEpochs;metrics.noiseEpochs+=workMetrics.noiseEpochs;
            retain(*pending);
        }
    }
    ~State(){cancel();}
};
spectral_container::IntegrationCache::IntegrationCache():state(std::make_unique<State>()){}
spectral_container::IntegrationCache::~IntegrationCache()=default;
spectral_container::IntegrationCache::IntegrationCache(const IntegrationCache& other):IntegrationCache(){other.cancel();}
spectral_container::IntegrationCache& spectral_container::IntegrationCache::operator=(const IntegrationCache& other){
    if(this!=&other){cancel();other.cancel();state=std::make_unique<State>();}return *this;
}
spectral_container::IntegrationCache::IntegrationCache(IntegrationCache&& other){other.cancel();state=std::move(other.state);}
spectral_container::IntegrationCache& spectral_container::IntegrationCache::operator=(IntegrationCache&& other){
    if(this!=&other){cancel();other.cancel();state=std::move(other.state);}return *this;
}
spectral_container::IntegrationCache::State& spectral_container::IntegrationCache::get()const{
    if (!state) state=std::make_unique<State>();
    return *state;
}
void spectral_container::IntegrationCache::cancel()const{if(state)state->cancel();}
spectral_container::~spectral_container(){integration_.cancel();}
void spectral_container::cancelIntegration()const{integration_.cancel();}
bool spectral_container::integrationPending(IntegrationSelection selection)const{auto& s=integration_.get();return s.worker.joinable()&&s.selection==selection;}
spectral_container::DataRevision spectral_container::dataRevision()const{return integration_.get().revision;}
spectral_container::IntegrationMetrics spectral_container::integrationMetrics()const{return integration_.get().metrics;}
void spectral_container::setIntegralModel(IntegralModel model)
{
    if (model == integralModel_) return;
    auto& state = integration_.get();
    state.cancel();
    integralModel_ = model;
    state.revision.model = revisionId();
    for (auto& entry : state.entries) {
        auto& r = entry.result;
        r.revision = state.revision;
        if (!r.errors) continue;
        auto selected = std::make_shared<PolarizationSeries>(*r.independent);
        for (std::size_t i=0; i<size(); ++i)
            if (chooseIntegral(model, observation(i).smoothing).effective == IntegralModel::Hanning)
                for (std::size_t pol=0; pol<polarizationCount; ++pol)
                    (*selected)[pol][i] = (*r.hanning)[pol][i];
        r.errors = std::move(selected);
    }
}

void spectral_container::invalidateIntegration(bool flux,bool rms,bool replacement,std::optional<std::size_t> epoch){
    auto& s=integration_.get();s.cancel();
    if(replacement){s.revision.dataset=revisionId();s.entries.clear();}
    if(flux)s.revision.flux=revisionId();
    if(rms)s.revision.rms=revisionId();
    auto invalidate=[&](auto& values,auto& dirty){
        if(epoch&&values&&dirty.size()<64){
            if(std::find(dirty.begin(),dirty.end(),*epoch)==dirty.end())dirty.push_back(*epoch);
        }else{values.reset();dirty.clear();}
    };
    for(auto& e:s.entries){
        if(flux)invalidate(e.result.flux,e.fluxDirty);
        if(rms)invalidate(e.result.errors,e.noiseDirty);
        e.result.revision=s.revision;
    }
}
std::shared_ptr<const spectral_container::IntegrationResult> spectral_container::cachedIntegration(IntegrationSelection selection)const{
    auto& s=integration_.get();s.harvest();
    auto* e=s.find(selection);
    if(!e||e->result.revision!=s.revision||!e->result.flux||!e->result.errors||!e->fluxDirty.empty()||!e->noiseDirty.empty())return {};
    return std::make_shared<const IntegrationResult>(e->result);
}
void spectral_container::requestIntegration(IntegrationSelection selection)const{
    validateIntegrationSelection(selection);
    auto& s=integration_.get();s.harvest();
    if(auto* e=s.find(selection);e&&e->result.revision==s.revision&&e->result.flux&&e->result.errors&&e->fluxDirty.empty()&&e->noiseDirty.empty()){
        if(s.worker.joinable())s.cancel();
        // Refresh recency on a genuine complete cache hit.
        auto copy=e->result;s.retain(copy);
        ++s.metrics.hits;s.metrics.lastMs=s.metrics.fluxMs=s.metrics.noiseMs=s.metrics.gridMs=0;return;
    }
    if(s.worker.joinable()&&s.selection==selection)return;
    s.cancel();s.selection=selection;
    IntegrationResult result{s.revision,selection,{},{},{},{}};
    std::vector<std::size_t> fluxDirty,noiseDirty;
    if(auto* e=s.find(selection)){result=e->result;fluxDirty=e->fluxDirty;noiseDirty=e->noiseDirty;}
    ++s.metrics.started;
    s.worker=std::thread([this,&s,result=std::move(result),fluxDirty=std::move(fluxDirty),noiseDirty=std::move(noiseDirty)]()mutable{
        auto started=Clock::now();s.workMetrics={};
        try{
            auto t=Clock::now();
            // Each epoch retains its own width even when grids are only
            // tolerance-compatible. Exact shared axes make validation O(N).
            const auto& reference=observation(0);
            for(std::size_t i=1;result.selection.mode==IntegrationSelection::Mode::LegacyChannels&&i<size()&&(!result.flux||!result.errors);++i){checkCancel(s.stop);const auto& next=observation(i);
                if(!spectral_analysis::compatibleVelocityGrids(reference,next))
                    throw std::invalid_argument("Incompatible velocity grids or channel counts: "+reference.filename+" and "+next.filename);}
            s.workMetrics.gridMs=ms(t);
            const auto n=size();const auto workers=std::max<std::size_t>(1,std::min({std::size_t(4),std::size_t(std::max(1u,std::thread::hardware_concurrency())),(n+511)/512}));
            s.workMetrics.workers=workers;
            if(!result.flux||!fluxDirty.empty()){
                t=Clock::now();const bool partial=bool(result.flux);
                auto values=partial?std::make_shared<PolarizationSeries>(*result.flux):std::make_shared<PolarizationSeries>();
                if(!partial)for(auto& row:*values)row.resize(n);
                const auto work=partial?fluxDirty.size():n;
                parallelEpochs(work,partial?1:workers,s.stop,[&](auto lo,auto hi,auto checkpoint){
                    for(auto j=lo;j<hi;++j){checkpoint();const auto i=partial?fluxDirty[j]:j;const auto& epoch=observation(i);
                        const auto [first,last]=result.selection.channelsFor(epoch);
                        for(std::size_t pol=0;pol<polarizationCount;++pol)
                            (*values)[pol][i]=first?spectral_analysis::integrate(epoch.velocityKmPerSecond,epoch.flux[pol],first,last):NAN;}
                });
                result.flux=std::move(values);s.workMetrics.fluxComputations=1;s.workMetrics.fluxEpochs=work;s.workMetrics.fluxMs=ms(t);
            }
            if(!result.errors||!noiseDirty.empty()){
                t=Clock::now();const bool partial=bool(result.errors);
                auto errors=partial?std::make_shared<PolarizationSeries>(*result.errors):std::make_shared<PolarizationSeries>();
                if(!partial)for(auto& row:*errors)row.resize(n);
                auto independent = std::make_shared<PolarizationSeries>(partial ? *result.independent : *errors);
                auto hanning = std::make_shared<PolarizationSeries>(partial ? *result.hanning : *errors);
                const auto work=partial?noiseDirty.size():n;
                parallelEpochs(work,partial?1:workers,s.stop,[&](auto lo,auto hi,auto checkpoint){
                    // Keyed by immutable exact native axis identity, not
                    // tolerance compatibility. No spectral row copies.
                    using Factors = spectral_analysis::IntegralFactors;
                    std::unordered_map<const std::vector<double>*,std::unordered_map<int,Factors>> factors;
                    for (auto j=lo; j<hi; ++j) {
                        checkpoint();
                        const auto i = partial ? noiseDirty[j] : j;
                        const auto& epoch = observation(i);
                        const auto& axis = epoch.velocityKmPerSecond.values();
                        auto& masks = factors[&axis];
                        auto it = masks.find(epoch.zeroedEdges);
                        if (it == masks.end()) {
                            const auto [first,last] = result.selection.channelsFor(epoch);
                            it = masks.emplace(epoch.zeroedEdges, first ?
                                spectral_analysis::integralFactors(axis, first, last, epoch.zeroedEdges) :
                                Factors{NAN,NAN}).first;
                        }
                        const auto choice = chooseIntegral(integralModel_, epoch.smoothing);
                        for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
                            auto weights = it->second;
                            if (!epoch.fixedSamples[pol].empty()) {
                                const auto [first,last] = result.selection.channelsFor(epoch);
                                if (first) weights = spectral_analysis::integralFactors(
                                    axis, first, last, 0, epoch.fixedSamples[pol]);
                            }
                            const double rms = epoch.rms[pol];
                            double error = std::isfinite(rms) && rms >= 0 ? rms * weights.independent : NAN;
                            if (std::isfinite(error) && !std::isfinite((*result.flux)[pol][i])) {
                                const auto [first,last] = result.selection.channelsFor(epoch);
                                int valid = 0;
                                for (int k = first-1; k < last && valid < 2; ++k)
                                    valid += std::isfinite(epoch.flux[pol][k]);
                                if (valid < 2) error = NAN;
                            }
                            const bool supported = epoch.smoothing != Smoothing::Conflict &&
                                                   epoch.smoothing != Smoothing::Unsupported;
                            const double corrected = supported && std::isfinite((*result.flux)[pol][i]) &&
                                std::isfinite(rms) && rms >= 0 ? rms * weights.hanning : NAN;
                            (*independent)[pol][i] = error;
                            (*hanning)[pol][i] = corrected;
                            (*errors)[pol][i] = choice.effective == IntegralModel::Hanning ? corrected : error;
                        }
                    }
                });
                result.independent = std::move(independent);
                result.hanning = std::move(hanning);
                result.errors=std::move(errors);s.workMetrics.noiseComputations=1;s.workMetrics.noiseEpochs=work;s.workMetrics.noiseMs=ms(t);
            }
            checkCancel(s.stop);s.pending=std::make_shared<const IntegrationResult>(std::move(result));
        }catch(...){s.error=std::current_exception();}
        s.workMetrics.lastMs=ms(started);s.done.store(true,std::memory_order_release);
    });
}
std::shared_ptr<const spectral_container::IntegrationResult> spectral_container::pollIntegration(IntegrationSelection selection)const{
    auto& s=integration_.get();s.harvest();
    if(s.selection==selection&&!s.worker.joinable()&&s.error)std::rethrow_exception(s.error);
    return cachedIntegration(selection);
}
std::shared_ptr<const spectral_container::IntegrationResult> spectral_container::integrationResult(IntegrationSelection selection)const{
    requestIntegration(selection);
    auto& s=integration_.get();
    if(auto r=cachedIntegration(selection))return r;
    // The synchronous export/legacy API joins the same in-flight job.
    s.harvest(true);
    if(auto r=pollIntegration(selection))return r;
    throw IntegrationCancelled{};
}
void spectral_container::integrate4Pols(int min_channel,int max_channel,bool isotimeInclude,const std::string& path)const{
    const auto result=integrationResult(min_channel,max_channel);
    exportIntegration(*result,isotimeInclude,path);
}
void spectral_container::exportIntegration(const IntegrationResult& result,bool iso,const std::string& path,bool diagnostics,
                                           const ProgressCallback& progress, std::optional<EpochRange> epochs)const{
    validateIntegrationResult(result);
    saveIntegrationToFile(result,iso,path,diagnostics,progress,epochsFor(epochs));
}
void spectral_container::validateIntegrationResult(const IntegrationResult& result) const {
    if(result.revision!=dataRevision()||!result.flux||!result.errors||!result.independent||!result.hanning)
        throw std::invalid_argument("Integrated result no longer matches the dataset.");
    validateIntegrationSelection(result.selection);
    for (auto series : {result.flux, result.errors, result.independent, result.hanning})
        for (const auto& pol : *series)
            if (pol.size() != size())
                throw std::invalid_argument("Integrated result length no longer matches the dataset.");
}
spectral_container::PolarizationSeries spectral_container::getIntegrate(int min_channel,int max_channel)const{
    return *integrationResult(min_channel,max_channel)->flux;
}

void spectral_container::saveIntegrationToFile(const IntegrationResult& result, bool isotimeInclude, const std::string& path,
                                               bool diagnostics, const ProgressCallback& progress, EpochRange epochs) const
{
    const auto& integrationResults = *result.flux;
    const auto& integrationErrors = *result.errors;
    const auto selection = result.selection;
    const auto audit = {"requested_model", "effective_model", "smoothing", "model_reason",
        "native_first", "native_last", "selected_count", "first_km_s", "last_km_s",
        "I_channel_rms","V_channel_rms","LHC_channel_rms","RHC_channel_rms",
        "I_independent_error","V_independent_error","LHC_independent_error","RHC_independent_error",
        "I_hanning_error","V_hanning_error","LHC_hanning_error","RHC_hanning_error"};
    const auto begin = std::size_t(epochs.first-1), end = std::size_t(epochs.last);
    const bool subset = end-begin != size();
    ExportFile integ(path.empty() ? epochPath(getIntegrationFileName(selection),epochs) : path);

    int columnw = 14;
    // piszemy nagłówek pliku
    ExportTable table(integ, exportSeparator());
    table.axisProvenance(observations(), begin, end);
    if (subset && !table.isCsv())
        integ << "# observations " << epochs.first << " to " << epochs.last << " inclusive\n";
    table.noiseProvenance(noiseEstimator(), rmsWindows());
    const auto units = unitDiagnostic(epochs.first,epochs.last);
    const auto unit = units.label();
    const bool mixed = units.mixed();
    table.intensityComment(unit.empty() ? std::string{} : unit + " km/s");
    table.unitWarning(units);
    if (mixed && !table.isCsv()) {
        if (diagnostics) integ << "# After flux and errors: I_unit V_unit LHC_unit RHC_unit (integrated amplitudes)\n";
        else table.unitColumns(true);
    }
    if (table.isCsv()) {
        if (isotimeInclude)
            table.text("time_in_isoformat");
        table.columns({"MJD", "year"});
        table.fluxColumns(mixed || unit.empty() ? std::string{} : unit + " km/s");
        if (mixed) table.unitColumns(true);
        if(includesVelocityInfo())table.columns({"integration_mode","requested_lower_km_s","requested_upper_km_s","actual_lower_km_s","actual_upper_km_s","native_channel_count","coverage"});
        if (diagnostics) featureHeadings(table, integ, unit, mixed);
        if (subset) table.text("observation_number");
        for (auto label : audit) table.text(label);
        table.endRow();
    } else {
        integ << "# RT4-068 appended";
        for (auto label : audit) integ << ' ' << label;
        integ << '\n';
        integ << "# ----------------------------------------------" << std::endl;
        if(selection.mode==IntegrationSelection::Mode::LegacyChannels){
            integ << "# integrated from channel " << selection.first << " to " << selection.last << std::endl;
            integ << "# velocity range: " << observation(0).velocityKmPerSecond[selection.first-1] << " to " << observation(0).velocityKmPerSecond[selection.last-1] << " km/s" << std::endl;
        }else if(selection.mode==IntegrationSelection::Mode::FullNative)
            integ << "# integrated over full native channel-center extent of each observation\n";
        else integ << "# requested velocity interval (km/s): " << std::setprecision(17) << selection.lower << " to " << selection.upper << '\n';
        if(includesVelocityInfo()) integ << "# Appended fields: integration_mode requested_lower_km_s requested_upper_km_s actual_lower_km_s actual_upper_km_s native_channel_count coverage\n";
        if (diagnostics) featureHeadings(table, integ, unit, mixed);
        integ << "# columns:" << std::endl;
        integ << "# " << std::left;
        if(isotimeInclude)
            integ << std::setw(columnw+14) << "time_in_isoformat ";

        integ << std::setw(columnw) << "MJD  " << std::setw(columnw+3) << "year ";
        integ << std::setw(columnw) << "I " << std::setw(columnw) << "+/- ";
        integ << std::setw(columnw) << "V " << std::setw(columnw) << "+/- ";
        integ << std::setw(columnw) << "LHC " << std::setw(columnw) << "+/- ";
        integ << std::setw(columnw) << "RHC " << std::setw(columnw) << "+/- " << std::endl;
        integ << "# ----------------------------------------------" << std::endl;
    }

    integ << std::right << std::fixed << std::setprecision(7);
    for (std::size_t i = begin; i < end; ++i)
    {
        if (progress) progress(i-begin, end-begin);
        if (isotimeInclude)
            table.text(observation(i).isoTime);
        table.timeCoordinate(observation(i).mjd, columnw + 1);
        table.timeCoordinate(observation(i).decimalYear, columnw - 1);
        for (int pol = 0; pol < 4; ++pol)
        {
            table.number(integrationResults[pol][i], columnw - 1);
            table.number(integrationErrors[pol][i], columnw - 1);
        }
        if (mixed) table.rowUnits(observation(i).displayUnits(), true);
        if (includesVelocityInfo() || diagnostics) {
            const auto& epoch = observation(i);
            const auto& axis = epoch.velocityKmPerSecond;
            const auto [first,last] = selection.channelsFor(epoch);
            integ << std::defaultfloat << std::setprecision(17);
            if (includesVelocityInfo()) {
                const double actualLow = first ? std::min(axis[first-1],axis[last-1]) : NAN;
                const double actualHigh = first ? std::max(axis[first-1],axis[last-1]) : NAN;
                const bool explicitRange = selection.mode == IntegrationSelection::Mode::VelocityInterval;
                const bool full = selection.mode == IntegrationSelection::Mode::FullNative;
                table.text(full ? "full_native" : explicitRange ? "velocity_interval" : "legacy_channels");
                table.number(explicitRange ? selection.lower : actualLow, 24);
                table.number(explicitRange ? selection.upper : actualHigh, 24);
                table.number(actualLow, 24);
                table.number(actualHigh, 24);
                table.number(first ? last-first+1 : 0, 10);
                table.text(IntegrationSelection::coverageName(selection.coverage(epoch, first)));
            }
            if (diagnostics) {
                for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
                    const auto feature = spectral_analysis::measuredFeature(
                        axis, epoch.flux[pol], first, last, integrationResults[pol][i], epoch.rms[pol], pol == StokesV);
                    for (double value : {feature.peakFlux, feature.peakVelocity, feature.fwhm, feature.centroid}) {
                        if (std::isfinite(value)) table.number(value, 24);
                        else table.text("NaN", 24);
                    }
                    table.text(feature.status, 20);
                }
                table.number(spectral_analysis::emissionThresholdSigma, 8);
            }
            integ << std::fixed << std::setprecision(7);
        }
        const auto& obs = observation(i);
        const auto [first,last] = selection.channelsFor(obs);
        const auto model = chooseIntegral(integralModel_, obs.smoothing);
        if (subset && table.isCsv()) table.number(i+1,8);
        for (auto text : {integralId(integralModel_), integralId(model.effective), smoothingId(obs.smoothing), model.reason})
            table.text(text);
        integ << std::defaultfloat << std::setprecision(17);
        for (auto n : {first,last,first ? last-first+1 : 0}) table.number(n,8);
        table.number(first ? obs.velocityKmPerSecond[first-1] : NAN,24);
        table.number(first ? obs.velocityKmPerSecond[last-1] : NAN,24);
        for (double rms : obs.rms) table.number(rms,24);
        for (const auto* errors : {result.independent.get(),result.hanning.get()})
            for (const auto& pol : *errors) table.number(pol[i],24);
        integ << std::fixed << std::setprecision(7);
        table.endRow();
    }
    integ.finish();
}

std::string spectral_container::getIntegrationFileName(int min_channel, int max_channel) const
{
    std::string integration_file_name = exportPath("_integrated_from_" + std::to_string(min_channel) + "_to_" + std::to_string(max_channel) + exportExtension());
    return integration_file_name;
}

void spectral_container::validateIntegrationSelection(IntegrationSelection selection) const {
    validateEpochRange(1,static_cast<int>(size()));
    switch(selection.mode){
    case IntegrationSelection::Mode::LegacyChannels:validateChannelRange(selection.first,selection.last);break;
    case IntegrationSelection::Mode::FullNative:break;
    case IntegrationSelection::Mode::VelocityInterval:
        if(!std::isfinite(selection.lower)||!std::isfinite(selection.upper)||selection.lower>selection.upper)
            throw std::invalid_argument("Integration velocity bounds must be finite and ordered (lower <= upper).");
        break;
    default:throw std::invalid_argument("Invalid integration mode");
    }
}
std::string spectral_container::getIntegrationFileName(IntegrationSelection selection) const {
    if(selection.mode==IntegrationSelection::Mode::LegacyChannels)return getIntegrationFileName(selection.first,selection.last);
    if(selection.mode==IntegrationSelection::Mode::FullNative)return exportPath(std::string("_integrated_full_native")+exportExtension());
    std::ostringstream name;name.imbue(std::locale::classic());
    name<<std::setprecision(17)<<"_integrated_velocity_"<<selection.lower<<"_to_"<<selection.upper<<exportExtension();
    return exportPath(name.str());
}

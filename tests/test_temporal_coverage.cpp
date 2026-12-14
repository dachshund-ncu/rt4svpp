#include "data/temporal_coverage.h"

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

TemporalCoverage coverage(std::initializer_list<double> epochs, GapDisplayMode mode, double threshold)
{
    return TemporalCoverage(epochs.size(), [&](std::size_t i) { return epochs.begin()[i]; }, mode, threshold);
}
}

int main()
{
    using Mode = GapDisplayMode;
    auto sample = coverage({60000,60001,60002,60002,60042,60043}, Mode::Disabled, 0.);
    require(sample.centers() == std::vector<double>{60000,60001,60002,60042,60043}, "Distinct ordered epochs");
    require(sample.representatives() == std::vector<std::size_t>{0,1,2,4,5}, "First stable duplicate representative");
    require(sample.edges() == std::vector<double>{59999.5,60000.5,60001.5,60022,60042.5,60043.5}, "Historical midpoint and outer cells");
    require(!sample.configure(Mode::Markers,10.) && sample.gaps().size()==1, "Mark mode preserves cell ownership");
    require(sample.observationAt(60010)==2 && sample.observationAt(60022)==4 && sample.observationAt(60042.5)==5,
            "Historical exact midpoint ties select later observation");
    require(sample.configure(Mode::Masked,10.), "Mask changes the visible coverage");
    const auto& gap = sample.gaps().front();
    require(gap.rightEpoch==3 && gap.centers.lower==60002 && gap.centers.upper==60042, "Detected physical gap");
    require(gap.uncovered.lower==60007 && gap.uncovered.upper==60037, "Independent threshold boundary reference");
    require(sample.visibleCell(2).upper==60007 && sample.visibleCell(3).lower==60037 &&
            sample.visibleCell(0).lower==59999.5 && sample.visibleCell(4).upper==60043.5,
            "Clips internal gap without shifting outer or ordinary cells");
    require(sample.observationAt(60007)==2 && sample.observationAt(60037)==4 &&
            sample.observationAt(60002)==2 && sample.observationAt(60042)==4, "Covered endpoints and actual epochs");
    require(!sample.observationAt(std::nextafter(60007.,60037.)) &&
            !sample.observationAt(std::nextafter(60037.,60007.)) && sample.uncoveredAt(60022)==&gap &&
            !sample.uncoveredAt(60007) && !sample.uncoveredAt(60037), "Open uncovered interval and Float64 neighbors");
    const auto noRows = sample.overlapping({60007.,60037.});
    require(noRows.first==noRows.second, "Gap-only viewport");
    require(sample.overlapping({60035.,60042.25})==std::make_pair(std::size_t{3},std::size_t{4}), "Viewport clipped at its lower end");
    require(sample.overlapping({60001.6,60030.})==std::make_pair(std::size_t{2},std::size_t{3}), "Viewport clipped at its upper end");
    require(!sample.canConnect(2,3) && !sample.canConnect(0,4) && sample.canConnect(0,2) &&
            sample.canConnect(3,4) && !sample.canConnect(1,1) && !sample.canConnect(4,5), "Authoritative gap survives LOD subsampling");
    for (double invalid : {0., -1., std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
        require(!sample.configure(Mode::Masked,invalid) && sample.threshold()==10., "Reject invalid updated threshold");
    }
    require(sample.configure(Mode::Masked,40.) && sample.gaps().empty() && sample.observationAt(60022)==4,
            "Equal threshold is continuous");
    const double barelyShorter = std::nextafter(40., 0.);
    sample.configure(Mode::Masked, barelyShorter);
    require(sample.gaps().size()==1 && !sample.canConnect(2,3) && sample.observationAt(60022)==4,
            "Strict detection with rounded coincident display endpoints");
    sample.configure(Mode::Masked, 10.);
    require(sample.configure(Mode::Disabled,10.) && !sample.hasMaskedCoverage() && !sample.uncoveredAt(60022) &&
            !sample.canConnect(2,3), "Disabled geometry and retained threshold for shared query");

    auto single = coverage({60000,60000}, Mode::Masked, 1.);
    require(single.gaps().empty() && single.edges()==std::vector<double>{59999.5,60000.5} &&
            single.observationAt(60000.5)==0 && !single.observationAt(60000.51), "Single epoch including identical timestamps");
    auto empty = coverage({}, Mode::Masked, 1.);
    require(empty.edges().empty() && empty.gaps().empty() && !empty.observationAt(0.) &&
            empty.overlapping({-1.,1.}).second==0, "Empty dataset");
    auto isolated = coverage({60000,60020,60040,60041}, Mode::Masked, std::numeric_limits<double>::denorm_min());
    require(isolated.gaps().size()==3 && isolated.observationAt(60020)==1 && isolated.visibleCell(1).lower==60020 &&
            isolated.visibleCell(1).upper==60020 && !isolated.observationAt(60019.99), "Isolated zero-width rounded cells keep their center");
    auto adjacent = coverage({60000, std::nextafter(60000., 60001.)}, Mode::Masked, std::numeric_limits<double>::denorm_min());
    require(adjacent.observationAt(adjacent.centers()[0])==0 && adjacent.observationAt(adjacent.centers()[1])==1,
            "Adjacent representable MJD centers stay reachable");
    require(isolated.configure(Mode::Masked, std::numeric_limits<double>::max()) && isolated.gaps().empty(), "Very large threshold");
    isolated.clear();
    require(isolated.capacityBytes()==0 && isolated.mode()==Mode::Masked &&
            isolated.threshold()==std::numeric_limits<double>::max(), "Close releases geometry and retains configuration");
    std::cout << "Independent temporal coverage and boundary references passed\n";
}

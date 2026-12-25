#include "data/spectral_axis.h"
#include "data/velocity_grid.h"
#include <fstream>
#include <string_view>
#include <stdexcept>

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    std::ifstream input(argv[1]);
    std::size_t n, cases = 0;
    double rest, bw, vs, dop, ref, v, step;
    while (input >> n >> rest >> bw >> vs >> dop >> ref >> v >> step) {
        const auto axis = SpectralAxis::fullBand(n, rest/1e6, bw, vs+dop);
        if (std::string_view(axis.convention) != "rt4-full-band-v2")
            throw std::runtime_error("Missing RT4-014 coordinate provenance");
        const auto reversed = axis.reversed();
        if (reversed.referenceIndex + 1 != n - n / 2 || reversed.stepKms != -axis.stepKms)
            throw std::runtime_error("Incorrect FITS tuning row or signed step");
        std::vector<double> x(n);
        for (std::size_t i = 0; i < n; ++i) {
            x[i] = axis.center(i);
            if (axis.referenceIndex != ref || std::abs(x[i] - (v + (i-ref)*step)) > 2e-10 ||
                x[i] != reversed.center(n-1-i))
                throw std::runtime_error("Mismatched channel centre");
        }
        SharedAxis values(x);
        VelocityGrid grid(values);
        if (grid.centers(x[1],x[3]) != std::make_pair(2,4) ||
            grid.centers(x[1],(x[2]+x[3])/2) != std::make_pair(2,3) ||
            grid.centers(x[0]-1,x[0]) != std::make_pair(1,1) ||
            grid.centers(x.back()+1,x.back()+2) != std::make_pair(0,0))
            throw std::runtime_error("Incorrect interval");
        ++cases;
    }
    const SpectralAxis explicitAxis{100, 6668., 41.25, -5., .025};
    if (explicitAxis.reversed().center(96) != explicitAxis.center(3)) return 1;
    return cases == 8 ? 0 : 1;
}

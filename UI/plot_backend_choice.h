#ifndef RT4SV_PLOT_BACKEND_CHOICE_H
#define RT4SV_PLOT_BACKEND_CHOICE_H
#include "UI/plot/renderer.h"

// Application-level developer preference; the generic chart takes a backend
// choice through its public QWidget construction API.
inline rt4plot::BackendChoice applicationPlotBackend()
{
    return qEnvironmentVariable("RT4SVPP_MAP_BACKEND")=="software"
        ? rt4plot::BackendChoice::Software : rt4plot::BackendChoice::Auto;
}
#endif

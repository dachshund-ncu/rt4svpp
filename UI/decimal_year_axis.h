#ifndef RT4SV_DECIMAL_YEAR_AXIS_H
#define RT4SV_DECIMAL_YEAR_AXIS_H

#include "UI/plot/chart.h"
#include <QDate>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>

// Display only: proleptic Gregorian calendar, with exact fractional MJD days.
// The legacy Observation::decimalYear and export convention are not involved.
namespace decimal_year_axis {
constexpr qint64 mjdEpoch = 2400001;
inline double mjd(const QDate& date)
{
    return date.isValid() ? double(date.toJulianDay() - mjdEpoch)
                          : std::numeric_limits<double>::quiet_NaN();
}

inline double year(double time)
{
    if (!std::isfinite(time) || std::abs(time) > 1e11)
        return std::numeric_limits<double>::quiet_NaN();
    const auto date = QDate::fromJulianDay(mjdEpoch + qint64(std::floor(time)));
    if (!date.isValid() || date.year() < 1)
        return std::numeric_limits<double>::quiet_NaN();
    return date.year() + (time - mjd(QDate(date.year(), 1, 1))) / date.daysInYear();
}

inline double time(double decimal)
{
    if (!std::isfinite(decimal) || decimal < 1 || decimal >= 1e8)
        return std::numeric_limits<double>::quiet_NaN();
    const int y = int(std::floor(decimal));
    const QDate start(y, 1, 1);
    return mjd(start) + (decimal - y) * start.daysInYear();
}

// Exact Gregorian decimal-year labels with the established width-dependent
// tick policy. The top axis remains a presentation of the MJD camera.
class NativeTicker final:public rt4plot::TickPolicy {
public:
    explicit NativeTicker(rt4plot::Chart* plot):plot_(plot){setTickCount(8);}
    bool usesAxisNumberFormat()const override{return false;}
    std::vector<rt4plot::Tick> generate(rt4plot::Range r,bool,int)const override{
        std::vector<rt4plot::Tick> out;
        const double lo=year(r.lower),hi=year(r.upper);
        if(!std::isfinite(lo)||!std::isfinite(hi))return out;
        if(hi<=lo)return {{r.center(),QString::number(lo,'f',12)}};
        const double span=hi-lo;
        const int digits=std::clamp(int(std::ceil(-std::log10(span)))+2,0,12);
        const auto margins=plot_->axisRect()->margins();
        const int width=plot_->width()-std::max(80,margins.left()+margins.right());
        const int labelWidth=QFontMetrics(plot_->font()).horizontalAdvance(QString::number(hi,'f',digits))+16;
        const int count=std::clamp(width/std::max(1,labelWidth),1,8);
        const double raw=span/count,decade=std::pow(10.,std::floor(std::log10(raw))),ratio=raw/decade;
        const double step=decade*(ratio<=1?1:ratio<=2?2:ratio<=5?5:10);
        const int precision=std::clamp(int(std::ceil(-std::log10(step)-1e-10)),0,12);
        const double first=std::ceil(lo/step);
        for(int i=0;i<=count+2;++i){
            const auto decimal=(first+i)*step;if(decimal>hi)break;
            const auto tick=time(decimal);
            if(!r.contains(tick)||!std::isfinite(tick)||(!out.empty()&&tick<=out.back().value))continue;
            out.push_back({tick,QString::number(decimal,'f',precision)});
        }
        if(out.empty())out.push_back({r.center(),QString::number(year(r.center()),'f',digits)});
        return out;
    }
private:
    rt4plot::Chart* plot_;
};
inline void install(rt4plot::Chart* plot){
    auto* top=plot->xAxis2;top->setVisible(true);top->setTickLabels(true);top->setLabel(QObject::tr("Decimal year"));
    top->setTicker(QSharedPointer<NativeTicker>::create(plot));top->setSubTicks(false);top->grid()->setVisible(false);top->setRange(plot->xAxis->range());
}

}
#endif

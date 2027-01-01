#pragma once

#include <QLocale>
#include <QString>

namespace mjd_display {

inline QString exact(double value)
{
    return QString::number(value,'g',QLocale::FloatingPointShortest);
}

inline QString range(double first, double last, bool detailed = false)
{
    if (!detailed) {
        for (int places=5; places<=17; ++places) {
            const auto start=QString::number(first,'f',places);
            const auto end=QString::number(last,'f',places);
            if (first==last || start!=end) return start+"–"+end;
        }
        // Even exceptionally small MJDs must stay in fixed-point notation.
        return QString::number(first,'f',QLocale::FloatingPointShortest)+"–"+
               QString::number(last,'f',QLocale::FloatingPointShortest);
    }
    return exact(first)+"–"+exact(last);
}

} // namespace mjd_display

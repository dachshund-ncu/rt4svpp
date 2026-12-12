#ifndef RT4SV_SCIENTIFIC_STROKE_H
#define RT4SV_SCIENTIFIC_STROKE_H

#include <QPen>

namespace scientific_stroke {

#ifdef RT4SVPP_SCIENTIFIC_STROKE_PROTOTYPE
inline constexpr qreal ordinary = 1.5;
inline constexpr qreal emphasized = 2.5;
#else
inline constexpr qreal ordinary = 1.0;
inline constexpr qreal emphasized = 2.0;
#endif
inline constexpr qreal selectionMarker = 2.5;
inline constexpr qreal fittedModel = 1.5;
inline constexpr qreal errorBar = 1.0;

inline QPen trace(const QColor& color, qreal width = ordinary, Qt::PenStyle style = Qt::SolidLine)
{
    return QPen(color, width, style);
}

} // namespace scientific_stroke

#endif

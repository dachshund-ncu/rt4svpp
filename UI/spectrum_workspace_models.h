#ifndef RT4SV_SPECTRUM_WORKSPACE_MODELS_H
#define RT4SV_SPECTRUM_WORKSPACE_MODELS_H

#include "data/spectral_container.h"
#include "data/spectrum_comparison.h"
#include "UI/plot/chart.h"
#include <QAbstractTableModel>
#include <QCache>
#include <QHash>
#include <QIcon>

struct SpectrumTrace {
    rt4plot::Id generation;
    int epoch;
    Polarization pol;
    std::size_t style;
    rt4plot::Series* graph;
};

QString spectrumPolarization(Polarization pol);
QString spectrumObservationDetails(int epoch, const Observation& observation);

class SpectrumTraceModel final : public QAbstractTableModel {
public:
    explicit SpectrumTraceModel(const spectral_container& data, QObject* parent);
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex&, int role) const override;
    QVariant headerData(int section, Qt::Orientation, int role) const override;
    Qt::ItemFlags flags(const QModelIndex&) const override;
    bool setData(const QModelIndex&, const QVariant&, int role) override;
    int find(rt4plot::Id generation, int epoch, Polarization) const;
    void append(SpectrumTrace trace);
    void remove(int first, int last);
    void rebuildLookup();
    void clear();
    void stylesChanged();
    const std::vector<SpectrumTrace>& traces() const { return traces_; }
private:
    const spectral_container& dataset_;
    std::vector<SpectrumTrace> traces_;
    QHash<quint64,int> lookup_;
    mutable QCache<quint64,QIcon> swatches_{96};
};

class SpectrumComparisonModel final : public QAbstractTableModel {
public:
    explicit SpectrumComparisonModel(const spectral_container& data, QObject* parent);
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex&, int role) const override;
    QVariant headerData(int section, Qt::Orientation, int role) const override;
    void update(const std::vector<SpectrumTrace>& traces, std::optional<double> reference);
    void setReference(double reference);
private:
    struct Row { int epoch; Polarization pol; NativeSpectrumSample sample; };
    const spectral_container& dataset_;
    std::vector<Row> rows_;
    std::optional<double> reference_;
};

#endif

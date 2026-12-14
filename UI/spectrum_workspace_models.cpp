#include "spectrum_workspace_models.h"

#include <QDate>
#include <QFont>
#include <QIcon>
#include <QPixmap>

namespace {
QString observationDate(const Observation& observation)
{
    if (!observation.isoTime.empty())
        return QString::fromStdString(observation.isoTime.substr(0, 10));
    // Loaded observations carry ISO metadata. In-memory records can supply MJD alone.
    if (!std::isfinite(observation.mjd) || std::abs(observation.mjd) > 1e9)
        return {};
    return QDate(1858, 11, 17).addDays(qint64(std::floor(observation.mjd))).toString(Qt::ISODate);
}

QString fileName(const Observation& observation)
{
    return observation.filename.empty() ? QObject::tr("(unnamed)") : QString::fromStdString(observation.filename);
}

quint64 traceKey(int epoch, Polarization pol)
{
    return quint64(epoch) * polarizationCount + pol;
}

QString exact(double value) { return QString::number(value, 'g', 17); }
QString unit(const Observation& observation, Polarization pol) {
    return QString::fromStdString(observation.displayUnit(pol));
}

QIcon strokeSwatch(QPen pen)
{
    QPixmap pixmap(28, 12);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(pen);
    painter.drawLine(QPointF(1, 6), QPointF(27, 6));
    painter.end();
    return QIcon(pixmap);
}

QString sampleStatus(NativeSpectrumSample::Status status)
{
    if (status == NativeSpectrumSample::Uncovered) return QObject::tr("Uncovered");
    if (status == NativeSpectrumSample::Missing) return QObject::tr("Missing");
    return QObject::tr("Sampled");
}
}

QString spectrumPolarization(Polarization pol)
{
    static constexpr std::array names{"I", "V", "LHC", "RHC"};
    return QString::fromLatin1(names[pol]);
}

QString spectrumObservationDetails(int epoch, const Observation& observation)
{
    const auto date = observation.isoTime.empty() ? observationDate(observation) : QString::fromStdString(observation.isoTime);
    auto text = QObject::tr("Observation %1\nFilename: %2\nDate: %3\nMJD: %4\nNative channels: %5")
        .arg(epoch + 1).arg(fileName(observation), date, exact(observation.mjd)).arg(observation.channels.size());
    if (!observation.absolutePath.empty())
        text += QObject::tr("\nPath: %1").arg(QString::fromStdString(observation.absolutePath));
    if (!observation.source.empty())
        text += QObject::tr("\nSource: %1").arg(QString::fromStdString(observation.source));
    const auto units = observation.displayUnits();
    text += QObject::tr("\nAmplitude units (I, V, LHC, RHC): %1, %2, %3, %4")
        .arg(QString::fromStdString(units[0]), QString::fromStdString(units[1]),
             QString::fromStdString(units[2]), QString::fromStdString(units[3]));
    return text;
}

SpectrumTraceModel::SpectrumTraceModel(const spectral_container& data, QObject* parent)
    : QAbstractTableModel(parent), dataset_(data) {}
int SpectrumTraceModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(traces_.size()); }
int SpectrumTraceModel::columnCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : 3; }
QVariant SpectrumTraceModel::headerData(int section, Qt::Orientation direction, int role) const
{
    if (direction != Qt::Horizontal || role != Qt::DisplayRole) return {};
    switch (section) {
    case 0: return tr("Observation");
    case 1: return tr("Pol.");
    case 2: return tr("Unit");
    default: return {};
    }
}

QVariant SpectrumTraceModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= rowCount()) return {};
    const auto& trace = traces_[index.row()];
    if (std::size_t(trace.epoch) >= dataset_.size()) return {};
    const auto& observation = dataset_.observation(trace.epoch);
    if (role == Qt::UserRole) return trace.epoch;
    if (role == Qt::UserRole + 1) return uint(trace.pol);
    if (role == Qt::UserRole + 2) return quint64(trace.generation);
    if (role == Qt::CheckStateRole && index.column() == 0) return trace.graph->visible() ? Qt::Checked : Qt::Unchecked;
    if (role == Qt::DecorationRole && index.column() == 0) {
        const auto pen = trace.graph->pen();
        const auto key = (quint64(pen.color().rgba()) << 16) | (quint64(pen.style()) << 8) | quint64(2*pen.widthF());
        if (const auto* icon = swatches_.object(key)) return *icon;
        const auto icon = strokeSwatch(pen);
        swatches_.insert(key,new QIcon(icon));
        return icon;
    }
    if (role == Qt::ToolTipRole) {
        const auto pen = trace.graph->pen();
        const auto style = pen.style() == Qt::DashLine ? tr("Dash") : pen.style() == Qt::DashDotLine ? tr("Dash-dot") : tr("Solid");
        return spectrumObservationDetails(trace.epoch,observation) +
            tr("\nPolarization: %1\nUnit: %2\nStroke: %3, %4\n%5")
                .arg(spectrumPolarization(trace.pol), unit(observation,trace.pol), style, pen.color().name(),
                     trace.graph->visible() ? tr("Visible") : tr("Hidden"));
    }
    if (role != Qt::DisplayRole) return {};
    switch (index.column()) {
    case 0: return QStringLiteral("[%1] %2 · %3").arg(trace.epoch+1).arg(observationDate(observation),fileName(observation));
    case 1: return spectrumPolarization(trace.pol);
    case 2: return unit(observation,trace.pol);
    default: return {};
    }
}

Qt::ItemFlags SpectrumTraceModel::flags(const QModelIndex& index) const
{
    auto result = QAbstractTableModel::flags(index);
    if (index.isValid() && index.column() == 0) result |= Qt::ItemIsUserCheckable;
    return result;
}

bool SpectrumTraceModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
    if (!index.isValid() || index.row() >= rowCount() || index.column() != 0 || role != Qt::CheckStateRole)
        return false;
    auto* graph = traces_[index.row()].graph;
    const bool visible = value.toInt() == Qt::Checked;
    if (graph->visible() == visible) return true;
    graph->setVisible(visible);
    if (!visible) graph->selection().clear();
    emit dataChanged(index, index, {Qt::CheckStateRole, Qt::ToolTipRole});
    return true;
}

int SpectrumTraceModel::find(rt4plot::Id generation, int epoch, Polarization pol) const
{
    const int row = lookup_.value(traceKey(epoch, pol),-1);
    return row >= 0 && traces_[row].generation == generation ? row : -1;
}

void SpectrumTraceModel::append(SpectrumTrace trace)
{
    const int row = rowCount();
    beginInsertRows({},row,row);
    lookup_.insert(traceKey(trace.epoch,trace.pol),row);
    traces_.push_back(trace);
    endInsertRows();
}

void SpectrumTraceModel::remove(int first, int last)
{
    beginRemoveRows({},first,last);
    traces_.erase(traces_.begin()+first,traces_.begin()+last+1);
    endRemoveRows();
}

void SpectrumTraceModel::rebuildLookup()
{
    lookup_.clear();
    for (int row = 0; row < rowCount(); ++row) {
        const auto& trace = traces_[row];
        lookup_.insert(traceKey(trace.epoch,trace.pol),row);
    }
}

void SpectrumTraceModel::clear()
{
    beginResetModel();
    traces_.clear();
    lookup_.clear();
    endResetModel();
}

void SpectrumTraceModel::stylesChanged()
{
    if (rowCount()) emit dataChanged(index(0,0),index(rowCount()-1,0),{Qt::DecorationRole, Qt::ToolTipRole});
}

SpectrumComparisonModel::SpectrumComparisonModel(const spectral_container& data, QObject* parent)
    : QAbstractTableModel(parent), dataset_(data) {}
int SpectrumComparisonModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(rows_.size()); }
int SpectrumComparisonModel::columnCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : 5; }
QVariant SpectrumComparisonModel::headerData(int section, Qt::Orientation direction, int role) const
{
    if (direction != Qt::Horizontal || role != Qt::DisplayRole) return {};
    switch (section) {
    case 0: return tr("Trace");
    case 1: return tr("Native km/s");
    case 2: return tr("Ch.");
    case 3: return tr("Amplitude");
    case 4: return tr("Unit");
    default: return {};
    }
}

QVariant SpectrumComparisonModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= rowCount()) return {};
    const auto& row = rows_[index.row()];
    if (std::size_t(row.epoch) >= dataset_.size()) return {};
    const auto& observation = dataset_.observation(row.epoch);
    const auto& sample = row.sample;
    const auto amplitudeUnit = unit(observation,row.pol);
    if (role == Qt::ToolTipRole) {
        const auto details = spectrumObservationDetails(row.epoch,observation) +
            tr("\nPolarization: %1\nUnit: %2").arg(spectrumPolarization(row.pol),amplitudeUnit);
        if (!reference_) return details;
        auto result = details + tr("\nRequested velocity: %1 km/s\nStatus: %2")
            .arg(exact(*reference_),sampleStatus(sample.status));
        if (sample.index >= 0)
            result += tr("\nNative velocity: %1 km/s\nNative channel: %2").arg(exact(sample.velocity),exact(sample.channel));
        if (sample.status == NativeSpectrumSample::Sampled)
            result += tr("\nNative amplitude: %1 %2").arg(exact(sample.amplitude),amplitudeUnit);
        return result;
    }
    if (role == Qt::UserRole) return row.epoch;
    if (role == Qt::UserRole + 1) return uint(row.pol);
    if (role != Qt::DisplayRole) return {};
    switch (index.column()) {
    case 0: return QStringLiteral("[%1] %2 · %3").arg(row.epoch+1).arg(spectrumPolarization(row.pol),fileName(observation));
    case 1: return sample.index < 0 ? QStringLiteral("—") : QString::number(sample.velocity,'g',7);
    case 2: return sample.index < 0 ? QStringLiteral("—") : exact(sample.channel);
    case 3:
        if (!reference_) return QStringLiteral("—");
        if (sample.status != NativeSpectrumSample::Sampled) return sampleStatus(sample.status);
        return QString::number(sample.amplitude,'g',7);
    case 4: return amplitudeUnit;
    default: return {};
    }
}

void SpectrumComparisonModel::update(const std::vector<SpectrumTrace>& traces, std::optional<double> reference)
{
    beginResetModel();
    rows_.clear();
    reference_ = reference;
    for (const auto& trace : traces)
        if (trace.graph->visible()) {
            const auto sample = reference ? compareNativeSpectrum(dataset_.observation(trace.epoch),trace.pol,*reference)
                                          : NativeSpectrumSample{};
            rows_.push_back({trace.epoch,trace.pol,sample});
        }
    endResetModel();
}

void SpectrumComparisonModel::setReference(double reference)
{
    reference_ = reference;
    for (auto& row : rows_)
        row.sample = compareNativeSpectrum(dataset_.observation(row.epoch),row.pol,reference);
    if (rowCount()) emit dataChanged(index(0,0),index(rowCount()-1,4),{Qt::DisplayRole,Qt::ToolTipRole});
}
